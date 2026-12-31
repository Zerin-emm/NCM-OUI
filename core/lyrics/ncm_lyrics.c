#include "ncm_lyrics.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../json/ncm_json.h"
#include "../net/ncm_http.h"

/* ================= 基础文本辅助 ================= */

static int is_ascii_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static int blank_slice(const char *text, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        if (!is_ascii_space(text[i])) return 0;
    }
    return 1;
}

static int blank_utf8(const char *text)
{
    if (!text) return 1;
    return blank_slice(text, strlen(text));
}

static void trim_range(const char *text, size_t start, size_t end, size_t *out_start,
                       size_t *out_end)
{
    while (start < end && is_ascii_space(text[start])) start++;
    while (end > start && is_ascii_space(text[end - 1])) end--;
    *out_start = start;
    *out_end = end;
}

static char *slice_dup(const char *text, size_t len)
{
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    memcpy(out, text, len);
    out[len] = 0;
    return out;
}

/* ================= 歌词对象 ================= */

void ncm_lyrics_init(ncm_lyrics *lyrics)
{
    memset(lyrics, 0, sizeof(*lyrics));
    lyrics->state = NCM_LYRICS_UNAVAILABLE;
    lyrics->original = ncm_strdup("");
    lyrics->translated = ncm_strdup("");
    lyrics->romanized = ncm_strdup("");
}

void ncm_lyrics_free(ncm_lyrics *lyrics)
{
    if (!lyrics) return;
    free(lyrics->original);
    free(lyrics->translated);
    free(lyrics->romanized);
    memset(lyrics, 0, sizeof(*lyrics));
    lyrics->state = NCM_LYRICS_UNAVAILABLE;
}

void ncm_lyrics_from_local(ncm_lyrics *lyrics, const char *text)
{
    ncm_lyrics_free(lyrics);
    lyrics->original = ncm_strdup(text ? text : "");
    lyrics->translated = ncm_strdup("");
    lyrics->romanized = ncm_strdup("");
    lyrics->state = blank_utf8(lyrics->original) ? NCM_LYRICS_UNAVAILABLE : NCM_LYRICS_AVAILABLE;
}

/* ================= 时间戳与行解析 ================= */

int ncm_lyrics_parse_timestamp(const char *text, uint64_t *out_ms)
{
    size_t len = strlen(text);
    const char *colon = (const char *)memchr(text, ':', len);
    if (!colon) return 0;
    size_t minutes_len = (size_t)(colon - text);
    if (minutes_len == 0 || minutes_len > 3) return 0;
    for (size_t i = 0; i < minutes_len; ++i) {
        if (text[i] < '0' || text[i] > '9') return 0;
    }
    const char *rest = colon + 1;
    size_t rest_len = len - minutes_len - 1;
    const char *sep = NULL;
    for (size_t i = 0; i < rest_len; ++i) {
        if (rest[i] == '.' || rest[i] == ':') {
            sep = rest + i;
            break;
        }
    }
    size_t seconds_len = sep ? (size_t)(sep - rest) : rest_len;
    if (seconds_len != 2) return 0;
    for (size_t i = 0; i < 2; ++i) {
        if (rest[i] < '0' || rest[i] > '9') return 0;
    }
    uint64_t seconds = (uint64_t)(rest[0] - '0') * 10 + (uint64_t)(rest[1] - '0');
    if (seconds >= 60) return 0;
    uint64_t millis = 0;
    if (sep) {
        const char *frac = sep + 1;
        size_t frac_len = rest_len - seconds_len - 1;
        if (frac_len == 0 || frac_len > 3) return 0;
        for (size_t i = 0; i < frac_len; ++i) {
            if (frac[i] < '0' || frac[i] > '9') return 0;
            millis = millis * 10 + (uint64_t)(frac[i] - '0');
        }
        for (size_t i = frac_len; i < 3; ++i) millis *= 10;
    }
    uint64_t minutes = 0;
    for (size_t i = 0; i < minutes_len; ++i) {
        minutes = minutes * 10 + (uint64_t)(text[i] - '0');
    }
    if (out_ms) *out_ms = minutes * 60000 + seconds * 1000 + millis;
    return 1;
}

static int parse_offset_line(const char *line, size_t len, long long *out)
{
    size_t start = 0, end = 0;
    trim_range(line, 0, len, &start, &end);
    if (end - start < 9) return 0;
    if (memcmp(line + start, "[offset:", 8) != 0) return 0;
    if (line[end - 1] != ']') return 0;
    size_t inner_start = start + 8;
    size_t inner_end = end - 1;
    size_t vs = inner_start, ve = inner_end;
    trim_range(line, inner_start, inner_end, &vs, &ve);
    if (ve == vs) return 0;
    char temp[64];
    size_t n = ve - vs;
    if (n >= sizeof(temp)) return 0;
    memcpy(temp, line + vs, n);
    temp[n] = 0;
    char *endptr = NULL;
    long long value = strtoll(temp, &endptr, 10);
    if (!endptr || *endptr != 0) return 0;
    if (out) *out = value;
    return 1;
}

static int parse_credit(const char *line, size_t len, long long *out_time, char **out_credit)
{
    ncm_json *root = ncm_json_parse(line, len);
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        return 0;
    }
    const ncm_json *time_value = ncm_json_get(root, "t");
    long long time = 0;
    int has_time = 0;
    if (time_value) {
        if (time_value->type == NCM_JSON_NUMBER) {
            time = (long long)time_value->number;
            has_time = 1;
        } else if (time_value->type == NCM_JSON_STRING) {
            char *endptr = NULL;
            long long parsed = strtoll(time_value->string, &endptr, 10);
            if (endptr && *endptr == 0 && time_value->string[0]) {
                time = parsed;
                has_time = 1;
            }
        }
    }
    const ncm_json *items = ncm_json_get(root, "c");
    if (!has_time || !items || items->type != NCM_JSON_ARRAY) {
        ncm_json_free(root);
        return 0;
    }
    ncm_buf credit;
    ncm_buf_init(&credit);
    for (size_t i = 0; i < items->count; ++i) {
        const ncm_json *part = items->items[i];
        if (part->type != NCM_JSON_OBJECT) continue;
        const ncm_json *tx = ncm_json_get(part, "tx");
        if (tx && tx->type == NCM_JSON_STRING) ncm_buf_append_str(&credit, tx->string);
    }
    ncm_json_free(root);
    char *text = ncm_buf_cstr(&credit);
    if (!text) {
        ncm_buf_free(&credit);
        return 0;
    }
    char *copy = ncm_strdup(text);
    ncm_buf_free(&credit);
    if (!copy) return 0;
    if (out_time) *out_time = time;
    if (out_credit) *out_credit = copy;
    else free(copy);
    return 1;
}

typedef struct time_list {
    uint64_t *items;
    size_t count;
    size_t cap;
} time_list;

static void time_list_free(time_list *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int time_list_push(time_list *list, uint64_t value)
{
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 8;
        uint64_t *next = (uint64_t *)realloc(list->items, cap * sizeof(uint64_t));
        if (!next) return -1;
        list->items = next;
        list->cap = cap;
    }
    list->items[list->count++] = value;
    return 0;
}

/* 解析行首连续的时间标签，返回消耗的字节数 */
static size_t parse_time_tags(const char *line, size_t line_len, long long offset, time_list *times)
{
    size_t end = 0;
    for (;;) {
        size_t pos = end;
        if (pos >= line_len) break;
        while (pos < line_len && is_ascii_space(line[pos])) pos++;
        if (pos >= line_len || line[pos] != '[') break;
        const char *close = NULL;
        for (size_t i = pos + 1; i < line_len; ++i) {
            if (line[i] == ']') {
                close = line + i;
                break;
            }
        }
        if (!close) break;
        size_t inside_len = (size_t)(close - (line + pos + 1));
        char inside[64];
        if (inside_len >= sizeof(inside)) break;
        memcpy(inside, line + pos + 1, inside_len);
        inside[inside_len] = 0;
        uint64_t ms = 0;
        if (!ncm_lyrics_parse_timestamp(inside, &ms)) break;
        long long adjusted = (long long)ms - offset;
        if (adjusted < 0) adjusted = 0;
        if (time_list_push(times, (uint64_t)adjusted) != 0) break;
        end = (size_t)(close - line) + 1;
    }
    return end;
}

/* ================= 时间轴合并 ================= */

typedef struct tl_entry {
    uint64_t time;
    char **lines;
    size_t count;
    size_t cap;
} tl_entry;

typedef struct timeline {
    tl_entry *entries;
    size_t count;
    size_t cap;
} timeline;

static void timeline_free(timeline *tl)
{
    for (size_t i = 0; i < tl->count; ++i) {
        for (size_t k = 0; k < tl->entries[i].count; ++k) free(tl->entries[i].lines[k]);
        free(tl->entries[i].lines);
    }
    free(tl->entries);
    tl->entries = NULL;
    tl->count = 0;
    tl->cap = 0;
}

typedef struct str_list {
    char **items;
    size_t count;
    size_t cap;
} str_list;

static void str_list_free(str_list *list)
{
    for (size_t i = 0; i < list->count; ++i) free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int str_list_push_unique(str_list *list, const char *text)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (strcmp(list->items[i], text) == 0) return 0;
    }
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 8;
        char **next = (char **)realloc(list->items, cap * sizeof(char *));
        if (!next) return -1;
        list->items = next;
        list->cap = cap;
    }
    char *copy = ncm_strdup(text);
    if (!copy) return -1;
    list->items[list->count++] = copy;
    return 0;
}

static int timeline_push_unique(timeline *tl, uint64_t time, const char *text)
{
    size_t index = 0;
    while (index < tl->count && tl->entries[index].time < time) index++;
    if (index < tl->count && tl->entries[index].time == time) {
        for (size_t k = 0; k < tl->entries[index].count; ++k) {
            if (strcmp(tl->entries[index].lines[k], text) == 0) return 0;
        }
        tl_entry *entry = &tl->entries[index];
        if (entry->count == entry->cap) {
            size_t cap = entry->cap ? entry->cap * 2 : 4;
            char **next = (char **)realloc(entry->lines, cap * sizeof(char *));
            if (!next) return -1;
            entry->lines = next;
            entry->cap = cap;
        }
        char *copy = ncm_strdup(text);
        if (!copy) return -1;
        entry->lines[entry->count++] = copy;
        return 0;
    }
    if (tl->count == tl->cap) {
        size_t cap = tl->cap ? tl->cap * 2 : 16;
        tl_entry *next = (tl_entry *)realloc(tl->entries, cap * sizeof(tl_entry));
        if (!next) return -1;
        tl->entries = next;
        tl->cap = cap;
    }
    if (index < tl->count) {
        memmove(&tl->entries[index + 1], &tl->entries[index],
                (tl->count - index) * sizeof(tl_entry));
    }
    tl_entry *entry = &tl->entries[index];
    memset(entry, 0, sizeof(*entry));
    entry->time = time;
    entry->lines = (char **)malloc(4 * sizeof(char *));
    if (!entry->lines) return -1;
    entry->cap = 4;
    char *copy = ncm_strdup(text);
    if (!copy) {
        free(entry->lines);
        entry->lines = NULL;
        entry->cap = 0;
        return -1;
    }
    entry->lines[0] = copy;
    entry->count = 1;
    tl->count++;
    return 0;
}

/* 遍历由 \r 或 \n 切分的行（与 Rust split(['\r', '\n']) 一致：每个分隔符单独切分） */
static void add_source(const char *source, timeline *tl, str_list *untimed)
{
    if (!source || !*source) return;
    size_t len = strlen(source);
    long long offset = 0;

    size_t pos = 0;
    for (;;) {
        size_t start = pos;
        while (pos < len && source[pos] != '\r' && source[pos] != '\n') pos++;
        long long value = 0;
        if (parse_offset_line(source + start, pos - start, &value)) offset = value;
        if (pos >= len) break;
        pos++;
        if (pos == len) break;
    }

    pos = 0;
    for (;;) {
        size_t start = pos;
        while (pos < len && source[pos] != '\r' && source[pos] != '\n') pos++;
        const char *line = source + start;
        size_t line_len = pos - start;
        int last_line = (pos >= len);
        if (!blank_slice(line, line_len)) {
            long long dummy = 0;
            if (!parse_offset_line(line, line_len, &dummy)) {
                size_t ts = 0, te = 0;
                trim_range(line, 0, line_len, &ts, &te);
                if (te > ts && line[ts] == '{') {
                    long long credit_time = 0;
                    char *credit = NULL;
                    if (parse_credit(line + ts, te - ts, &credit_time, &credit) && credit &&
                        credit[0]) {
                        long long adjusted = credit_time - offset;
                        if (adjusted < 0) adjusted = 0;
                        timeline_push_unique(tl, (uint64_t)adjusted, credit);
                        free(credit);
                        goto next_line;
                    }
                    free(credit);
                }
                {
                    time_list times;
                    memset(&times, 0, sizeof(times));
                    size_t end = parse_time_tags(line, line_len, offset, &times);
                    if (times.count == 0) {
                        char *copy = slice_dup(line, line_len);
                        if (copy) {
                            str_list_push_unique(untimed, copy);
                            free(copy);
                        }
                    } else {
                        size_t text_start = end, text_end = line_len;
                        trim_range(line, text_start, text_end, &text_start, &text_end);
                        char *text = slice_dup(line + text_start, text_end - text_start);
                        if (text) {
                            for (size_t i = 0; i < times.count; ++i) {
                                timeline_push_unique(tl, times.items[i], text);
                            }
                            free(text);
                        }
                    }
                    time_list_free(&times);
                }
            }
        }
    next_line:
        if (last_line) break;
        pos++;
        if (pos == len) break;
    }
}

char *ncm_lyrics_content(const ncm_lyrics *lyrics, int translation, int romanization)
{
    if (!lyrics || lyrics->state != NCM_LYRICS_AVAILABLE) return ncm_strdup("");
    timeline tl;
    str_list untimed;
    memset(&tl, 0, sizeof(tl));
    memset(&untimed, 0, sizeof(untimed));
    add_source(lyrics->original, &tl, &untimed);
    if (translation) add_source(lyrics->translated, &tl, &untimed);
    if (romanization) add_source(lyrics->romanized, &tl, &untimed);
    ncm_buf out;
    ncm_buf_init(&out);
    for (size_t i = 0; i < untimed.count; ++i) {
        ncm_buf_append_str(&out, untimed.items[i]);
        ncm_buf_append_byte(&out, '\n');
    }
    for (size_t i = 0; i < tl.count; ++i) {
        const tl_entry *entry = &tl.entries[i];
        char stamp[64];
        snprintf(stamp, sizeof(stamp), "[%02llu:%02llu.%03llu]",
                 (unsigned long long)(entry->time / 60000),
                 (unsigned long long)((entry->time / 1000) % 60),
                 (unsigned long long)(entry->time % 1000));
        for (size_t k = 0; k < entry->count; ++k) {
            ncm_buf_append_str(&out, stamp);
            ncm_buf_append_str(&out, entry->lines[k]);
            ncm_buf_append_byte(&out, '\n');
        }
    }
    char *text = ncm_buf_cstr(&out);
    char *result = text ? ncm_strdup(text) : NULL;
    ncm_buf_free(&out);
    timeline_free(&tl);
    str_list_free(&untimed);
    return result ? result : ncm_strdup("");
}

/* ================= 本地文件解码 ================= */

static char *decode_text(const uint8_t *bytes, size_t len)
{
    if (!bytes) return ncm_strdup("");
    if (len >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        size_t units = (len - 2) / 2;
        wchar_t *wide = (wchar_t *)malloc((units + 1) * sizeof(wchar_t));
        if (!wide) return NULL;
        for (size_t i = 0; i < units; ++i) {
            wide[i] = (wchar_t)((unsigned)bytes[2 + i * 2] | ((unsigned)bytes[2 + i * 2 + 1] << 8));
        }
        wide[units] = 0;
        int need = WideCharToMultiByte(CP_UTF8, 0, wide, (int)units, NULL, 0, NULL, NULL);
        char *utf8 = (char *)malloc((size_t)(need > 0 ? need : 0) + 1);
        if (utf8) {
            if (need > 0) WideCharToMultiByte(CP_UTF8, 0, wide, (int)units, utf8, need, NULL, NULL);
            utf8[need > 0 ? need : 0] = 0;
        }
        free(wide);
        return utf8;
    }
    if (len >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) {
        size_t units = (len - 2) / 2;
        wchar_t *wide = (wchar_t *)malloc((units + 1) * sizeof(wchar_t));
        if (!wide) return NULL;
        for (size_t i = 0; i < units; ++i) {
            wide[i] = (wchar_t)(((unsigned)bytes[2 + i * 2] << 8) | (unsigned)bytes[2 + i * 2 + 1]);
        }
        wide[units] = 0;
        int need = WideCharToMultiByte(CP_UTF8, 0, wide, (int)units, NULL, 0, NULL, NULL);
        char *utf8 = (char *)malloc((size_t)(need > 0 ? need : 0) + 1);
        if (utf8) {
            if (need > 0) WideCharToMultiByte(CP_UTF8, 0, wide, (int)units, utf8, need, NULL, NULL);
            utf8[need > 0 ? need : 0] = 0;
        }
        free(wide);
        return utf8;
    }
    if (len >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        return slice_dup((const char *)bytes + 3, len - 3);
    }
    return slice_dup((const char *)bytes, len);
}

static wchar_t *local_lrc_path(const wchar_t *source)
{
    /* 与 Path::with_extension("lrc") 等价 */
    size_t len = wcslen(source);
    size_t name_start = 0;
    for (size_t i = 0; i < len; ++i) {
        if (source[i] == L'\\' || source[i] == L'/') name_start = i + 1;
    }
    size_t dot = len;
    for (size_t i = len; i > name_start; --i) {
        if (source[i - 1] == L'.') {
            dot = i - 1;
            break;
        }
    }
    if (dot == name_start) dot = len; /* 以点开头的隐藏文件名视为无扩展名 */
    wchar_t *out = (wchar_t *)malloc((len + 5) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, source, dot * sizeof(wchar_t));
    if (dot != len) {
        out[dot] = L'.';
        memcpy(out + dot + 1, L"lrc", 4 * sizeof(wchar_t));
    } else {
        out[len] = L'.';
        memcpy(out + len + 1, L"lrc", 4 * sizeof(wchar_t));
    }
    return out;
}

static int read_whole_file(const wchar_t *path, uint8_t **out_data, size_t *out_len)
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

/* ================= 在线歌词接口 ================= */

int ncm_lyrics_fetch_remote(unsigned long long song_id, ncm_lyrics *out, char *err, size_t err_cap)
{
    memset(out, 0, sizeof(*out));
    char url[256];
    snprintf(url, sizeof(url),
             "https://music.163.com/api/song/lyric?id=%llu&lv=-1&kv=-1&tv=-1&rv=-1", song_id);
    const char *names[] = {"Accept", "Referer"};
    const char *values[] = {"application/json", "https://music.163.com/"};
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    if (ncm_http_get(url, names, values, 2, &status, &body, &body_len, err, err_cap) != 0) {
        return -1;
    }
    if (status < 200 || status >= 300) {
        free(body);
        ncm_set_error(err, err_cap, "歌词接口返回状态 %d", status);
        return -1;
    }
    ncm_json *root = ncm_json_parse(body ? body : "", body_len);
    free(body);
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        ncm_set_error(err, err_cap, "歌词接口返回格式异常");
        return -1;
    }
    const ncm_json *code = ncm_json_get(root, "code");
    if (code && code->type == NCM_JSON_NUMBER) {
        long long value = (long long)code->number;
        if (value != 200) {
            ncm_json_free(root);
            ncm_set_error(err, err_cap, "歌词接口返回错误码 %lld", value);
            return -1;
        }
    }
    const char *original = "";
    const char *translated = "";
    const char *romanized = "";
    const ncm_json *lrc = ncm_json_get(root, "lrc");
    if (lrc && lrc->type == NCM_JSON_OBJECT) {
        const ncm_json *text = ncm_json_get(lrc, "lyric");
        if (text && text->type == NCM_JSON_STRING) original = text->string;
    }
    const ncm_json *tlyric = ncm_json_get(root, "tlyric");
    if (tlyric && tlyric->type == NCM_JSON_OBJECT) {
        const ncm_json *text = ncm_json_get(tlyric, "lyric");
        if (text && text->type == NCM_JSON_STRING) translated = text->string;
    }
    const ncm_json *romalrc = ncm_json_get(root, "romalrc");
    if (romalrc && romalrc->type == NCM_JSON_OBJECT) {
        const ncm_json *text = ncm_json_get(romalrc, "lyric");
        if (text && text->type == NCM_JSON_STRING) romanized = text->string;
    }
    const ncm_json *no_lyric_value = ncm_json_get(root, "nolyric");
    int no_lyric = (no_lyric_value && no_lyric_value->type == NCM_JSON_BOOL &&
                    no_lyric_value->boolean);
    out->state = no_lyric ? NCM_LYRICS_INSTRUMENTAL
                          : (blank_utf8(original) ? NCM_LYRICS_UNAVAILABLE : NCM_LYRICS_AVAILABLE);
    out->original = ncm_strdup(original);
    out->translated = ncm_strdup(translated);
    out->romanized = ncm_strdup(romanized);
    ncm_json_free(root);
    return 0;
}

/* ================= 解析入口 ================= */

char *ncm_lyrics_resolve(const wchar_t *source_ncm, unsigned long long song_id,
                         const ncm_lyrics_options *options, ncm_warnings_list *warnings)
{
    if (!options || (!options->save_lyrics && !options->embed_lyrics)) return ncm_strdup("");

    /* 1. 读取本地同名 .lrc */
    char *local_text = NULL;
    wchar_t *local_path = local_lrc_path(source_ncm);
    if (local_path) {
        DWORD attrs = GetFileAttributesW(local_path);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            uint8_t *data = NULL;
            size_t len = 0;
            if (read_whole_file(local_path, &data, &len) == 0) {
                local_text = decode_text(data, len);
                free(data);
            } else {
                ncm_warnings_push(warnings, "读取本地歌词失败");
            }
        }
        free(local_path);
    }

    ncm_lyrics song_lyrics;
    memset(&song_lyrics, 0, sizeof(song_lyrics));
    song_lyrics.state = NCM_LYRICS_UNAVAILABLE;
    int have_lyrics = 0;
    int remote_supplement_failed = 0;

    if (local_text) {
        ncm_lyrics_from_local(&song_lyrics, local_text);
        free(local_text);
        if (song_lyrics.state == NCM_LYRICS_AVAILABLE) {
            have_lyrics = 1;
            int needs_translation = options->translation && blank_utf8(song_lyrics.translated);
            int needs_romanization = options->romanization && blank_utf8(song_lyrics.romanized);
            if ((needs_translation || needs_romanization) && song_id != 0) {
                ncm_lyrics remote;
                char err[256] = {0};
                if (ncm_lyrics_fetch_remote(song_id, &remote, err, sizeof(err)) == 0) {
                    if (needs_translation && !blank_utf8(remote.translated)) {
                        free(song_lyrics.translated);
                        song_lyrics.translated = ncm_strdup(remote.translated);
                    }
                    if (needs_romanization && !blank_utf8(remote.romanized)) {
                        free(song_lyrics.romanized);
                        song_lyrics.romanized = ncm_strdup(remote.romanized);
                    }
                    ncm_lyrics_free(&remote);
                } else {
                    remote_supplement_failed = 1;
                    ncm_warnings_push(warnings, "在线补充译文/音译失败：%s", err);
                }
            }
        }
    }

    if (!have_lyrics) {
        ncm_lyrics_free(&song_lyrics);
        /* 本地缺失或为空：联网获取歌词 */
        if (song_id == 0) {
            ncm_warnings_push(warnings, "缺少歌曲 ID，无法获取歌词");
            return ncm_strdup("");
        }
        char err[256] = {0};
        if (ncm_lyrics_fetch_remote(song_id, &song_lyrics, err, sizeof(err)) != 0) {
            ncm_warnings_push(warnings, "歌词获取失败：%s", err);
            return ncm_strdup("");
        }
        if (song_lyrics.state == NCM_LYRICS_INSTRUMENTAL) {
            ncm_warnings_push(warnings, "纯音乐，无歌词");
            ncm_lyrics_free(&song_lyrics);
            return ncm_strdup("");
        }
        if (song_lyrics.state == NCM_LYRICS_UNAVAILABLE) {
            ncm_warnings_push(warnings, "此歌曲未提供歌词");
            ncm_lyrics_free(&song_lyrics);
            return ncm_strdup("");
        }
    }

    if (song_lyrics.state != NCM_LYRICS_AVAILABLE) {
        ncm_lyrics_free(&song_lyrics);
        return ncm_strdup("");
    }
    if (!remote_supplement_failed) {
        if (options->translation && blank_utf8(song_lyrics.translated)) {
            ncm_warnings_push(warnings, "此歌曲未提供译文");
        }
        if (options->romanization && blank_utf8(song_lyrics.romanized)) {
            ncm_warnings_push(warnings, "此歌曲未提供音译");
        }
    }
    char *content = ncm_lyrics_content(&song_lyrics, options->translation, options->romanization);
    ncm_lyrics_free(&song_lyrics);
    return content ? content : ncm_strdup("");
}
