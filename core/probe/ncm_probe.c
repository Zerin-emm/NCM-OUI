#include "ncm_probe.h"

#include <ctype.h>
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
#include <shlobj.h>

#include "../json/ncm_json.h"

static const uint64_t LIBRARY_FILE_LIMIT = 64ull * 1024ull * 1024ull;

/* ================= 列表辅助 ================= */

void ncm_path_list_init(ncm_path_list *list)
{
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

void ncm_path_list_free(ncm_path_list *list)
{
    if (!list) return;
    for (size_t i = 0; i < list->count; ++i) free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int list_find(const ncm_path_list *list, const wchar_t *path)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (_wcsicmp(list->items[i], path) == 0) return (int)i;
    }
    return -1;
}

static int list_push(ncm_path_list *list, const wchar_t *path)
{
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 8;
        wchar_t **next = (wchar_t **)realloc(list->items, cap * sizeof(wchar_t *));
        if (!next) return -1;
        list->items = next;
        list->cap = cap;
    }
    wchar_t *copy = (wchar_t *)malloc((wcslen(path) + 1) * sizeof(wchar_t));
    if (!copy) return -1;
    wcscpy(copy, path);
    list->items[list->count++] = copy;
    return 0;
}

static int list_push_unique(ncm_path_list *list, const wchar_t *path)
{
    if (list_find(list, path) >= 0) return 0;
    return list_push(list, path);
}

/* ================= 路径与文件辅助 ================= */

static int wide_is_dir(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int wide_is_file(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static wchar_t *wdup(const wchar_t *text)
{
    if (!text) text = L"";
    size_t len = wcslen(text);
    wchar_t *out = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (out) memcpy(out, text, (len + 1) * sizeof(wchar_t));
    return out;
}

static wchar_t *wjoin(const wchar_t *base, const wchar_t *sub)
{
    while (*sub == L'\\' || *sub == L'/') sub++;
    size_t bl = wcslen(base), sl = wcslen(sub);
    if (bl == 0) return wdup(sub);
    int sep = (base[bl - 1] != L'\\' && base[bl - 1] != L'/');
    wchar_t *out = (wchar_t *)malloc((bl + (size_t)sep + sl + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, base, bl * sizeof(wchar_t));
    if (sep) out[bl] = L'\\';
    memcpy(out + bl + sep, sub, (sl + 1) * sizeof(wchar_t));
    return out;
}

static wchar_t *env_wide(const wchar_t *name)
{
    DWORD need = GetEnvironmentVariableW(name, NULL, 0);
    if (need == 0) return NULL;
    wchar_t *buf = (wchar_t *)malloc((size_t)need * sizeof(wchar_t));
    if (!buf) return NULL;
    DWORD got = GetEnvironmentVariableW(name, buf, need);
    if (got == 0 || got >= need) {
        free(buf);
        return NULL;
    }
    return buf;
}

static int read_whole_file(const wchar_t *path, uint8_t **out_data, size_t *out_len,
                           uint64_t max_size)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 ||
        (uint64_t)size.QuadPart > max_size) {
        CloseHandle(h);
        return -1;
    }
    size_t total = (size_t)size.QuadPart;
    uint8_t *data = (uint8_t *)malloc(total + 1);
    if (!data) {
        CloseHandle(h);
        return -1;
    }
    size_t done = 0;
    while (done < total) {
        DWORD chunk = (DWORD)((total - done) > 0x40000000u ? 0x40000000u : (total - done));
        DWORD got = 0;
        if (!ReadFile(h, data + done, chunk, &got, NULL) || got == 0) {
            free(data);
            CloseHandle(h);
            return -1;
        }
        done += got;
    }
    data[total] = 0;
    CloseHandle(h);
    *out_data = data;
    *out_len = total;
    return 0;
}

/* ================= library.dat 扫描 ================= */

typedef struct dir_count {
    wchar_t *directory;
    size_t count;
} dir_count;

static int dir_count_compare(const void *a, const void *b)
{
    const dir_count *left = (const dir_count *)a;
    const dir_count *right = (const dir_count *)b;
    if (left->count != right->count) return left->count < right->count ? 1 : -1;
    return wcscmp(left->directory, right->directory);
}

static int is_ascii_alpha(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

void ncm_probe_extract_from_bytes(const uint8_t *bytes, size_t len, ncm_path_list *out)
{
    if (!out) return;
    ncm_path_list_init(out);
    if (!bytes) return;
    dir_count *entries = NULL;
    size_t entry_count = 0, entry_cap = 0;

    size_t index = 0;
    while (index + 4 <= len) {
        /* 大小写不敏感查找 ".ncm" */
        size_t found = (size_t)-1;
        for (size_t i = index; i + 4 <= len; ++i) {
            if (bytes[i] == '.' && (bytes[i + 1] == 'n' || bytes[i + 1] == 'N') &&
                (bytes[i + 2] == 'c' || bytes[i + 2] == 'C') &&
                (bytes[i + 3] == 'm' || bytes[i + 3] == 'M')) {
                found = i;
                break;
            }
        }
        if (found == (size_t)-1) break;
        size_t dot = found;
        size_t end = dot + 4;
        size_t scan = dot;
        while (scan > 0 && dot - scan < 600 && bytes[scan - 1] >= 0x20) scan--;
        size_t chunk_len = end - scan;
        const uint8_t *chunk = bytes + scan;
        /* 取最后一次出现的盘符前缀（字母 + ':' + '\\'） */
        size_t start = (size_t)-1;
        for (size_t cursor = 1; cursor + 1 < chunk_len; ++cursor) {
            if (chunk[cursor] == ':' && chunk[cursor + 1] == '\\' &&
                is_ascii_alpha(chunk[cursor - 1])) {
                start = cursor - 1;
            }
        }
        if (start != (size_t)-1) {
            /* 仅接受合法 UTF-8 */
            int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                           (const char *)chunk + start,
                                           (int)(chunk_len - start), NULL, 0);
            if (wlen > 0) {
                wchar_t *wide = (wchar_t *)malloc(((size_t)wlen + 1) * sizeof(wchar_t));
                if (wide) {
                    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)chunk + start,
                                        (int)(chunk_len - start), wide, wlen);
                    wide[wlen] = 0;
                    /* trim */
                    wchar_t *ws = wide;
                    while (*ws && iswspace(*ws)) ws++;
                    wchar_t *we = ws + wcslen(ws);
                    while (we > ws && iswspace(we[-1])) we--;
                    *we = 0;
                    /* parent：去掉最后一个路径分隔符之后的部分 */
                    wchar_t *last_sep = NULL;
                    for (wchar_t *p = ws; *p; ++p) {
                        if (*p == L'\\' || *p == L'/') last_sep = p;
                    }
                    if (last_sep && last_sep > ws) {
                        size_t dir_len = (size_t)(last_sep - ws);
                        wchar_t *directory = (wchar_t *)malloc((dir_len + 1) * sizeof(wchar_t));
                        if (directory) {
                            memcpy(directory, ws, dir_len * sizeof(wchar_t));
                            directory[dir_len] = 0;
                            if (wcslen(directory) > 3) {
                                size_t found_entry = (size_t)-1;
                                for (size_t i = 0; i < entry_count; ++i) {
                                    if (wcscmp(entries[i].directory, directory) == 0) {
                                        found_entry = i;
                                        break;
                                    }
                                }
                                if (found_entry != (size_t)-1) {
                                    entries[found_entry].count++;
                                    free(directory);
                                } else {
                                    if (entry_count == entry_cap) {
                                        size_t cap = entry_cap ? entry_cap * 2 : 8;
                                        dir_count *next =
                                            (dir_count *)realloc(entries, cap * sizeof(dir_count));
                                        if (next) {
                                            entries = next;
                                            entry_cap = cap;
                                        }
                                    }
                                    if (entry_count < entry_cap) {
                                        entries[entry_count].directory = directory;
                                        entries[entry_count].count = 1;
                                        entry_count++;
                                    } else {
                                        free(directory);
                                    }
                                }
                            } else {
                                free(directory);
                            }
                        }
                    }
                    free(wide);
                }
            }
        }
        index = end;
    }

    if (entry_count > 0) {
        qsort(entries, entry_count, sizeof(dir_count), dir_count_compare);
        for (size_t i = 0; i < entry_count; ++i) {
            list_push(out, entries[i].directory);
            free(entries[i].directory);
        }
    }
    free(entries);
}

/* ================= 配置文本解析（JSON / INI） ================= */

static char *trim_dup(const char *text, size_t start, size_t end)
{
    while (start < end && isspace((unsigned char)text[start])) start++;
    while (end > start && isspace((unsigned char)text[end - 1])) end--;
    char *out = (char *)malloc(end - start + 1);
    if (!out) return NULL;
    memcpy(out, text + start, end - start);
    out[end - start] = 0;
    return out;
}

static char *ascii_lower_dup(const char *text)
{
    char *out = (char *)malloc(strlen(text) + 1);
    if (!out) return NULL;
    size_t i = 0;
    for (; text[i]; ++i) {
        char c = text[i];
        out[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    out[i] = 0;
    return out;
}

static int str_contains(const char *hay, const char *needle)
{
    return strstr(hay, needle) != NULL;
}

static void add_candidate(ncm_path_list *target, const char *raw)
{
    if (!raw) return;
    char *trimmed = trim_dup(raw, 0, strlen(raw));
    if (!trimmed) return;
    if (trimmed[0] == 0 || strlen(trimmed) > 512 * 4) {
        free(trimmed);
        return;
    }
    wchar_t *wide = ncm_utf8_to_wide(trimmed);
    free(trimmed);
    if (!wide) return;
    if (wcslen(wide) > 512) {
        free(wide);
        return;
    }
    size_t len = wcslen(wide);
    int absolute = (len >= 3 && iswalpha(wide[0]) && wide[1] == L':' &&
                    (wide[2] == L'\\' || wide[2] == L'/')) ||
                   (len >= 2 && wide[0] == L'\\' && wide[1] == L'\\');
    if (!absolute) {
        free(wide);
        return;
    }
    if (wide_is_dir(wide)) list_push_unique(target, wide);
    free(wide);
}

static int interesting_key(const char *lower)
{
    static const char *names[] = {"path", "downloadpath", "downloaddir",
                                  "musicfolder", "dir", "savepath"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strcmp(lower, names[i]) == 0) return 1;
    }
    return str_contains(lower, "download") || str_contains(lower, "music");
}

static void extract_json_paths(const ncm_json *value, ncm_path_list *target)
{
    if (!value) return;
    if (value->type == NCM_JSON_OBJECT) {
        for (size_t i = 0; i < value->count; ++i) {
            const ncm_json *item = value->items[i];
            char *lower = ascii_lower_dup(value->keys[i]);
            if (!lower) continue;
            if (item->type == NCM_JSON_STRING) {
                if (interesting_key(lower)) {
                    const char *raw = item->string ? item->string : "";
                    char *raw_lower = ascii_lower_dup(raw);
                    if (raw_lower) {
                        if (!str_contains(raw_lower, "cache") ||
                            str_contains(raw_lower, "cloudmusic")) {
                            add_candidate(target, raw);
                        }
                        free(raw_lower);
                    }
                }
            } else {
                extract_json_paths(item, target);
            }
            free(lower);
        }
    } else if (value->type == NCM_JSON_ARRAY) {
        for (size_t i = 0; i < value->count; ++i) {
            extract_json_paths(value->items[i], target);
        }
    }
}

static void extract_ini_paths(const char *text, ncm_path_list *target)
{
    const char *p = text;
    while (*p) {
        const char *line_start = p;
        while (*p && *p != '\n') p++;
        const char *line_end = p;
        if (line_end > line_start && line_end[-1] == '\r') line_end--;
        if (*p == '\n') p++;
        const char *eq = (const char *)memchr(line_start, '=', (size_t)(line_end - line_start));
        if (!eq) continue;
        char *key = trim_dup(text, (size_t)(line_start - text), (size_t)(eq - text));
        if (!key) continue;
        char *key_lower = ascii_lower_dup(key);
        free(key);
        if (!key_lower) continue;
        size_t vs = (size_t)(eq + 1 - text);
        size_t ve = (size_t)(line_end - text);
        char *value = trim_dup(text, vs, ve);
        if (value) {
            size_t vlen = strlen(value);
            if (vlen >= 2 && value[0] == '"' && value[vlen - 1] == '"') {
                char *inner = trim_dup(value + 1, 0, vlen - 2);
                free(value);
                value = inner;
            }
        }
        if (value && (str_contains(key_lower, "download") || str_contains(key_lower, "music") ||
                      strcmp(key_lower, "path") == 0 || strcmp(key_lower, "dir") == 0)) {
            add_candidate(target, value);
        }
        free(value);
        free(key_lower);
    }
}

void ncm_probe_extract_config_text(const char *text, ncm_path_list *out)
{
    if (!out) return;
    ncm_path_list_init(out);
    if (!text) return;
    const char *start = text;
    while (*start && isspace((unsigned char)*start)) start++;
    size_t len = strlen(start);
    while (len > 0 && isspace((unsigned char)start[len - 1])) len--;
    if (len == 0) return;
    if (start[0] == '{') {
        ncm_json *root = ncm_json_parse(start, len);
        if (root) {
            extract_json_paths(root, out);
            ncm_json_free(root);
        }
    } else {
        extract_ini_paths(start, out);
    }
}

/* ================= 目录探测 ================= */

static void library_download_directories(ncm_path_list *out)
{
    ncm_path_list_init(out);
    wchar_t *local = env_wide(L"LOCALAPPDATA");
    if (!local) return;
    const wchar_t *suffixes[] = {L"\\NetEase\\CloudMusic\\Library",
                                 L"\\Netease\\CloudMusic\\Library"};
    const wchar_t *names[] = {L"library.dat", L"library_bak.dat"};
    for (size_t s = 0; s < sizeof(suffixes) / sizeof(suffixes[0]); ++s) {
        wchar_t *dir = wjoin(local, suffixes[s]);
        if (!dir) continue;
        for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); ++n) {
            wchar_t *path = wjoin(dir, names[n]);
            if (!path) continue;
            if (wide_is_file(path)) {
                uint8_t *bytes = NULL;
                size_t len = 0;
                if (read_whole_file(path, &bytes, &len, LIBRARY_FILE_LIMIT) == 0) {
                    ncm_path_list extracted;
                    ncm_probe_extract_from_bytes(bytes, len, &extracted);
                    free(bytes);
                    for (size_t i = 0; i < extracted.count; ++i) {
                        if (wide_is_dir(extracted.items[i])) list_push_unique(out, extracted.items[i]);
                    }
                    ncm_path_list_free(&extracted);
                    if (out->count > 0) {
                        free(path);
                        free(dir);
                        free(local);
                        return;
                    }
                }
            }
            free(path);
        }
        free(dir);
    }
    free(local);
}

static void legacy_config_directories(ncm_path_list *out)
{
    ncm_path_list_init(out);
    const wchar_t *names[] = {L"setting", L"setting.json", L"setting.ini",
                              L"netease-cloud-music.ini"};
    ncm_path_list dirs;
    ncm_path_list_init(&dirs);
    wchar_t *local = env_wide(L"LOCALAPPDATA");
    if (local) {
        wchar_t *d1 = wjoin(local, L"\\NetEase\\CloudMusic\\conf");
        wchar_t *d2 = wjoin(local, L"\\Netease\\CloudMusic\\conf");
        if (d1) list_push(&dirs, d1);
        if (d2) list_push(&dirs, d2);
        free(d1);
        free(d2);
    }
    free(local);
    wchar_t *home = env_wide(L"USERPROFILE");
    if (home) {
        wchar_t *d1 = wjoin(home, L"\\AppData\\Local\\NetEase\\CloudMusic\\conf");
        wchar_t *d2 = wjoin(home, L"\\.cache\\netease-cloud-music");
        wchar_t *d3 = wjoin(home, L"\\.config\\netease-cloud-music");
        if (d1) list_push(&dirs, d1);
        if (d2) list_push(&dirs, d2);
        if (d3) list_push(&dirs, d3);
        free(d1);
        free(d2);
        free(d3);
    }
    free(home);
    for (size_t i = 0; i < dirs.count; ++i) {
        for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); ++n) {
            wchar_t *path = wjoin(dirs.items[i], names[n]);
            if (!path) continue;
            if (wide_is_file(path)) {
                uint8_t *bytes = NULL;
                size_t len = 0;
                if (read_whole_file(path, &bytes, &len, 2ull * 1024ull * 1024ull) == 0) {
                    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)bytes,
                                            (int)len, NULL, 0) > 0) {
                        ncm_path_list extracted;
                        ncm_probe_extract_config_text((const char *)bytes, &extracted);
                        for (size_t k = 0; k < extracted.count; ++k) {
                            list_push_unique(out, extracted.items[k]);
                        }
                        ncm_path_list_free(&extracted);
                    }
                    free(bytes);
                }
            }
            free(path);
        }
    }
    ncm_path_list_free(&dirs);
}

static void default_candidates(ncm_path_list *out)
{
    ncm_path_list_init(out);
    wchar_t *home = env_wide(L"USERPROFILE");
    if (home) {
        const wchar_t *suffixes[] = {
            L"\\Music\\CloudMusic\\VipSongsDownload", L"\\Music\\CloudMusic",
            L"\\My Music\\CloudMusic\\VipSongsDownload", L"\\My Music\\CloudMusic",
            L"\\Downloads\\CloudMusic",
        };
        for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
            wchar_t *path = wjoin(home, suffixes[i]);
            if (path) {
                list_push(out, path);
                free(path);
            }
        }
    }
    free(home);
    wchar_t audio[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_MYMUSIC, NULL, 0, audio) == S_OK) {
        wchar_t *c1 = wjoin(audio, L"\\CloudMusic\\VipSongsDownload");
        wchar_t *c2 = wjoin(audio, L"\\CloudMusic");
        if (c1) {
            list_push(out, c1);
            free(c1);
        }
        if (c2) {
            list_push(out, c2);
            free(c2);
        }
    }
    for (wchar_t letter = L'C'; letter <= L'Z'; ++letter) {
        wchar_t root[4] = {letter, L':', L'\\', 0};
        if (!wide_is_dir(root)) continue;
        wchar_t *cloud = wjoin(root, L"CloudMusic");
        if (!cloud) continue;
        wchar_t *vip = wjoin(cloud, L"VipSongsDownload");
        if (vip) {
            list_push(out, vip);
            free(vip);
        }
        wchar_t *exe = wjoin(cloud, L"cloudmusic.exe");
        if (!exe || !wide_is_file(exe)) list_push(out, cloud);
        free(exe);
        free(cloud);
    }
}

static int is_parent_dir(const wchar_t *candidate, const wchar_t *other)
{
    size_t clen = wcslen(candidate);
    while (clen > 1 && (candidate[clen - 1] == L'\\' || candidate[clen - 1] == L'/')) clen--;
    if (_wcsnicmp(other, candidate, clen) != 0) return 0;
    return other[clen] == L'\\' || other[clen] == L'/';
}

void ncm_probe_prune_most_specific(ncm_path_list *list)
{
    if (!list) return;
    /* 去重（忽略重复项，保留首次出现） */
    size_t unique = 0;
    for (size_t i = 0; i < list->count; ++i) {
        int duplicate = 0;
        for (size_t k = 0; k < unique; ++k) {
            if (_wcsicmp(list->items[k], list->items[i]) == 0) {
                duplicate = 1;
                break;
            }
        }
        if (duplicate) {
            free(list->items[i]);
        } else {
            list->items[unique++] = list->items[i];
        }
    }
    list->count = unique;
    /* 仅保留不是其他候选上级目录的项 */
    size_t kept = 0;
    for (size_t i = 0; i < list->count; ++i) {
        int has_child = 0;
        for (size_t k = 0; k < list->count; ++k) {
            if (k == i) continue;
            if (_wcsicmp(list->items[k], list->items[i]) == 0) continue;
            if (is_parent_dir(list->items[i], list->items[k])) {
                has_child = 1;
                break;
            }
        }
        if (has_child) {
            free(list->items[i]);
        } else {
            list->items[kept++] = list->items[i];
        }
    }
    list->count = kept;
}

int ncm_probe_detect(ncm_path_list *out)
{
    ncm_path_list_init(out);
    ncm_path_list from_library;
    library_download_directories(&from_library);
    if (from_library.count > 0) {
        ncm_probe_prune_most_specific(&from_library);
        *out = from_library;
        return 0;
    }
    ncm_path_list_free(&from_library);

    ncm_path_list legacy;
    legacy_config_directories(&legacy);
    ncm_path_list defaults;
    default_candidates(&defaults);
    for (size_t i = 0; i < defaults.count; ++i) {
        if (wide_is_dir(defaults.items[i])) list_push_unique(&legacy, defaults.items[i]);
    }
    ncm_path_list_free(&defaults);
    ncm_probe_prune_most_specific(&legacy);
    *out = legacy;
    return 0;
}
