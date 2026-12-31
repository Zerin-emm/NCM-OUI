#include "ncm_plan.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* ================= 宽字符与路径辅助 ================= */

static wchar_t *wdup(const wchar_t *text)
{
    if (!text) text = L"";
    size_t len = wcslen(text);
    wchar_t *copy = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (!copy) return NULL;
    memcpy(copy, text, (len + 1) * sizeof(wchar_t));
    return copy;
}

static int wbuf_append_wide(ncm_buf *b, const wchar_t *text, size_t count)
{
    return ncm_buf_append(b, text, count * sizeof(wchar_t));
}

static wchar_t *wbuf_finish(ncm_buf *b)
{
    /* 追加结尾的 L'\0' */
    wchar_t zero = 0;
    if (ncm_buf_append(b, &zero, sizeof(wchar_t)) != 0) {
        ncm_buf_free(b);
        return NULL;
    }
    wchar_t *result = (wchar_t *)b->data;
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return result;
}

static int wide_blank(const wchar_t *text)
{
    if (!text) return 1;
    for (; *text; ++text) {
        if (!iswspace(*text)) return 0;
    }
    return 1;
}

static wchar_t *wide_trim_dup(const wchar_t *text)
{
    if (!text) return wdup(L"");
    const wchar_t *start = text;
    while (*start && iswspace(*start)) start++;
    const wchar_t *end = start + wcslen(start);
    while (end > start && iswspace(end[-1])) end--;
    size_t len = (size_t)(end - start);
    wchar_t *out = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, start, len * sizeof(wchar_t));
    out[len] = 0;
    return out;
}

static wchar_t *wconcat2(const wchar_t *a, const wchar_t *b)
{
    size_t la = wcslen(a), lb = wcslen(b);
    wchar_t *out = (wchar_t *)malloc((la + lb + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, a, la * sizeof(wchar_t));
    memcpy(out + la, b, (lb + 1) * sizeof(wchar_t));
    return out;
}

static wchar_t *wjoin(const wchar_t *dir, const wchar_t *sub)
{
    size_t dl = wcslen(dir), sl = wcslen(sub);
    if (dl == 0) return wdup(sub);
    int need_sep = (dir[dl - 1] != L'\\' && dir[dl - 1] != L'/');
    wchar_t *out = (wchar_t *)malloc((dl + (size_t)need_sep + sl + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, dir, dl * sizeof(wchar_t));
    if (need_sep) out[dl] = L'\\';
    memcpy(out + dl + need_sep, sub, (sl + 1) * sizeof(wchar_t));
    return out;
}

static const wchar_t *file_name_part(const wchar_t *path)
{
    const wchar_t *last = NULL;
    for (const wchar_t *p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') last = p;
    }
    return last ? last + 1 : path;
}

static wchar_t *wide_full_path(const wchar_t *path)
{
    if (!path) return NULL;
    DWORD need = GetFullPathNameW(path, 0, NULL, NULL);
    if (need == 0) return NULL;
    wchar_t *buf = (wchar_t *)malloc((size_t)need * sizeof(wchar_t));
    if (!buf) return NULL;
    DWORD got = GetFullPathNameW(path, need, buf, NULL);
    if (got == 0 || got >= need) {
        free(buf);
        return NULL;
    }
    return buf;
}

/* path 是否等于 prefix 或位于其子目录中；若是返回剩余部分起点（跳过分隔符） */
static const wchar_t *path_after_prefix(const wchar_t *path, const wchar_t *prefix)
{
    size_t plen = wcslen(prefix);
    while (plen > 1 && (prefix[plen - 1] == L'\\' || prefix[plen - 1] == L'/')) plen--;
    if (_wcsnicmp(path, prefix, plen) != 0) return NULL;
    const wchar_t *rest = path + plen;
    if (*rest == 0) return rest;
    if (*rest == L'\\' || *rest == L'/') {
        rest++;
        while (*rest == L'\\' || *rest == L'/') rest++;
        return rest;
    }
    return NULL;
}

static int file_exists(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static int path_is_file(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int ensure_dir(const wchar_t *path)
{
    if (!path || !*path) return 0;
    wchar_t *full = wide_full_path(path);
    if (!full) return -1;
    size_t len = wcslen(full);
    int ok = 0;
    for (size_t i = 1; i <= len; ++i) {
        if (i == len || full[i] == L'\\' || full[i] == L'/') {
            wchar_t saved = full[i];
            full[i] = 0;
            size_t seg_len = wcslen(full);
            if (seg_len > 0 && !(seg_len == 2 && full[1] == L':')) {
                if (!CreateDirectoryW(full, NULL)) {
                    DWORD error = GetLastError();
                    if (error != ERROR_ALREADY_EXISTS) {
                        DWORD attrs = GetFileAttributesW(full);
                        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                            ok = -1;
                            break;
                        }
                    }
                }
            }
            full[i] = saved;
            if (i == len) break;
        }
    }
    free(full);
    return ok;
}

static int ensure_parent_dir(const wchar_t *path)
{
    wchar_t *copy = wdup(path);
    if (!copy) return -1;
    size_t len = wcslen(copy);
    size_t cut = len;
    while (cut > 0 && copy[cut - 1] != L'\\' && copy[cut - 1] != L'/') cut--;
    while (cut > 1 && (copy[cut - 1] == L'\\' || copy[cut - 1] == L'/') &&
           !(cut == 3 && copy[1] == L':')) {
        cut--;
    }
    int rc = 0;
    if (cut > 0) {
        copy[cut] = 0;
        if (!(wcslen(copy) == 2 && copy[1] == L':')) rc = ensure_dir(copy);
    }
    free(copy);
    return rc;
}

static uint64_t unix_nanos_now(void)
{
    typedef void(WINAPI * get_precise_time_fn)(LPFILETIME);
    static get_precise_time_fn precise_cache = NULL;
    get_precise_time_fn precise =
        (get_precise_time_fn)InterlockedCompareExchangePointer((PVOID volatile *)&precise_cache, NULL,
                                                               NULL);
    if (!precise) {
        precise = (get_precise_time_fn)(void *)GetProcAddress(
            GetModuleHandleW(L"kernel32.dll"), "GetSystemTimePreciseAsFileTime");
        InterlockedCompareExchangePointer((PVOID volatile *)&precise_cache, (PVOID)precise, NULL);
    }
    FILETIME ft;
    if (precise) {
        precise(&ft);
    } else {
        GetSystemTimeAsFileTime(&ft);
    }
    uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    const uint64_t epoch = 116444736000000000ull;
    uint64_t nanos = ticks > epoch ? (ticks - epoch) * 100ull : 0;
    /* 加原子计数保证并发下临时文件名唯一 */
    static volatile LONG counter = 0;
    LONG seq = InterlockedIncrement(&counter);
    return nanos + (uint64_t)(ULONG)seq;
}

static wchar_t *format_u64_wide(uint64_t value)
{
    wchar_t temp[32];
    _snwprintf(temp, 31, L"%llu", (unsigned long long)value);
    temp[31] = 0;
    return wdup(temp);
}

static wchar_t *replace_stem_extension(const wchar_t *path, const wchar_t *new_ext)
{
    /* 替换扩展名（new_ext 不含点）：与 Rust Path::with_extension 等价 */
    const wchar_t *name = file_name_part(path);
    const wchar_t *dot = wcsrchr(name, L'.');
    size_t prefix_len = dot ? (size_t)(dot - path) : wcslen(path);
    size_t ext_len = wcslen(new_ext);
    wchar_t *out = (wchar_t *)malloc((prefix_len + 1 + ext_len + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, path, prefix_len * sizeof(wchar_t));
    out[prefix_len] = L'.';
    memcpy(out + prefix_len + 1, new_ext, (ext_len + 1) * sizeof(wchar_t));
    return out;
}

static int read_file_all(const wchar_t *path, ncm_buf *out)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0) {
        CloseHandle(h);
        return -1;
    }
    size_t total = (size_t)size.QuadPart;
    if (ncm_buf_reserve(out, total ? total : 1) != 0) {
        CloseHandle(h);
        return -1;
    }
    size_t done = 0;
    while (done < total) {
        DWORD chunk = (DWORD)((total - done) > 0x40000000u ? 0x40000000u : (total - done));
        DWORD got = 0;
        if (!ReadFile(h, out->data + done, chunk, &got, NULL) || got == 0) {
            CloseHandle(h);
            return -1;
        }
        done += got;
    }
    out->len = total;
    CloseHandle(h);
    return 0;
}

static int write_file_all(const wchar_t *path, const uint8_t *data, size_t len)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    size_t done = 0;
    while (done < len) {
        DWORD chunk = (DWORD)((len - done) > 0x40000000u ? 0x40000000u : (len - done));
        DWORD written = 0;
        if (!WriteFile(h, data + done, chunk, &written, NULL) || written != chunk) {
            CloseHandle(h);
            return -1;
        }
        done += chunk;
    }
    CloseHandle(h);
    return 0;
}

/* ================= 文件名清洗 ================= */

wchar_t *ncm_plan_safe_name_wide(const wchar_t *value)
{
    if (!value) value = L"";
    size_t len = wcslen(value);
    wchar_t *buf = (wchar_t *)malloc((len + 2 + 2) * sizeof(wchar_t));
    if (!buf) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < len; ++i) {
        wchar_t ch = value[i];
        int bad = (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' ||
                   ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|' || ch < 0x20 || ch == 0x7F);
        buf[n++] = bad ? L'_' : ch;
    }
    buf[n] = 0;
    /* 去除首尾空白 */
    size_t start = 0;
    while (start < n && iswspace(buf[start])) start++;
    size_t end = n;
    while (end > start && iswspace(buf[end - 1])) end--;
    if (start > 0) memmove(buf, buf + start, (end - start) * sizeof(wchar_t));
    n = end - start;
    buf[n] = 0;
    /* 去除尾部 '.' 与 ' ' */
    while (n > 0 && (buf[n - 1] == L'.' || buf[n - 1] == L' ')) n--;
    buf[n] = 0;
    if (n == 0) {
        free(buf);
        return wdup(L"audio");
    }
    /* Windows 保留设备名检查（主文件名部分） */
    static const wchar_t *reserved[] = {
        L"CON",  L"PRN",  L"AUX",  L"NUL",  L"COM1", L"COM2", L"COM3", L"COM4", L"COM5",
        L"COM6", L"COM7", L"COM8", L"COM9", L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5",
        L"LPT6", L"LPT7", L"LPT8", L"LPT9",
    };
    size_t stem_len = 0;
    while (stem_len < n && buf[stem_len] != L'.') stem_len++;
    int is_reserved = 0;
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        if (wcslen(reserved[i]) == stem_len && _wcsnicmp(buf, reserved[i], stem_len) == 0) {
            is_reserved = 1;
            break;
        }
    }
    if (is_reserved) {
        wchar_t *prefixed = (wchar_t *)malloc((n + 2) * sizeof(wchar_t));
        if (!prefixed) {
            free(buf);
            return NULL;
        }
        prefixed[0] = L'_';
        memcpy(prefixed + 1, buf, (n + 1) * sizeof(wchar_t));
        free(buf);
        buf = prefixed;
        n += 1;
    }
    if (n > 120) {
        n = 120;
        buf[n] = 0;
        while (n > 0 && (buf[n - 1] == L'.' || buf[n - 1] == L' ')) n--;
        buf[n] = 0;
        if (n == 0) {
            free(buf);
            return wdup(L"audio");
        }
    }
    return buf;
}

char *ncm_plan_safe_name(const char *value)
{
    wchar_t *wide = ncm_utf8_to_wide(value ? value : "");
    if (!wide) return NULL;
    wchar_t *safe = ncm_plan_safe_name_wide(wide);
    free(wide);
    if (!safe) return NULL;
    char *utf8 = ncm_wide_to_utf8(safe);
    free(safe);
    return utf8;
}

/* ================= 校验 ================= */

static int is_known_field(const char *name, size_t len)
{
    static const char *fields[] = {"artist",     "albumArtist", "album", "title", "track", "disc",
                                   "index",      "playlist",    "id",    "quality", "format"};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        if (strlen(fields[i]) == len && memcmp(fields[i], name, len) == 0) return 1;
    }
    return 0;
}

int ncm_plan_validate(const ncm_plan_options *options, char *err, size_t err_cap)
{
    if (!options) {
        ncm_set_error(err, err_cap, "规划参数无效");
        return -1;
    }
    if (options->layout != NCM_LAYOUT_CUSTOM) return 0;
    const char *text = options->template ? options->template : "";
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t' || text[len - 1] == '\r' ||
                       text[len - 1] == '\n')) {
        len--;
    }
    if (len == 0) {
        ncm_set_error(err, err_cap, "命名模板不能为空");
        return -1;
    }
    if (text[0] == '/' || text[0] == '\\') {
        ncm_set_error(err, err_cap, "命名模板必须使用相对目录");
        return -1;
    }
    if (len >= 2 && text[1] == ':' && (unsigned char)text[0] < 128) {
        ncm_set_error(err, err_cap, "命名模板必须使用相对目录");
        return -1;
    }
    const char *p = text;
    const char *end = text + len;
    while (p < end) {
        const char *open = (const char *)memchr(p, '{', (size_t)(end - p));
        if (!open) break;
        const char *after = open + 1;
        const char *close = (const char *)memchr(after, '}', (size_t)(end - after));
        if (!close) {
            ncm_set_error(err, err_cap, "命名字段的括号不完整");
            return -1;
        }
        size_t name_len = (size_t)(close - after);
        int valid_alpha = name_len > 0;
        for (size_t i = 0; i < name_len; ++i) {
            char c = after[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
                valid_alpha = 0;
                break;
            }
        }
        if (!valid_alpha || !is_known_field(after, name_len)) {
            ncm_set_error(err, err_cap, "未知命名字段：{%.*s}", (int)name_len, after);
            return -1;
        }
        p = close + 1;
    }
    if (memchr(p, '{', (size_t)(end - p)) || memchr(p, '}', (size_t)(end - p))) {
        ncm_set_error(err, err_cap, "命名字段的括号不完整");
        return -1;
    }
    const char *part = text;
    for (const char *q = text; q <= end; ++q) {
        if (q == end || *q == '/' || *q == '\\') {
            size_t plen = (size_t)(q - part);
            if ((plen == 1 && part[0] == '.') ||
                (plen == 2 && part[0] == '.' && part[1] == '.')) {
                ncm_set_error(err, err_cap, "命名模板不能包含相对目录跳转");
                return -1;
            }
            part = q + 1;
        }
    }
    return 0;
}

/* ================= 路径规划 ================= */

void ncm_plan_options_default(ncm_plan_options *options)
{
    if (!options) return;
    memset(options, 0, sizeof(*options));
    options->layout = NCM_LAYOUT_CURRENT;
    options->name_format = NCM_NAME_TITLE_ARTIST;
    options->conflict = NCM_CONFLICT_RENAME;
    options->source_cleanup = NCM_SOURCE_KEEP;
    options->template = "{artist}/{album}/{track} - {title}";
}

void ncm_plan_free(void *ptr)
{
    free(ptr);
}

static wchar_t *render_file_name(ncm_name_format format, const wchar_t *title,
                                 const wchar_t *artist)
{
    wchar_t *artist_trim = wide_trim_dup(artist);
    if (!artist_trim) return NULL;
    wchar_t *out = NULL;
    if (format == NCM_NAME_TITLE || artist_trim[0] == 0) {
        out = wdup(title);
    } else if (format == NCM_NAME_TITLE_ARTIST) {
        wchar_t *dash = wconcat2(title, L"-");
        if (dash) {
            out = wconcat2(dash, artist_trim);
            free(dash);
        }
    } else {
        wchar_t *dash = wconcat2(artist_trim, L"-");
        if (dash) {
            out = wconcat2(dash, title);
            free(dash);
        }
    }
    free(artist_trim);
    return out;
}

static wchar_t *padded_wide(unsigned value)
{
    if (value == 0) return wdup(L"");
    wchar_t temp[32];
    _snwprintf(temp, 31, L"%02u", value);
    temp[31] = 0;
    return wdup(temp);
}

typedef struct plan_value {
    const wchar_t *key;
    const wchar_t *value;
} plan_value;

static wchar_t *render_segment_wide(const wchar_t *part, const plan_value *values, size_t count)
{
    ncm_buf out;
    ncm_buf_init(&out);
    const wchar_t *rest = part;
    while (*rest) {
        const wchar_t *open = wcschr(rest, L'{');
        if (!open) break;
        if (wbuf_append_wide(&out, rest, (size_t)(open - rest)) != 0) goto fail;
        const wchar_t *after = open + 1;
        const wchar_t *close = wcschr(after, L'}');
        if (!close) {
            if (wbuf_append_wide(&out, after, wcslen(after)) != 0) goto fail;
            rest = L"";
            break;
        }
        size_t name_len = (size_t)(close - after);
        const wchar_t *value = L"";
        for (size_t i = 0; i < count; ++i) {
            if (wcslen(values[i].key) == name_len && wcsncmp(values[i].key, after, name_len) == 0) {
                value = values[i].value ? values[i].value : L"";
                break;
            }
        }
        if (!wide_blank(value)) {
            wchar_t *safe = ncm_plan_safe_name_wide(value);
            if (!safe) goto fail;
            int rc = wbuf_append_wide(&out, safe, wcslen(safe));
            free(safe);
            if (rc != 0) goto fail;
        }
        rest = close + 1;
    }
    if (*rest && wbuf_append_wide(&out, rest, wcslen(rest)) != 0) goto fail;
    return wbuf_finish(&out);
fail:
    ncm_buf_free(&out);
    return NULL;
}

static wchar_t *trim_segment_wide(const wchar_t *text)
{
    /* 去除首尾空白、'.'、'_'、'-' */
    const wchar_t *start = text;
    while (*start && (iswspace(*start) || *start == L'.' || *start == L'_' || *start == L'-')) {
        start++;
    }
    const wchar_t *end = start + wcslen(start);
    while (end > start &&
           (iswspace(end[-1]) || end[-1] == L'.' || end[-1] == L'_' || end[-1] == L'-')) {
        end--;
    }
    size_t len = (size_t)(end - start);
    wchar_t *out = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, start, len * sizeof(wchar_t));
    out[len] = 0;
    return out;
}

int ncm_plan_path(const ncm_plan_context *ctx, const ncm_plan_meta *meta, const char *quality,
                  const char *format, const ncm_plan_options *options, wchar_t **out_path,
                  char *err, size_t err_cap)
{
    if (!ctx || !meta || !options || !out_path || !ctx->directory || !format) {
        ncm_set_error(err, err_cap, "规划参数无效");
        return -1;
    }
    *out_path = NULL;
    if (ncm_plan_validate(options, err, err_cap) != 0) return -1;

    wchar_t *title_raw = ncm_utf8_to_wide(meta->title ? meta->title : "");
    wchar_t *artist = ncm_utf8_to_wide(meta->artist ? meta->artist : "");
    wchar_t *album = ncm_utf8_to_wide(meta->album ? meta->album : "");
    wchar_t *album_artist = ncm_utf8_to_wide(meta->album_artist ? meta->album_artist : "");
    wchar_t *collection = ncm_utf8_to_wide(ctx->collection ? ctx->collection : "");
    wchar_t *quality_w = ncm_utf8_to_wide(quality ? quality : "");
    wchar_t *format_w = ncm_utf8_to_wide(format);
    wchar_t *relative = NULL;
    wchar_t *title = NULL;
    wchar_t *rendered = NULL;
    wchar_t *safe_final = NULL;
    if (!title_raw || !artist || !album || !album_artist || !collection || !quality_w ||
        !format_w) {
        ncm_set_error(err, err_cap, "内存不足");
        goto fail;
    }
    if (wide_blank(title_raw)) {
        if (meta->song_id > 0) {
            title = format_u64_wide(meta->song_id);
        } else {
            title = wdup(L"audio");
        }
    } else {
        title = wdup(title_raw);
    }
    if (!title) {
        ncm_set_error(err, err_cap, "内存不足");
        goto fail;
    }

    rendered = render_file_name(options->name_format, title, artist);
    if (!rendered) {
        ncm_set_error(err, err_cap, "内存不足");
        goto fail;
    }

    if (options->layout == NCM_LAYOUT_CURRENT || options->layout == NCM_LAYOUT_SOURCE) {
        safe_final = ncm_plan_safe_name_wide(rendered);
        if (!safe_final) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        relative = wdup(safe_final);
        if (!relative) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        if (options->layout == NCM_LAYOUT_SOURCE && ctx->source && ctx->input_root) {
            wchar_t *full_source = wide_full_path(ctx->source);
            wchar_t *full_root = wide_full_path(ctx->input_root);
            if (!full_source || !full_root) {
                free(full_source);
                free(full_root);
                ncm_set_error(err, err_cap, "无法解析输入路径");
                goto fail;
            }
            const wchar_t *rel = path_after_prefix(full_source, full_root);
            if (!rel) {
                free(full_source);
                free(full_root);
                ncm_set_error(err, err_cap, "输入文件不在所选目录内");
                goto fail;
            }
            /* 取相对路径的父目录部分 */
            const wchar_t *last_sep = NULL;
            for (const wchar_t *p = rel; *p; ++p) {
                if (*p == L'\\' || *p == L'/') last_sep = p;
            }
            if (last_sep && last_sep > rel) {
                size_t plen = (size_t)(last_sep - rel);
                wchar_t *parent = (wchar_t *)malloc((plen + 1) * sizeof(wchar_t));
                if (!parent) {
                    free(full_source);
                    free(full_root);
                    ncm_set_error(err, err_cap, "内存不足");
                    goto fail;
                }
                memcpy(parent, rel, plen * sizeof(wchar_t));
                parent[plen] = 0;
                wchar_t *joined = wjoin(parent, safe_final);
                free(parent);
                if (!joined) {
                    free(full_source);
                    free(full_root);
                    ncm_set_error(err, err_cap, "内存不足");
                    goto fail;
                }
                free(relative);
                relative = joined;
            }
            free(full_source);
            free(full_root);
        }
    } else if (options->layout == NCM_LAYOUT_ARTIST_ALBUM) {
        wchar_t *display_artist =
            wide_blank(artist) ? wdup(L"未知歌手") : wide_trim_dup(artist);
        wchar_t *album_artist_used =
            wide_blank(album_artist) ? wdup(display_artist) : wide_trim_dup(album_artist);
        wchar_t *album_used = wide_blank(album) ? wdup(L"未知专辑") : wide_trim_dup(album);
        wchar_t *artist_part = ncm_plan_safe_name_wide(album_artist_used);
        wchar_t *album_part = ncm_plan_safe_name_wide(album_used);
        wchar_t *name_part = ncm_plan_safe_name_wide(rendered);
        if (display_artist && album_artist_used && album_used && artist_part && album_part &&
            name_part) {
            wchar_t *first = wjoin(artist_part, album_part);
            relative = first ? wjoin(first, name_part) : NULL;
            free(first);
        }
        free(display_artist);
        free(album_artist_used);
        free(album_used);
        free(artist_part);
        free(album_part);
        free(name_part);
        if (!relative) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
    } else {
        /* PLAYLIST / CUSTOM */
        wchar_t *artist_used = wide_blank(artist) ? wdup(L"未知歌手") : wdup(artist);
        wchar_t *album_artist_used =
            wide_blank(album_artist) ? wdup(artist_used ? artist_used : L"") : wdup(album_artist);
        wchar_t *album_used = wide_blank(album) ? wdup(L"未知专辑") : wdup(album);
        wchar_t *playlist_used =
            wide_blank(collection) ? wdup(L"本地转换") : wdup(collection);
        wchar_t *track_s = padded_wide(meta->track);
        wchar_t *disc_s = padded_wide(meta->disc);
        wchar_t *index_s = padded_wide(ctx->index);
        wchar_t *id_s = meta->song_id > 0 ? format_u64_wide(meta->song_id) : wdup(L"");
        wchar_t *template_w = NULL;
        if (options->layout == NCM_LAYOUT_PLAYLIST) {
            template_w = wdup(L"{playlist}/{index} - {artist} - {title}");
        } else {
            const char *tpl = options->template ? options->template : "";
            while (*tpl == ' ' || *tpl == '\t' || *tpl == '\r' || *tpl == '\n') tpl++;
            size_t tlen = strlen(tpl);
            while (tlen > 0 && (tpl[tlen - 1] == ' ' || tpl[tlen - 1] == '\t' ||
                                tpl[tlen - 1] == '\r' || tpl[tlen - 1] == '\n')) {
                tlen--;
            }
            char *trimmed = (char *)malloc(tlen + 1);
            if (trimmed) {
                memcpy(trimmed, tpl, tlen);
                trimmed[tlen] = 0;
                template_w = ncm_utf8_to_wide(trimmed);
                free(trimmed);
            }
        }
        if (!artist_used || !album_artist_used || !album_used || !playlist_used || !track_s ||
            !disc_s || !index_s || !id_s || !template_w) {
            free(artist_used);
            free(album_artist_used);
            free(album_used);
            free(playlist_used);
            free(track_s);
            free(disc_s);
            free(index_s);
            free(id_s);
            free(template_w);
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        plan_value values[] = {
            {L"artist", artist_used},
            {L"albumArtist", album_artist_used},
            {L"album", album_used},
            {L"title", title},
            {L"track", track_s},
            {L"disc", disc_s},
            {L"index", index_s},
            {L"playlist", playlist_used},
            {L"id", id_s},
            {L"quality", quality_w},
            {L"format", format_w},
        };
        size_t vcount = sizeof(values) / sizeof(values[0]);
        wchar_t *result = wdup(L"");
        if (!result) {
            ncm_set_error(err, err_cap, "内存不足");
        }
        const wchar_t *p = template_w;
        while (result && *p) {
            const wchar_t *seg_start = p;
            while (*p && *p != L'/' && *p != L'\\') p++;
            size_t seg_len = (size_t)(p - seg_start);
            if (seg_len > 0) {
                wchar_t *part = (wchar_t *)malloc((seg_len + 1) * sizeof(wchar_t));
                if (!part) {
                    free(result);
                    result = NULL;
                    break;
                }
                memcpy(part, seg_start, seg_len * sizeof(wchar_t));
                part[seg_len] = 0;
                if (!wide_blank(part)) {
                    wchar_t *rendered_seg = render_segment_wide(part, values, vcount);
                    if (!rendered_seg) {
                        free(part);
                        free(result);
                        result = NULL;
                        break;
                    }
                    wchar_t *trimmed_seg = trim_segment_wide(rendered_seg);
                    free(rendered_seg);
                    if (!trimmed_seg) {
                        free(part);
                        free(result);
                        result = NULL;
                        break;
                    }
                    if (trimmed_seg[0] != 0) {
                        wchar_t *safe_seg = ncm_plan_safe_name_wide(trimmed_seg);
                        free(trimmed_seg);
                        if (!safe_seg) {
                            free(part);
                            free(result);
                            result = NULL;
                            break;
                        }
                        wchar_t *joined = wjoin(result, safe_seg);
                        free(safe_seg);
                        free(result);
                        result = joined;
                    } else {
                        free(trimmed_seg);
                    }
                }
                free(part);
            }
            if (*p == L'/' || *p == L'\\') p++;
        }
        free(artist_used);
        free(album_artist_used);
        free(album_used);
        free(playlist_used);
        free(track_s);
        free(disc_s);
        free(index_s);
        free(id_s);
        free(template_w);
        if (!result) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        if (result[0] == 0) {
            free(result);
            result = ncm_plan_safe_name_wide(title);
        }
        relative = result;
        if (!relative) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
    }

    /* 追加扩展名并规范化 */
    {
        wchar_t *with_ext = wconcat2(relative, L".");
        wchar_t *full_rel = with_ext ? wconcat2(with_ext, format_w) : NULL;
        free(with_ext);
        if (!full_rel) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        wchar_t *desired = wjoin(ctx->directory, full_rel);
        free(full_rel);
        if (!desired) {
            ncm_set_error(err, err_cap, "内存不足");
            goto fail;
        }
        wchar_t *full_desired = wide_full_path(desired);
        wchar_t *full_dir = wide_full_path(ctx->directory);
        free(desired);
        if (!full_desired || !full_dir) {
            free(full_desired);
            free(full_dir);
            ncm_set_error(err, err_cap, "无法规范化输出路径");
            goto fail;
        }
        if (!path_after_prefix(full_desired, full_dir)) {
            free(full_desired);
            free(full_dir);
            ncm_set_error(err, err_cap, "输出路径超出保存目录");
            goto fail;
        }
        free(full_dir);
        *out_path = full_desired;
    }

    free(title_raw);
    free(artist);
    free(album);
    free(album_artist);
    free(collection);
    free(quality_w);
    free(format_w);
    free(title);
    free(rendered);
    free(safe_final);
    free(relative);
    return 0;

fail:
    free(title_raw);
    free(artist);
    free(album);
    free(album_artist);
    free(collection);
    free(quality_w);
    free(format_w);
    free(title);
    free(rendered);
    free(safe_final);
    free(relative);
    return -1;
}

/* ================= 冲突重命名与伴随文件 ================= */

wchar_t *ncm_plan_numbered(const wchar_t *desired, unsigned suffix)
{
    if (!desired) return NULL;
    if (suffix == 0) return wdup(desired);
    const wchar_t *name = file_name_part(desired);
    size_t prefix_len = (size_t)(name - desired);
    const wchar_t *dot = wcsrchr(name, L'.');
    size_t stem_len = dot ? (size_t)(dot - name) : wcslen(name);
    wchar_t suffix_text[32];
    _snwprintf(suffix_text, 31, L" (%u)", suffix);
    suffix_text[31] = 0;
    size_t suffix_len = wcslen(suffix_text);
    size_t ext_len = dot ? wcslen(dot) : 0;
    size_t total = prefix_len + stem_len + suffix_len + ext_len;
    wchar_t *out = (wchar_t *)malloc((total + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, desired, prefix_len * sizeof(wchar_t));
    memcpy(out + prefix_len, name, stem_len * sizeof(wchar_t));
    memcpy(out + prefix_len + stem_len, suffix_text, suffix_len * sizeof(wchar_t));
    if (ext_len > 0) memcpy(out + prefix_len + stem_len + suffix_len, dot, ext_len * sizeof(wchar_t));
    out[total] = 0;
    return out;
}

wchar_t *ncm_plan_companion(const wchar_t *audio, const char *extension)
{
    if (!audio || !extension) return NULL;
    wchar_t *ext_w = ncm_utf8_to_wide(extension);
    if (!ext_w) return NULL;
    const wchar_t *name = file_name_part(audio);
    size_t prefix_len = (size_t)(name - audio);
    const wchar_t *dot = wcsrchr(name, L'.');
    size_t stem_len = dot ? (size_t)(dot - name) : wcslen(name);
    size_t ext_len = wcslen(ext_w);
    wchar_t *out = (wchar_t *)malloc((prefix_len + stem_len + ext_len + 1) * sizeof(wchar_t));
    if (!out) {
        free(ext_w);
        return NULL;
    }
    memcpy(out, audio, prefix_len * sizeof(wchar_t));
    memcpy(out + prefix_len, name, stem_len * sizeof(wchar_t));
    memcpy(out + prefix_len + stem_len, ext_w, (ext_len + 1) * sizeof(wchar_t));
    free(ext_w);
    return out;
}

/* ================= 提交与附加文件 ================= */

static int move_file_ex(const wchar_t *source, const wchar_t *target, int overwrite, DWORD *out_err)
{
    if (overwrite) {
        if (path_is_file(target)) DeleteFileW(target);
        if (MoveFileExW(source, target, 0)) return 0;
        *out_err = GetLastError();
        return -1;
    }
    if (file_exists(target)) {
        *out_err = ERROR_ALREADY_EXISTS;
        return -1;
    }
    if (MoveFileExW(source, target, 0)) return 0;
    *out_err = GetLastError();
    return -1;
}

int ncm_plan_commit(const wchar_t *temporary, const wchar_t *desired, ncm_conflict_policy policy,
                    const char *const *companions, size_t companion_count, wchar_t **out_path,
                    int *out_skipped, ncm_cancel_fn cancelled, void *cancel_user, char *err,
                    size_t err_cap)
{
    if (out_path) *out_path = NULL;
    if (out_skipped) *out_skipped = 0;
    if (!temporary || !desired) {
        ncm_set_error(err, err_cap, "提交参数无效");
        return -1;
    }
    if (ensure_parent_dir(desired) != 0) {
        ncm_set_error(err, err_cap, "无法创建输出目录");
        return -1;
    }
    for (unsigned suffix = 0; suffix < 10000u; ++suffix) {
        if (cancelled && cancelled(cancel_user)) {
            ncm_set_error(err, err_cap, "转换已取消");
            return -1;
        }
        wchar_t *target = ncm_plan_numbered(desired, suffix);
        if (!target) {
            ncm_set_error(err, err_cap, "内存不足");
            return -1;
        }
        int exists = file_exists(target);
        if (exists && policy == NCM_CONFLICT_SKIP) {
            if (!path_is_file(target)) {
                char *utf8 = ncm_wide_to_utf8(target);
                ncm_set_error(err, err_cap, "目标路径不是普通文件：%s", utf8 ? utf8 : "");
                free(utf8);
                free(target);
                return -1;
            }
            if (out_path) *out_path = target;
            else free(target);
            if (out_skipped) *out_skipped = 1;
            return 0;
        }
        if (policy == NCM_CONFLICT_RENAME && exists) {
            free(target);
            continue;
        }
        if (policy == NCM_CONFLICT_RENAME && companions && companion_count > 0) {
            int conflict = 0;
            for (size_t i = 0; i < companion_count; ++i) {
                if (!companions[i]) continue;
                wchar_t *comp = ncm_plan_companion(target, companions[i]);
                if (comp && file_exists(comp)) conflict = 1;
                free(comp);
                if (conflict) break;
            }
            if (conflict) {
                free(target);
                continue;
            }
        }
        DWORD werr = 0;
        if (move_file_ex(temporary, target, policy == NCM_CONFLICT_OVERWRITE, &werr) == 0) {
            if (out_path) *out_path = target;
            else free(target);
            if (out_skipped) *out_skipped = 0;
            return 0;
        }
        free(target);
        if (policy == NCM_CONFLICT_OVERWRITE) {
            ncm_set_error(err, err_cap, "覆盖输出文件失败（错误码 %lu）", (unsigned long)werr);
            return -1;
        }
        if (werr == ERROR_ALREADY_EXISTS || werr == ERROR_FILE_EXISTS) continue;
        ncm_set_error(err, err_cap, "移动输出文件失败（错误码 %lu）", (unsigned long)werr);
        return -1;
    }
    ncm_set_error(err, err_cap, "无法确定可用的输出文件名");
    return -1;
}

int ncm_plan_write_additional(const wchar_t *target, const uint8_t *bytes, size_t len,
                              ncm_conflict_policy policy, wchar_t **out_path, char *err,
                              size_t err_cap)
{
    if (out_path) *out_path = NULL;
    if (!target || (!bytes && len > 0)) {
        ncm_set_error(err, err_cap, "写入参数无效");
        return -1;
    }
    if (ensure_parent_dir(target) != 0) {
        ncm_set_error(err, err_cap, "无法创建输出目录");
        return -1;
    }
    if (file_exists(target) && policy != NCM_CONFLICT_OVERWRITE) {
        if (path_is_file(target)) {
            ncm_buf existing;
            ncm_buf_init(&existing);
            if (read_file_all(target, &existing) == 0 && existing.len == len &&
                (len == 0 || memcmp(existing.data, bytes, len) == 0)) {
                ncm_buf_free(&existing);
                if (out_path) *out_path = wdup(target);
                return 0;
            }
            ncm_buf_free(&existing);
        }
        ncm_set_error(err, err_cap, "已有同名文件，未覆盖");
        return -1;
    }
    wchar_t ext[48];
    _snwprintf(ext, 47, L"tmp%llu", (unsigned long long)unix_nanos_now());
    ext[47] = 0;
    wchar_t *temporary = replace_stem_extension(target, ext);
    if (!temporary) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (write_file_all(temporary, bytes, len) != 0) {
        DeleteFileW(temporary);
        free(temporary);
        ncm_set_error(err, err_cap, "写入附加文件失败");
        return -1;
    }
    DWORD werr = 0;
    if (move_file_ex(temporary, target, policy == NCM_CONFLICT_OVERWRITE, &werr) != 0) {
        DeleteFileW(temporary);
        free(temporary);
        if (werr == ERROR_ALREADY_EXISTS || werr == ERROR_FILE_EXISTS) {
            ncm_set_error(err, err_cap, "已有同名文件，未覆盖");
        } else {
            ncm_set_error(err, err_cap, "写入附加文件失败（错误码 %lu）", (unsigned long)werr);
        }
        return -1;
    }
    free(temporary);
    if (out_path) *out_path = wdup(target);
    return 0;
}

/* ================= M3U8 与空间检查 ================= */

int ncm_plan_write_playlist(const wchar_t *directory, const char *name,
                            const ncm_playlist_entry *entries, size_t count,
                            ncm_conflict_policy policy, wchar_t **out_path, char *err,
                            size_t err_cap)
{
    if (out_path) *out_path = NULL;
    if (!directory) {
        ncm_set_error(err, err_cap, "歌单目录无效");
        return -1;
    }
    size_t usable = 0;
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].path && path_is_file(entries[i].path)) usable++;
    }
    if (usable == 0) return 0;

    const char *display_name = NULL;
    char *safe_name = (name && name[0]) ? ncm_plan_safe_name(name) : NULL;
    if (safe_name && safe_name[0] == 0) {
        free(safe_name);
        safe_name = NULL;
    }
    const char *base_name = safe_name ? safe_name : "歌单";
    (void)display_name;
    wchar_t *base_w = ncm_utf8_to_wide(base_name);
    free(safe_name);
    if (!base_w) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    wchar_t *file_name_w = wconcat2(base_w, L".m3u8");
    free(base_w);
    if (!file_name_w) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    wchar_t *desired = wjoin(directory, file_name_w);
    free(file_name_w);
    if (!desired) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }

    wchar_t *full_dir = wide_full_path(directory);
    ncm_buf text;
    ncm_buf_init(&text);
    ncm_buf_append_str(&text, "#EXTM3U\n");
    int failed = 0;
    for (size_t i = 0; i < count && !failed; ++i) {
        const ncm_playlist_entry *entry = &entries[i];
        if (!entry->path || !path_is_file(entry->path)) continue;
        long long seconds = entry->duration_ms > 0 ? (long long)(entry->duration_ms / 1000) : -1;
        char label[512];
        const char *artist = entry->artist ? entry->artist : "";
        const char *title = entry->title ? entry->title : "";
        snprintf(label, sizeof(label), "%s - %s", artist, title);
        for (char *p = label; *p; ++p) {
            if (*p == '\r' || *p == '\n') *p = ' ';
        }
        if (ncm_buf_printf(&text, "#EXTINF:%lld,%s\n", seconds, label) != 0) {
            failed = 1;
            break;
        }
        wchar_t *full_entry = wide_full_path(entry->path);
        const wchar_t *rel = NULL;
        if (full_entry && full_dir) rel = path_after_prefix(full_entry, full_dir);
        if (rel && *rel) {
            char *rel_utf8 = ncm_wide_to_utf8(rel);
            if (!rel_utf8) {
                failed = 1;
            } else {
                for (char *p = rel_utf8; *p; ++p) {
                    if (*p == '\\') *p = '/';
                }
                if (ncm_buf_printf(&text, "./%s\n", rel_utf8) != 0) failed = 1;
                free(rel_utf8);
            }
        } else {
            char *abs_utf8 = ncm_wide_to_utf8(entry->path);
            if (!abs_utf8) {
                failed = 1;
            } else {
                for (char *p = abs_utf8; *p; ++p) {
                    if (*p == '\\') *p = '/';
                }
                if (ncm_buf_printf(&text, "%s\n", abs_utf8) != 0) failed = 1;
                free(abs_utf8);
            }
        }
        free(full_entry);
    }
    free(full_dir);
    if (failed) {
        ncm_buf_free(&text);
        free(desired);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (ensure_dir(directory) != 0) {
        ncm_buf_free(&text);
        free(desired);
        ncm_set_error(err, err_cap, "无法创建输出目录");
        return -1;
    }
    wchar_t *temporary = replace_stem_extension(desired, L"m3u8.part");
    if (!temporary) {
        ncm_buf_free(&text);
        free(desired);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (write_file_all(temporary, text.data, text.len) != 0) {
        ncm_buf_free(&text);
        free(temporary);
        free(desired);
        ncm_set_error(err, err_cap, "无法写入歌单文件");
        return -1;
    }
    ncm_buf_free(&text);
    int rc = ncm_plan_commit(temporary, desired, policy, NULL, 0, out_path, NULL, NULL, NULL, err,
                             err_cap);
    DeleteFileW(temporary);
    free(temporary);
    free(desired);
    return rc;
}

void ncm_plan_format_bytes(uint64_t bytes, char *out, size_t cap)
{
    const double gb = 1024.0 * 1024.0 * 1024.0;
    const double mb = 1024.0 * 1024.0;
    const double kb = 1024.0;
    double value = (double)bytes;
    if (value >= gb) {
        snprintf(out, cap, "%.2f GB", value / gb);
    } else if (value >= mb) {
        snprintf(out, cap, "%.1f MB", value / mb);
    } else if (value >= kb) {
        snprintf(out, cap, "%.1f KB", value / kb);
    } else {
        snprintf(out, cap, "%llu B", (unsigned long long)bytes);
    }
}

int ncm_plan_check_space(const wchar_t *directory, uint64_t audio_bytes, int rewrite, char *err,
                         size_t err_cap)
{
    if (audio_bytes == 0) return 0;
    if (!directory) {
        ncm_set_error(err, err_cap, "输出目录无效");
        return -1;
    }
    if (ensure_dir(directory) != 0) {
        ncm_set_error(err, err_cap, "无法创建输出目录");
        return -1;
    }
    uint64_t factor = rewrite ? 2 : 1;
    const uint64_t margin = 16ull * 1024ull * 1024ull;
    if (audio_bytes > (UINT64_MAX - margin) / factor) {
        ncm_set_error(err, err_cap, "文件过大，无法估算保存空间");
        return -1;
    }
    uint64_t required = audio_bytes * factor + margin;
    ULARGE_INTEGER available;
    if (!GetDiskFreeSpaceExW(directory, &available, NULL, NULL)) {
        ncm_set_error(err, err_cap, "无法读取磁盘剩余空间");
        return -1;
    }
    if (available.QuadPart < required) {
        char size_text[48];
        ncm_plan_format_bytes(required, size_text, sizeof(size_text));
        ncm_set_error(err, err_cap, "保存目录空间不足，预计需要至少 %s", size_text);
        return -1;
    }
    return 0;
}

wchar_t *ncm_plan_temp_path(const wchar_t *directory, const char *prefix, const char *extension)
{
    if (!directory) return NULL;
    wchar_t *prefix_w = ncm_utf8_to_wide(prefix ? prefix : "");
    wchar_t *ext_w = ncm_utf8_to_wide(extension ? extension : "");
    if (!prefix_w || !ext_w) {
        free(prefix_w);
        free(ext_w);
        return NULL;
    }
    wchar_t name[512];
    _snwprintf(name, 511, L"%ls%lu-%llu%ls", prefix_w, (unsigned long)GetCurrentProcessId(),
               (unsigned long long)unix_nanos_now(), ext_w);
    name[511] = 0;
    free(prefix_w);
    free(ext_w);
    return wjoin(directory, name);
}

wchar_t *ncm_plan_normalize(const wchar_t *path)
{
    return wide_full_path(path);
}
