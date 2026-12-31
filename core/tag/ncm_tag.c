#include "ncm_tag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* ================= 通用辅助 ================= */

static int read_whole(const wchar_t *path, ncm_buf *out)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || (uint64_t)size.QuadPart > (uint64_t)-1 - 1) {
        CloseHandle(h);
        return -1;
    }
    size_t total = (size_t)size.QuadPart;
    if (ncm_buf_reserve(out, total) != 0) {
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

static int write_whole(const wchar_t *path, const uint8_t *data, size_t len)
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

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t rd_syncsafe(const uint8_t *p)
{
    return ((uint32_t)(p[0] & 0x7F) << 21) | ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7) | (uint32_t)(p[3] & 0x7F);
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put_syncsafe(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 21) & 0x7F);
    p[1] = (uint8_t)((v >> 14) & 0x7F);
    p[2] = (uint8_t)((v >> 7) & 0x7F);
    p[3] = (uint8_t)(v & 0x7F);
}

static int is_blank(const char *text)
{
    if (!text) return 1;
    for (const char *p = text; *p; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return 0;
    }
    return 1;
}

static int append_le32(ncm_buf *b, uint32_t v)
{
    uint8_t tmp[4];
    put_le32(tmp, v);
    return ncm_buf_append(b, tmp, 4);
}

static int append_be32(ncm_buf *b, uint32_t v)
{
    uint8_t tmp[4];
    put_be32(tmp, v);
    return ncm_buf_append(b, tmp, 4);
}

/* 追加 UTF-16LE 编码的字符串；with_bom 时前置 FF FE */
static int append_utf16le(ncm_buf *b, const char *utf8, int with_bom)
{
    if (with_bom && ncm_buf_append(b, "\xFF\xFE", 2) != 0) return -1;
    if (!utf8 || !*utf8) return 0;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (wlen <= 0) return 0;
    wchar_t *wide = (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t));
    if (!wide) return -1;
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, wlen);
    for (int i = 0; i < wlen - 1; ++i) {
        uint16_t ch = (uint16_t)wide[i];
        uint8_t pair[2] = {(uint8_t)(ch & 0xFF), (uint8_t)(ch >> 8)};
        if (ncm_buf_append(b, pair, 2) != 0) {
            free(wide);
            return -1;
        }
    }
    free(wide);
    return 0;
}

/* 解析纯数字字段，返回 0 表示无效 */
static unsigned parse_positive_number(const char *text, int allow_trailing)
{
    if (!text) return 0;
    while (*text == ' ' || *text == '\t') text++;
    if (*text < '0' || *text > '9') return 0;
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (!end || end == text) return 0;
    if (!allow_trailing && *end != 0) {
        const char *p = end;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != 0) return 0;
    }
    if (value == 0 || value > 0xFFFFFFFFul) return 0;
    return (unsigned)value;
}

/* ================= FLAC ================= */

typedef struct flac_entry {
    char *key;   /* 大写 */
    char *value; /* UTF-8 */
} flac_entry;

typedef struct flac_vc {
    char *vendor;
    flac_entry *entries;
    size_t count;
    size_t cap;
} flac_vc;

static void flac_vc_free(flac_vc *vc)
{
    free(vc->vendor);
    for (size_t i = 0; i < vc->count; ++i) {
        free(vc->entries[i].key);
        free(vc->entries[i].value);
    }
    free(vc->entries);
    memset(vc, 0, sizeof(*vc));
}

static const char *flac_vc_get(const flac_vc *vc, const char *key)
{
    for (size_t i = 0; i < vc->count; ++i) {
        if (_stricmp(vc->entries[i].key, key) == 0) return vc->entries[i].value;
    }
    return NULL;
}

static int flac_vc_set(flac_vc *vc, const char *key, const char *value)
{
    /* 删除同名键（大小写不敏感） */
    size_t out = 0;
    for (size_t i = 0; i < vc->count; ++i) {
        if (_stricmp(vc->entries[i].key, key) == 0) {
            free(vc->entries[i].key);
            free(vc->entries[i].value);
        } else {
            vc->entries[out++] = vc->entries[i];
        }
    }
    vc->count = out;
    if (vc->count == vc->cap) {
        size_t cap = vc->cap ? vc->cap * 2 : 8;
        flac_entry *next = (flac_entry *)realloc(vc->entries, cap * sizeof(flac_entry));
        if (!next) return -1;
        vc->entries = next;
        vc->cap = cap;
    }
    char *key_copy = ncm_strdup(key);
    char *value_copy = ncm_strdup(value ? value : "");
    if (!key_copy || !value_copy) {
        free(key_copy);
        free(value_copy);
        return -1;
    }
    vc->entries[vc->count].key = key_copy;
    vc->entries[vc->count].value = value_copy;
    vc->count++;
    return 0;
}

static int flac_vc_parse(const uint8_t *data, size_t len, flac_vc *vc)
{
    memset(vc, 0, sizeof(*vc));
    vc->vendor = ncm_strdup("");
    if (!vc->vendor) return -1;
    size_t pos = 0;
    if (pos + 4 > len) return 0;
    uint32_t vendor_len = rd_le32(data + pos);
    pos += 4;
    if (vendor_len > len - pos) return 0;
    char *vendor = (char *)malloc(vendor_len + 1);
    if (!vendor) return -1;
    memcpy(vendor, data + pos, vendor_len);
    vendor[vendor_len] = 0;
    free(vc->vendor);
    vc->vendor = vendor;
    pos += vendor_len;
    if (pos + 4 > len) return 0;
    uint32_t count = rd_le32(data + pos);
    pos += 4;
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 4 > len) break;
        uint32_t entry_len = rd_le32(data + pos);
        pos += 4;
        if (entry_len > len - pos) break;
        const char *entry = (const char *)data + pos;
        const char *eq = (const char *)memchr(entry, '=', entry_len);
        if (eq) {
            size_t klen = (size_t)(eq - entry);
            size_t vlen = entry_len - klen - 1;
            char *key = (char *)malloc(klen + 1);
            char *value = (char *)malloc(vlen + 1);
            if (key && value) {
                memcpy(key, entry, klen);
                key[klen] = 0;
                for (size_t k = 0; k < klen; ++k) {
                    if (key[k] >= 'a' && key[k] <= 'z') key[k] = (char)(key[k] - 'a' + 'A');
                }
                memcpy(value, eq + 1, vlen);
                value[vlen] = 0;
                if (vc->count == vc->cap) {
                    size_t cap = vc->cap ? vc->cap * 2 : 8;
                    flac_entry *next = (flac_entry *)realloc(vc->entries, cap * sizeof(flac_entry));
                    if (next) {
                        vc->entries = next;
                        vc->cap = cap;
                    }
                }
                if (vc->count < vc->cap) {
                    vc->entries[vc->count].key = key;
                    vc->entries[vc->count].value = value;
                    vc->count++;
                } else {
                    free(key);
                    free(value);
                }
            } else {
                free(key);
                free(value);
            }
        }
        pos += entry_len;
    }
    return 0;
}

static int flac_vc_build(const flac_vc *vc, ncm_buf *out)
{
    ncm_buf_init(out);
    const char *vendor = vc->vendor ? vc->vendor : "";
    if (append_le32(out, (uint32_t)strlen(vendor)) != 0) return -1;
    if (ncm_buf_append_str(out, vendor) != 0) return -1;
    if (append_le32(out, (uint32_t)vc->count) != 0) return -1;
    for (size_t i = 0; i < vc->count; ++i) {
        size_t klen = strlen(vc->entries[i].key);
        size_t vlen = strlen(vc->entries[i].value);
        if (append_le32(out, (uint32_t)(klen + 1 + vlen)) != 0) return -1;
        if (ncm_buf_append(out, vc->entries[i].key, klen) != 0) return -1;
        if (ncm_buf_append_byte(out, '=') != 0) return -1;
        if (ncm_buf_append(out, vc->entries[i].value, vlen) != 0) return -1;
    }
    return 0;
}

typedef struct flac_block {
    uint8_t type;
    uint8_t *data;
    uint32_t len;
} flac_block;

static void flac_blocks_free(flac_block *blocks, size_t count)
{
    if (!blocks) return;
    for (size_t i = 0; i < count; ++i) free(blocks[i].data);
    free(blocks);
}

static int append_block(ncm_buf *out, int last, uint8_t type, const uint8_t *data, size_t len)
{
    uint8_t header[4];
    header[0] = (uint8_t)((last ? 0x80 : 0) | (type & 0x7F));
    header[1] = (uint8_t)(len >> 16);
    header[2] = (uint8_t)(len >> 8);
    header[3] = (uint8_t)len;
    if (len > 0xFFFFFF) return -1;
    if (ncm_buf_append(out, header, 4) != 0) return -1;
    return ncm_buf_append(out, data, len);
}

static int flac_write(const wchar_t *path, const ncm_tag_fields *fields,
                      const ncm_tag_options *opt, char *err, size_t err_cap)
{
    ncm_buf file;
    ncm_buf_init(&file);
    if (read_whole(path, &file) != 0) {
        ncm_set_error(err, err_cap, "无法读取文件");
        return NCM_TAG_ERROR;
    }
    if (file.len < 4 || memcmp(file.data, "fLaC", 4) != 0) {
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "不是有效的 FLAC 文件");
        return NCM_TAG_ERROR;
    }
    flac_block *blocks = NULL;
    size_t count = 0, cap = 0;
    size_t pos = 4;
    int saw_last = 0;
    while (pos + 4 <= file.len) {
        uint8_t header = file.data[pos];
        uint32_t len = ((uint32_t)file.data[pos + 1] << 16) |
                       ((uint32_t)file.data[pos + 2] << 8) | file.data[pos + 3];
        pos += 4;
        if ((size_t)len > file.len - pos) break;
        if (count == cap) {
            size_t next_cap = cap ? cap * 2 : 8;
            flac_block *next = (flac_block *)realloc(blocks, next_cap * sizeof(flac_block));
            if (!next) goto oom;
            blocks = next;
            cap = next_cap;
        }
        uint8_t *copy = (uint8_t *)malloc(len ? len : 1);
        if (!copy) goto oom;
        memcpy(copy, file.data + pos, len);
        blocks[count].type = header & 0x7F;
        blocks[count].data = copy;
        blocks[count].len = len;
        count++;
        pos += len;
        if (header & 0x80) {
            saw_last = 1;
            break;
        }
    }
    if (!saw_last || count == 0) {
        flac_blocks_free(blocks, count);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "FLAC 元数据块结构无效");
        return NCM_TAG_ERROR;
    }
    size_t audio_off = pos;

    /* 解析已有 VORBIS_COMMENT */
    flac_vc vc;
    memset(&vc, 0, sizeof(vc));
    int has_vc = 0;
    int vc_index = -1;
    for (size_t i = 0; i < count; ++i) {
        if (blocks[i].type == 4) {
            vc_index = (int)i;
            has_vc = 1;
            flac_vc_parse(blocks[i].data, blocks[i].len, &vc);
            break;
        }
    }
    if (!has_vc) {
        vc.vendor = ncm_strdup("NCM OUI");
    }

    int has_front_cover = 0;
    for (size_t i = 0; i < count; ++i) {
        if (blocks[i].type == 6 && blocks[i].len >= 4 && rd_be32(blocks[i].data) == 3) {
            has_front_cover = 1;
            break;
        }
    }

    int write_text = opt->write_text;
    int write_lyrics = opt->write_lyrics && !is_blank(fields->lyrics);
    int need_rebuild_vc = write_text || write_lyrics;
    int failed = 0;

    if (write_text) {
        const struct {
            const char *key;
            const char *value;
        } texts[] = {
            {"TITLE", fields->title},
            {"ARTIST", fields->artist},
            {"ALBUM", fields->album},
            {"ALBUMARTIST", fields->album_artist},
        };
        for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
            if (is_blank(texts[i].value)) continue;
            const char *existing = flac_vc_get(&vc, texts[i].key);
            int need = opt->replace_existing || !existing || is_blank(existing);
            if (need && flac_vc_set(&vc, texts[i].key, texts[i].value) != 0) failed = 1;
        }
        if (fields->track > 0) {
            const char *existing = flac_vc_get(&vc, "TRACKNUMBER");
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", fields->track);
                if (flac_vc_set(&vc, "TRACKNUMBER", temp) != 0) failed = 1;
            }
        }
        if (fields->disc > 0) {
            const char *existing = flac_vc_get(&vc, "DISCNUMBER");
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", fields->disc);
                if (flac_vc_set(&vc, "DISCNUMBER", temp) != 0) failed = 1;
            }
        }
        unsigned year = parse_positive_number(fields->year, 0);
        if (year > 0) {
            const char *existing = flac_vc_get(&vc, "DATE");
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", year);
                if (flac_vc_set(&vc, "DATE", temp) != 0) failed = 1;
            }
        }
    }
    if (write_lyrics) {
        const char *existing = flac_vc_get(&vc, "LYRICS");
        int need = opt->replace_existing || !existing || is_blank(existing);
        if (need && flac_vc_set(&vc, "LYRICS", fields->lyrics) != 0) failed = 1;
    }
    if (failed) {
        flac_vc_free(&vc);
        flac_blocks_free(blocks, count);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }

    int new_pic = opt->write_cover && opt->cover && opt->cover_len > 0 &&
                  (opt->replace_existing || !has_front_cover);
    ncm_buf pic;
    ncm_buf_init(&pic);
    if (new_pic) {
        const char *mime = (opt->cover_mime && *opt->cover_mime) ? opt->cover_mime : "image/png";
        if (append_be32(&pic, 3) != 0 || append_be32(&pic, (uint32_t)strlen(mime)) != 0 ||
            ncm_buf_append_str(&pic, mime) != 0 || append_be32(&pic, 0) != 0 ||
            append_be32(&pic, 0) != 0 || append_be32(&pic, 0) != 0 || append_be32(&pic, 0) != 0 ||
            append_be32(&pic, 0) != 0 || append_be32(&pic, (uint32_t)opt->cover_len) != 0 ||
            ncm_buf_append(&pic, opt->cover, opt->cover_len) != 0) {
            ncm_buf_free(&pic);
            flac_vc_free(&vc);
            flac_blocks_free(blocks, count);
            ncm_buf_free(&file);
            ncm_set_error(err, err_cap, "内存不足");
            return NCM_TAG_ERROR;
        }
    }

    /* 组装新 metadata blocks */
    typedef struct out_block {
        uint8_t type;
        const uint8_t *data;
        size_t len;
        int owned;
    } out_block;
    out_block *list = (out_block *)calloc(count + 3, sizeof(out_block));
    ncm_buf vc_built;
    ncm_buf_init(&vc_built);
    if (!list) {
        ncm_buf_free(&pic);
        flac_vc_free(&vc);
        flac_blocks_free(blocks, count);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    if (need_rebuild_vc) {
        if (flac_vc_build(&vc, &vc_built) != 0) {
            free(list);
            ncm_buf_free(&vc_built);
            ncm_buf_free(&pic);
            flac_vc_free(&vc);
            flac_blocks_free(blocks, count);
            ncm_buf_free(&file);
            ncm_set_error(err, err_cap, "内存不足");
            return NCM_TAG_ERROR;
        }
    }
    size_t out_count = 0;
    int vc_placed = 0;
    for (size_t i = 0; i < count; ++i) {
        if (blocks[i].type == 4 && need_rebuild_vc) {
            if (!vc_placed) {
                list[out_count].type = 4;
                list[out_count].data = vc_built.data;
                list[out_count].len = vc_built.len;
                out_count++;
                vc_placed = 1;
            }
            continue;
        }
        if (blocks[i].type == 6 && new_pic && blocks[i].len >= 4 &&
            rd_be32(blocks[i].data) == 3) {
            continue;
        }
        list[out_count].type = blocks[i].type;
        list[out_count].data = blocks[i].data;
        list[out_count].len = blocks[i].len;
        out_count++;
        if (i == 0 && need_rebuild_vc && !vc_placed && !has_vc) {
            /* 没有旧 VORBIS_COMMENT 时插在 STREAMINFO 之后 */
            list[out_count].type = 4;
            list[out_count].data = vc_built.data;
            list[out_count].len = vc_built.len;
            out_count++;
            vc_placed = 1;
        }
    }
    if (new_pic) {
        list[out_count].type = 6;
        list[out_count].data = pic.data;
        list[out_count].len = pic.len;
        out_count++;
    }

    ncm_buf out;
    ncm_buf_init(&out);
    ncm_buf_append(&out, "fLaC", 4);
    int write_failed = 0;
    for (size_t i = 0; i < out_count; ++i) {
        if (append_block(&out, i + 1 == out_count, list[i].type, list[i].data, list[i].len) != 0) {
            write_failed = 1;
            break;
        }
    }
    if (!write_failed && ncm_buf_append(&out, file.data + audio_off, file.len - audio_off) != 0) {
        write_failed = 1;
    }
    if (!write_failed && write_whole(path, out.data, out.len) != 0) write_failed = 1;

    free(list);
    ncm_buf_free(&vc_built);
    ncm_buf_free(&pic);
    flac_vc_free(&vc);
    flac_blocks_free(blocks, count);
    ncm_buf_free(&file);
    ncm_buf_free(&out);
    if (write_failed) {
        ncm_set_error(err, err_cap, "写入 FLAC 文件失败");
        return NCM_TAG_ERROR;
    }
    return NCM_TAG_OK;

oom:
    flac_blocks_free(blocks, count);
    ncm_buf_free(&file);
    ncm_set_error(err, err_cap, "内存不足");
    return NCM_TAG_ERROR;
}

/* ================= ID3v2 ================= */

typedef struct id3_frame {
    char id[5];
    uint8_t *data;
    size_t len;
} id3_frame;

typedef struct id3_tag {
    int present;
    int version; /* 3 或 4 */
    size_t total_size;
    id3_frame *frames;
    size_t count;
    size_t cap;
} id3_tag;

static void id3_free(id3_tag *t)
{
    for (size_t i = 0; i < t->count; ++i) free(t->frames[i].data);
    free(t->frames);
    memset(t, 0, sizeof(*t));
}

static int id3_add_frame(id3_tag *t, const char *id, const uint8_t *data, size_t len)
{
    if (t->count == t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 8;
        id3_frame *next = (id3_frame *)realloc(t->frames, cap * sizeof(id3_frame));
        if (!next) return -1;
        t->frames = next;
        t->cap = cap;
    }
    uint8_t *copy = (uint8_t *)malloc(len ? len : 1);
    if (!copy) return -1;
    memcpy(copy, data, len);
    memcpy(t->frames[t->count].id, id, 4);
    t->frames[t->count].id[4] = 0;
    t->frames[t->count].data = copy;
    t->frames[t->count].len = len;
    t->count++;
    return 0;
}

static int valid_frame_id(const uint8_t *p)
{
    for (int i = 0; i < 4; ++i) {
        uint8_t c = p[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }
    return 1;
}

static const char *map_v22_frame(const uint8_t *id)
{
    struct pair {
        const char *old;
        const char *neu;
    };
    static const struct pair table[] = {
        {"TT2", "TIT2"}, {"TP1", "TPE1"}, {"TAL", "TALB"}, {"TP2", "TPE2"},
        {"TRK", "TRCK"}, {"TPA", "TPOS"}, {"TYE", "TYER"}, {"TCO", "TCON"},
        {"TXX", "TXXX"}, {"COM", "COMM"}, {"ULT", "USLT"},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (memcmp(id, table[i].old, 3) == 0) return table[i].neu;
    }
    return NULL;
}

static int id3_parse(const uint8_t *data, size_t len, id3_tag *t)
{
    memset(t, 0, sizeof(*t));
    if (len < 10 || memcmp(data, "ID3", 3) != 0) return 0;
    int ver = data[3];
    if (ver < 2 || ver > 4) return 0;
    uint8_t flags = data[5];
    uint32_t size = rd_syncsafe(data + 6);
    if ((size_t)size + 10 > len) return 0;
    const uint8_t *body = data + 10;
    size_t blen = size;
    uint8_t *deunsync = NULL;
    if (flags & 0x80) {
        deunsync = (uint8_t *)malloc(blen ? blen : 1);
        if (!deunsync) return -1;
        size_t out = 0;
        for (size_t i = 0; i < blen; ++i) {
            deunsync[out++] = body[i];
            if (body[i] == 0xFF && i + 1 < blen && body[i + 1] == 0x00) i++;
        }
        body = deunsync;
        blen = out;
    }
    t->present = 1;
    t->version = (ver == 2) ? 3 : ver;
    t->total_size = 10 + (size_t)size;

    size_t pos = 0;
    if (ver == 2) {
        while (pos + 6 <= blen) {
            if (body[pos] == 0) break;
            const uint8_t *idp = body + pos;
            uint32_t fsize = ((uint32_t)body[pos + 3] << 16) | ((uint32_t)body[pos + 4] << 8) |
                             body[pos + 5];
            pos += 6;
            if (pos + fsize > blen) break;
            const char *mapped = map_v22_frame(idp);
            if (mapped) {
                if (id3_add_frame(t, mapped, body + pos, fsize) != 0) goto oom;
            }
            pos += fsize;
        }
    } else {
        while (pos + 10 <= blen) {
            if (body[pos] == 0) break;
            if (!valid_frame_id(body + pos)) break;
            uint32_t fsize = (ver == 4) ? rd_syncsafe(body + pos + 4) : rd_be32(body + pos + 4);
            pos += 10;
            if (fsize == 0 || pos + fsize > blen) break;
            if (id3_add_frame(t, (const char *)(body + pos - 10), body + pos, fsize) != 0) goto oom;
            pos += fsize;
        }
    }
    free(deunsync);
    return 0;
oom:
    free(deunsync);
    id3_free(t);
    return -1;
}

static int append_cp_utf8(ncm_buf *out, unsigned cp)
{
    uint8_t bytes[4];
    size_t n = 0;
    if (cp < 0x80) {
        bytes[0] = (uint8_t)cp;
        n = 1;
    } else if (cp < 0x800) {
        bytes[0] = (uint8_t)(0xC0 | (cp >> 6));
        bytes[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        bytes[0] = (uint8_t)(0xE0 | (cp >> 12));
        bytes[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        bytes[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        bytes[0] = (uint8_t)(0xF0 | (cp >> 18));
        bytes[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
        bytes[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        bytes[3] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return ncm_buf_append(out, bytes, n);
}

/* 将 ID3v2 文本编码内容（不含 encoding 字节）解码为 UTF-8（遇到终止符停止） */
static char *decode_id3_string(const uint8_t *payload, size_t len, int enc)
{
    ncm_buf out;
    ncm_buf_init(&out);
    if (enc == 0) {
        for (size_t i = 0; i < len && payload[i] != 0; ++i) {
            if (append_cp_utf8(&out, payload[i]) != 0) goto fail;
        }
    } else if (enc == 3) {
        for (size_t i = 0; i < len && payload[i] != 0; ++i) {
            if (ncm_buf_append_byte(&out, payload[i]) != 0) goto fail;
        }
    } else if (enc == 1 || enc == 2) {
        size_t i = 0;
        int big_endian = (enc == 2);
        if (enc == 1 && len >= 2) {
            if (payload[0] == 0xFF && payload[1] == 0xFE) {
                i = 2;
            } else if (payload[0] == 0xFE && payload[1] == 0xFF) {
                big_endian = 1;
                i = 2;
            }
        }
        while (i + 1 < len) {
            unsigned cp = big_endian ? (((unsigned)payload[i] << 8) | payload[i + 1])
                                     : (((unsigned)payload[i + 1] << 8) | payload[i]);
            i += 2;
            if (cp == 0) break;
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < len) {
                unsigned low = big_endian ? (((unsigned)payload[i] << 8) | payload[i + 1])
                                          : (((unsigned)payload[i + 1] << 8) | payload[i]);
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 2;
                }
            }
            if (append_cp_utf8(&out, cp) != 0) goto fail;
        }
    }
    {
        char *text = ncm_buf_cstr(&out);
        if (!text) goto fail;
        char *copy = ncm_strdup(text);
        ncm_buf_free(&out);
        return copy;
    }
fail:
    ncm_buf_free(&out);
    return NULL;
}

static char *id3_get_text(const id3_tag *t, const char *id)
{
    for (size_t i = 0; i < t->count; ++i) {
        if (strcmp(t->frames[i].id, id) == 0) {
            const id3_frame *f = &t->frames[i];
            if (f->len < 1) return ncm_strdup("");
            return decode_id3_string(f->data + 1, f->len - 1, f->data[0]);
        }
    }
    return NULL;
}

static char *id3_get_lyrics(const id3_tag *t)
{
    for (size_t i = 0; i < t->count; ++i) {
        if (strcmp(t->frames[i].id, "USLT") != 0) continue;
        const id3_frame *f = &t->frames[i];
        if (f->len < 4) continue;
        int enc = f->data[0];
        const uint8_t *p = f->data + 4;
        size_t rem = f->len - 4;
        size_t desc_end = 0;
        int found = 0;
        if (enc == 1 || enc == 2) {
            for (size_t k = 0; k + 1 < rem; k += 2) {
                if (p[k] == 0 && p[k + 1] == 0) {
                    desc_end = k + 2;
                    found = 1;
                    break;
                }
            }
        } else {
            for (size_t k = 0; k < rem; ++k) {
                if (p[k] == 0) {
                    desc_end = k + 1;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) desc_end = rem;
        return decode_id3_string(p + desc_end, rem - desc_end, enc);
    }
    return NULL;
}

static int id3_frame_picture(const id3_frame *f)
{
    /* APIC: encoding(1) + mime(latin1,0) + picture type(1) + desc + data */
    if (f->len < 4) return -1;
    size_t pos = 1;
    while (pos < f->len && f->data[pos] != 0) pos++;
    if (pos + 1 >= f->len) return -1;
    return f->data[pos + 1];
}

static int id3_has_picture(const id3_tag *t)
{
    for (size_t i = 0; i < t->count; ++i) {
        if (strcmp(t->frames[i].id, "APIC") == 0) return 1;
    }
    return 0;
}

static void id3_remove_frames(id3_tag *t, const char *id, int only_front_cover)
{
    size_t out = 0;
    for (size_t i = 0; i < t->count; ++i) {
        int match = strcmp(t->frames[i].id, id) == 0;
        if (match && only_front_cover) {
            match = id3_frame_picture(&t->frames[i]) == 3;
        }
        if (match) {
            free(t->frames[i].data);
        } else {
            if (out != i) t->frames[out] = t->frames[i];
            out++;
        }
    }
    t->count = out;
}

static int id3_add_text_frame(id3_tag *t, const char *id, const char *text)
{
    ncm_buf content;
    ncm_buf_init(&content);
    int ok;
    if (t->version >= 4) {
        ok = ncm_buf_append_byte(&content, 3) == 0 && ncm_buf_append_str(&content, text) == 0;
    } else {
        ok = ncm_buf_append_byte(&content, 1) == 0 && append_utf16le(&content, text, 1) == 0;
    }
    if (!ok) {
        ncm_buf_free(&content);
        return -1;
    }
    int rc = id3_add_frame(t, id, content.data, content.len);
    ncm_buf_free(&content);
    return rc;
}

static int id3_add_uslt(id3_tag *t, const char *lyrics)
{
    ncm_buf content;
    ncm_buf_init(&content);
    int ok;
    if (t->version >= 4) {
        ok = ncm_buf_append_byte(&content, 3) == 0 && ncm_buf_append(&content, "eng", 3) == 0 &&
             ncm_buf_append_byte(&content, 0) == 0 && ncm_buf_append_str(&content, lyrics) == 0;
    } else {
        ok = ncm_buf_append_byte(&content, 1) == 0 && ncm_buf_append(&content, "eng", 3) == 0 &&
             ncm_buf_append(&content, "\x00\x00", 2) == 0 &&
             append_utf16le(&content, lyrics, 1) == 0;
    }
    if (!ok) {
        ncm_buf_free(&content);
        return -1;
    }
    int rc = id3_add_frame(t, "USLT", content.data, content.len);
    ncm_buf_free(&content);
    return rc;
}

static int id3_add_apic(id3_tag *t, const char *mime, const uint8_t *cover, size_t cover_len)
{
    ncm_buf content;
    ncm_buf_init(&content);
    int ok = ncm_buf_append_byte(&content, 0) == 0 && ncm_buf_append_str(&content, mime) == 0 &&
             ncm_buf_append_byte(&content, 0) == 0 && ncm_buf_append_byte(&content, 3) == 0 &&
             ncm_buf_append_byte(&content, 0) == 0 && ncm_buf_append(&content, cover, cover_len) == 0;
    if (!ok) {
        ncm_buf_free(&content);
        return -1;
    }
    int rc = id3_add_frame(t, "APIC", content.data, content.len);
    ncm_buf_free(&content);
    return rc;
}

static int id3_apply_fields(id3_tag *t, const ncm_tag_fields *fields, const ncm_tag_options *opt)
{
    int write_lyrics = opt->write_lyrics && !is_blank(fields->lyrics);
    if (opt->write_text) {
        const struct {
            const char *id;
            const char *value;
        } texts[] = {
            {"TIT2", fields->title},
            {"TPE1", fields->artist},
            {"TALB", fields->album},
            {"TPE2", fields->album_artist},
        };
        for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
            if (is_blank(texts[i].value)) continue;
            char *existing = id3_get_text(t, texts[i].id);
            int need = opt->replace_existing || !existing || is_blank(existing);
            free(existing);
            if (need) {
                id3_remove_frames(t, texts[i].id, 0);
                if (id3_add_text_frame(t, texts[i].id, texts[i].value) != 0) return -1;
            }
        }
        if (fields->track > 0) {
            char *existing = id3_get_text(t, "TRCK");
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            free(existing);
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", fields->track);
                id3_remove_frames(t, "TRCK", 0);
                if (id3_add_text_frame(t, "TRCK", temp) != 0) return -1;
            }
        }
        if (fields->disc > 0) {
            char *existing = id3_get_text(t, "TPOS");
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            free(existing);
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", fields->disc);
                id3_remove_frames(t, "TPOS", 0);
                if (id3_add_text_frame(t, "TPOS", temp) != 0) return -1;
            }
        }
        unsigned year = parse_positive_number(fields->year, 0);
        if (year > 0) {
            const char *year_id = (t->version >= 4) ? "TDRC" : "TYER";
            char *existing = id3_get_text(t, year_id);
            int need = opt->replace_existing || !existing || parse_positive_number(existing, 1) == 0;
            free(existing);
            if (need) {
                char temp[16];
                snprintf(temp, sizeof(temp), "%u", year);
                id3_remove_frames(t, year_id, 0);
                if (id3_add_text_frame(t, year_id, temp) != 0) return -1;
            }
        }
    }
    if (write_lyrics) {
        char *existing = id3_get_lyrics(t);
        int need = opt->replace_existing || !existing || is_blank(existing);
        free(existing);
        if (need) {
            id3_remove_frames(t, "USLT", 0);
            if (id3_add_uslt(t, fields->lyrics) != 0) return -1;
        }
    }
    if (opt->write_cover && opt->cover && opt->cover_len > 0) {
        if (opt->replace_existing || !id3_has_picture(t)) {
            const char *mime = (opt->cover_mime && *opt->cover_mime) ? opt->cover_mime : "image/png";
            id3_remove_frames(t, "APIC", 1);
            if (id3_add_apic(t, mime, opt->cover, opt->cover_len) != 0) return -1;
        }
    }
    return 0;
}

static int id3_serialize(const id3_tag *t, ncm_buf *out)
{
    ncm_buf_init(out);
    ncm_buf frames;
    ncm_buf_init(&frames);
    for (size_t i = 0; i < t->count; ++i) {
        const id3_frame *f = &t->frames[i];
        uint8_t header[10];
        memcpy(header, f->id, 4);
        if (t->version >= 4) {
            put_syncsafe(header + 4, (uint32_t)f->len);
        } else {
            put_be32(header + 4, (uint32_t)f->len);
        }
        header[8] = 0;
        header[9] = 0;
        if (ncm_buf_append(&frames, header, 10) != 0 ||
            ncm_buf_append(&frames, f->data, f->len) != 0) {
            ncm_buf_free(&frames);
            return -1;
        }
    }
    const size_t padding = 1024;
    uint32_t total = (uint32_t)(frames.len + padding);
    uint8_t header[10];
    header[0] = 'I';
    header[1] = 'D';
    header[2] = '3';
    header[3] = (uint8_t)(t->version >= 4 ? 4 : 3);
    header[4] = 0;
    header[5] = 0;
    put_syncsafe(header + 6, total);
    int ok = ncm_buf_append(out, header, 10) == 0 &&
             ncm_buf_append(out, frames.data, frames.len) == 0 &&
             ncm_buf_reserve(out, padding) == 0;
    if (ok) {
        memset(out->data + out->len, 0, padding);
        out->len += padding;
    }
    ncm_buf_free(&frames);
    return ok ? 0 : -1;
}

static int mp3_write(const wchar_t *path, const ncm_tag_fields *fields,
                     const ncm_tag_options *opt, char *err, size_t err_cap)
{
    ncm_buf file;
    ncm_buf_init(&file);
    if (read_whole(path, &file) != 0) {
        ncm_set_error(err, err_cap, "无法读取文件");
        return NCM_TAG_ERROR;
    }
    id3_tag tag;
    if (id3_parse(file.data, file.len, &tag) != 0) {
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    size_t audio_off = 0;
    if (tag.present) {
        audio_off = tag.total_size;
    } else {
        memset(&tag, 0, sizeof(tag));
        tag.present = 1;
        tag.version = 4;
    }
    if (id3_apply_fields(&tag, fields, opt) != 0) {
        id3_free(&tag);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    ncm_buf new_tag;
    if (id3_serialize(&tag, &new_tag) != 0) {
        id3_free(&tag);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    id3_free(&tag);
    ncm_buf out;
    ncm_buf_init(&out);
    int ok = ncm_buf_append(&out, new_tag.data, new_tag.len) == 0 &&
             ncm_buf_append(&out, file.data + audio_off, file.len - audio_off) == 0;
    ncm_buf_free(&new_tag);
    ncm_buf_free(&file);
    if (!ok || write_whole(path, out.data, out.len) != 0) {
        ncm_buf_free(&out);
        ncm_set_error(err, err_cap, "写入 MP3 文件失败");
        return NCM_TAG_ERROR;
    }
    ncm_buf_free(&out);
    return NCM_TAG_OK;
}

/* ================= WAV ================= */

static int wav_write(const wchar_t *path, const ncm_tag_fields *fields, const ncm_tag_options *opt,
                     char *err, size_t err_cap)
{
    ncm_buf file;
    ncm_buf_init(&file);
    if (read_whole(path, &file) != 0) {
        ncm_set_error(err, err_cap, "无法读取文件");
        return NCM_TAG_ERROR;
    }
    if (file.len < 12 || memcmp(file.data, "RIFF", 4) != 0 ||
        memcmp(file.data + 8, "WAVE", 4) != 0) {
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "不是有效的 WAV 文件");
        return NCM_TAG_ERROR;
    }
    ncm_buf kept;
    ncm_buf_init(&kept);
    id3_tag tag;
    memset(&tag, 0, sizeof(tag));
    int tag_parsed = 0;
    size_t pos = 12;
    while (pos + 8 <= file.len) {
        const uint8_t *id = file.data + pos;
        uint32_t csize = rd_le32(file.data + pos + 4);
        size_t payload = pos + 8;
        if ((size_t)csize > file.len - payload) break;
        size_t total = 8 + (size_t)csize + (csize & 1 ? 1 : 0);
        if (total > file.len - pos) total = file.len - pos;
        if (memcmp(id, "ID3 ", 4) == 0) {
            if (!tag_parsed) {
                id3_parse(file.data + payload, csize, &tag);
                tag_parsed = 1;
            }
        } else {
            ncm_buf_append(&kept, file.data + pos, total);
        }
        pos += total;
    }
    if (!tag_parsed || !tag.present) {
        id3_free(&tag);
        memset(&tag, 0, sizeof(tag));
        tag.present = 1;
        tag.version = 4;
    }
    if (id3_apply_fields(&tag, fields, opt) != 0) {
        id3_free(&tag);
        ncm_buf_free(&kept);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    ncm_buf new_tag;
    if (id3_serialize(&tag, &new_tag) != 0) {
        id3_free(&tag);
        ncm_buf_free(&kept);
        ncm_buf_free(&file);
        ncm_set_error(err, err_cap, "内存不足");
        return NCM_TAG_ERROR;
    }
    id3_free(&tag);
    ncm_buf out;
    ncm_buf_init(&out);
    ncm_buf_append(&out, "RIFF", 4);
    ncm_buf_append_byte(&out, 0);
    ncm_buf_append_byte(&out, 0);
    ncm_buf_append_byte(&out, 0);
    ncm_buf_append_byte(&out, 0);
    ncm_buf_append(&out, "WAVE", 4);
    ncm_buf_append(&out, kept.data, kept.len);
    ncm_buf_append(&out, "ID3 ", 4);
    append_le32(&out, (uint32_t)new_tag.len);
    ncm_buf_append(&out, new_tag.data, new_tag.len);
    if (new_tag.len % 2) ncm_buf_append_byte(&out, 0);
    put_le32(out.data + 4, (uint32_t)(out.len - 8));
    ncm_buf_free(&new_tag);
    ncm_buf_free(&kept);
    ncm_buf_free(&file);
    if (write_whole(path, out.data, out.len) != 0) {
        ncm_buf_free(&out);
        ncm_set_error(err, err_cap, "写入 WAV 文件失败");
        return NCM_TAG_ERROR;
    }
    ncm_buf_free(&out);
    return NCM_TAG_OK;
}

/* ================= 对外入口 ================= */

int ncm_tag_write(const wchar_t *path, const char *audio_format, const ncm_tag_fields *fields,
                  const ncm_tag_options *options, char *err, size_t err_cap)
{
    if (!path || !audio_format || !fields || !options) {
        ncm_set_error(err, err_cap, "标签写入参数无效");
        return NCM_TAG_ERROR;
    }
    int has_cover = options->write_cover && options->cover && options->cover_len > 0;
    int has_lyrics = options->write_lyrics && !is_blank(fields->lyrics);
    if (!options->write_text && !has_cover && !has_lyrics) return NCM_TAG_OK;

    if (strcmp(audio_format, "flac") == 0) return flac_write(path, fields, options, err, err_cap);
    if (strcmp(audio_format, "mp3") == 0) return mp3_write(path, fields, options, err, err_cap);
    if (strcmp(audio_format, "wav") == 0) return wav_write(path, fields, options, err, err_cap);
    return NCM_TAG_UNSUPPORTED_FORMAT;
}
