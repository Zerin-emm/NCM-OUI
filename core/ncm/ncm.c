#include "ncm.h"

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

#include "../crypto/ncm_crypto.h"
#include "../json/ncm_json.h"

static const uint8_t CORE_KEY[16] = {'h', 'z', 'H', 'R', 'A', 'm', 's', 'o',
                                     '5', 'k', 'I', 'n', 'b', 'a', 'x', 'W'};
static const uint8_t METADATA_KEY[16] = {'#', '1', '4', 'l', 'j', 'k', '_', '!',
                                         '\\', ']', '&', '0', 'U', '<', '\'', '('};
static const char KEY_PREFIX[] = "neteasecloudmusic";
static const char METADATA_PREFIX[] = "163 key(Don't modify):";
static const char JSON_PREFIX[] = "music:";
static const uint8_t MAGIC[8] = {'C', 'T', 'E', 'N', 'F', 'D', 'A', 'M'};
static const size_t BUFFER_SIZE = 64 * 1024;
static const uint64_t MAX_COVER_BYTES = 32ull * 1024 * 1024;
static const uint64_t MAX_BLOCK_BYTES = 16ull * 1024 * 1024;

const char *ncm_detect_audio_format(const uint8_t *header, size_t len)
{
    if (len >= 3 && memcmp(header, "ID3", 3) == 0) return "mp3";
    if (len >= 4 && memcmp(header, "fLaC", 4) == 0) return "flac";
    if (len >= 8 && memcmp(header + 4, "ftyp", 4) == 0) return "m4a";
    if (len >= 4 && memcmp(header, "OggS", 4) == 0) return "ogg";
    if (len >= 12 && memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WAVE", 4) == 0) {
        return "wav";
    }
    if (len >= 2 && header[0] == 0xFF && (header[1] & 0xE0) == 0xE0) return "mp3";
    return "unknown";
}

const char *ncm_detect_cover_format(const uint8_t *header, size_t len)
{
    if (len == 0) return "none";
    if (len >= 8 && header[0] == 0x89 && memcmp(header + 1, "PNG", 3) == 0) return "png";
    if (len >= 3 && header[0] == 0xFF && header[1] == 0xD8 && header[2] == 0xFF) return "jpeg";
    if (len >= 6 && memcmp(header, "GIF", 3) == 0) return "gif";
    if (len >= 2 && header[0] == 'B' && header[1] == 'M') return "bmp";
    if (len >= 12 && memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WEBP", 4) == 0) {
        return "webp";
    }
    return "unknown";
}

void ncm_metadata_free(ncm_metadata *metadata)
{
    if (!metadata) return;
    free(metadata->title);
    free(metadata->artists);
    free(metadata->album);
    free(metadata->declared_format);
    free(metadata->raw_json);
    memset(metadata, 0, sizeof(*metadata));
}

void ncm_parsed_free(ncm_parsed *parsed)
{
    if (!parsed) return;
    free(parsed->stream_key);
    ncm_metadata_free(&parsed->metadata);
    memset(parsed, 0, sizeof(*parsed));
}

void ncm_inspection_free(ncm_inspection *inspection)
{
    if (!inspection) return;
    ncm_metadata_free(&inspection->metadata);
    inspection->has_metadata = 0;
}

void ncm_decoded_free(ncm_decoded *decoded)
{
    if (!decoded) return;
    free(decoded->cover);
    decoded->cover = NULL;
    decoded->cover_len = 0;
}

/* ---------------- 文件读取辅助 ---------------- */

static HANDLE open_read(const wchar_t *path)
{
    return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static int read_at(HANDLE file, uint64_t offset, void *buffer, size_t len)
{
    LARGE_INTEGER pos;
    pos.QuadPart = (LONGLONG)offset;
    if (!SetFilePointerEx(file, pos, NULL, FILE_BEGIN)) return -1;
    uint8_t *out = (uint8_t *)buffer;
    size_t done = 0;
    while (done < len) {
        DWORD chunk = (DWORD)((len - done) > 0x40000000u ? 0x40000000u : (len - done));
        DWORD read = 0;
        if (!ReadFile(file, out + done, chunk, &read, NULL) || read == 0) return -1;
        done += read;
    }
    return 0;
}

/* ---------------- 解析 ---------------- */

static void xor_bytes(uint8_t *data, size_t len, uint8_t value)
{
    for (size_t i = 0; i < len; ++i) data[i] ^= value;
}

static int decode_stream_key(const uint8_t *encrypted, size_t len, uint8_t **out_key,
                             size_t *out_len, char *err, size_t err_cap)
{
    uint8_t *cipher = (uint8_t *)malloc(len + 1);
    if (!cipher) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    memcpy(cipher, encrypted, len);
    xor_bytes(cipher, len, 0x64);
    ncm_buf plain;
    ncm_buf_init(&plain);
    int rc = ncm_aes128_ecb_decrypt(cipher, len, CORE_KEY, &plain);
    free(cipher);
    if (rc != 0) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "密钥区无法使用经典 AES 密钥解开");
        return -1;
    }
    size_t prefix = strlen(KEY_PREFIX);
    if (plain.len <= prefix || memcmp(plain.data, KEY_PREFIX, prefix) != 0) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "密钥区明文前缀不匹配");
        return -1;
    }
    size_t key_len = plain.len - prefix;
    uint8_t *key = (uint8_t *)malloc(key_len);
    if (!key) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    memcpy(key, plain.data + prefix, key_len);
    ncm_buf_free(&plain);
    *out_key = key;
    *out_len = key_len;
    return 0;
}

static char *join_artists(const ncm_json *value)
{
    ncm_buf joined;
    ncm_buf_init(&joined);
    if (value && value->type == NCM_JSON_ARRAY) {
        int first = 1;
        for (size_t i = 0; i < value->count; ++i) {
            const ncm_json *item = value->items[i];
            const char *name = NULL;
            if (item->type == NCM_JSON_ARRAY && item->count > 0 &&
                item->items[0]->type == NCM_JSON_STRING) {
                name = item->items[0]->string;
            } else if (item->type == NCM_JSON_STRING) {
                name = item->string;
            }
            if (!name || !*name) continue;
            int blank = 1;
            for (const char *p = name; *p; ++p) {
                if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
                    blank = 0;
                    break;
                }
            }
            if (blank) continue;
            if (!first) ncm_buf_append_str(&joined, ", ");
            ncm_buf_append_str(&joined, name);
            first = 0;
        }
    }
    char *text = ncm_buf_cstr(&joined);
    if (!text) {
        ncm_buf_free(&joined);
        return ncm_strdup("");
    }
    /* 返回 malloc 的拷贝，避免调用方释放问题 */
    char *copy = ncm_strdup(text);
    ncm_buf_free(&joined);
    return copy ? copy : ncm_strdup("");
}

static int decode_metadata(const uint8_t *encrypted, size_t len, ncm_metadata *out, char *err,
                           size_t err_cap)
{
    memset(out, 0, sizeof(*out));
    uint8_t *encoded = (uint8_t *)malloc(len + 1);
    if (!encoded) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    memcpy(encoded, encrypted, len);
    xor_bytes(encoded, len, 0x63);

    size_t prefix = strlen(METADATA_PREFIX);
    if (len <= prefix || memcmp(encoded, METADATA_PREFIX, prefix) != 0) {
        free(encoded);
        ncm_set_error(err, err_cap, "元数据区前缀不匹配");
        return -1;
    }
    ncm_buf cipher;
    ncm_buf_init(&cipher);
    if (ncm_base64_decode((const char *)encoded + prefix, len - prefix, &cipher) != 0) {
        free(encoded);
        ncm_buf_free(&cipher);
        ncm_set_error(err, err_cap, "元数据区不是有效的 Base64");
        return -1;
    }
    free(encoded);
    ncm_buf plain;
    ncm_buf_init(&plain);
    int rc = ncm_aes128_ecb_decrypt(cipher.data, cipher.len, METADATA_KEY, &plain);
    ncm_buf_free(&cipher);
    if (rc != 0) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "元数据区无法使用经典 AES 密钥解开");
        return -1;
    }
    size_t json_prefix = strlen(JSON_PREFIX);
    if (plain.len < json_prefix || memcmp(plain.data, JSON_PREFIX, json_prefix) != 0) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "元数据明文前缀不匹配");
        return -1;
    }
    const char *json_text = (const char *)plain.data + json_prefix;
    size_t json_len = plain.len - json_prefix;
    char *raw = (char *)malloc(json_len + 1);
    if (!raw) {
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    memcpy(raw, json_text, json_len);
    raw[json_len] = 0;

    ncm_json *root = ncm_json_parse(raw, json_len);
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        free(raw);
        ncm_buf_free(&plain);
        ncm_set_error(err, err_cap, "元数据 JSON 结构无法识别");
        return -1;
    }
    char *title = ncm_json_text(ncm_json_get(root, "musicName"));
    char *artists = join_artists(ncm_json_get(root, "artist"));
    char *album = ncm_json_text(ncm_json_get(root, "album"));
    char *format = ncm_json_text(ncm_json_get(root, "format"));
    if (format) {
        for (char *p = format; *p; ++p) {
            if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
        }
    }
    ncm_json_free(root);
    ncm_buf_free(&plain);

    out->title = title ? title : ncm_strdup("");
    out->artists = artists ? artists : ncm_strdup("");
    out->album = album ? album : ncm_strdup("");
    out->declared_format = format ? format : ncm_strdup("");
    out->raw_json = raw;
    return 0;
}

int ncm_parse(const wchar_t *path, ncm_parsed *out, ncm_profile *profile, char *err, size_t err_cap)
{
    memset(out, 0, sizeof(*out));
    if (profile) *profile = NCM_PROFILE_DAMAGED;
    HANDLE file = open_read(path);
    if (file == INVALID_HANDLE_VALUE) {
        ncm_set_error(err, err_cap, "无法读取文件");
        return -1;
    }
    LARGE_INTEGER size_li;
    if (!GetFileSizeEx(file, &size_li)) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "无法读取文件信息");
        return -1;
    }
    uint64_t length = (uint64_t)size_li.QuadPart;
    if (length < 10) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "文件短于 NCM 头部");
        return -1;
    }
    uint8_t header[10];
    if (read_at(file, 0, header, 10) != 0) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "无法读取头部");
        return -1;
    }
    if (memcmp(header, MAGIC, 8) != 0) {
        CloseHandle(file);
        if (profile) *profile = NCM_PROFILE_NOT_NCM;
        ncm_set_error(err, err_cap, "固定标识不是 CTENFDAM");
        return -1;
    }
    out->marker[0] = header[8];
    out->marker[1] = header[9];
    uint64_t pos = 10;

    /* 密钥区 */
    if (pos + 4 > length) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "密钥区长度超出文件范围");
        return -1;
    }
    uint8_t size_bytes[4];
    if (read_at(file, pos, size_bytes, 4) != 0) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "无法读取密钥区长度");
        return -1;
    }
    pos += 4;
    uint64_t key_size = (uint64_t)size_bytes[0] | ((uint64_t)size_bytes[1] << 8) |
                        ((uint64_t)size_bytes[2] << 16) | ((uint64_t)size_bytes[3] << 24);
    if (key_size > MAX_BLOCK_BYTES || pos + key_size > length) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "密钥区超出文件范围");
        return -1;
    }
    uint8_t *key_block = (uint8_t *)malloc((size_t)key_size + 1);
    if (!key_block) {
        CloseHandle(file);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (read_at(file, pos, key_block, (size_t)key_size) != 0) {
        free(key_block);
        CloseHandle(file);
        ncm_set_error(err, err_cap, "无法读取密钥区");
        return -1;
    }
    pos += key_size;
    if (decode_stream_key(key_block, (size_t)key_size, &out->stream_key, &out->stream_key_len, err,
                          err_cap) != 0) {
        free(key_block);
        CloseHandle(file);
        if (profile) *profile = NCM_PROFILE_UNSUPPORTED_VARIANT;
        return -1;
    }
    free(key_block);

    /* 元数据区 */
    if (pos + 4 > length) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "元数据区长度超出文件范围");
        return -1;
    }
    if (read_at(file, pos, size_bytes, 4) != 0) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "无法读取元数据区长度");
        return -1;
    }
    pos += 4;
    uint64_t meta_size = (uint64_t)size_bytes[0] | ((uint64_t)size_bytes[1] << 8) |
                         ((uint64_t)size_bytes[2] << 16) | ((uint64_t)size_bytes[3] << 24);
    if (meta_size > MAX_BLOCK_BYTES || pos + meta_size > length) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "元数据区超出文件范围");
        return -1;
    }
    uint8_t *meta_block = (uint8_t *)malloc((size_t)meta_size + 1);
    if (!meta_block) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (read_at(file, pos, meta_block, (size_t)meta_size) != 0) {
        free(meta_block);
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "无法读取元数据区");
        return -1;
    }
    pos += meta_size;
    if (decode_metadata(meta_block, (size_t)meta_size, &out->metadata, err, err_cap) != 0) {
        free(meta_block);
        CloseHandle(file);
        ncm_parsed_free(out);
        if (profile) *profile = NCM_PROFILE_UNSUPPORTED_VARIANT;
        return -1;
    }
    free(meta_block);

    /* CRC(4) + 封面版本(1) + 封面帧长度(4) + 封面长度(4) */
    if (pos + 13 > length) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "CRC、图片版本和封面长度字段超出文件范围");
        return -1;
    }
    uint8_t cover_sizes[8];
    if (read_at(file, pos + 5, cover_sizes, 8) != 0) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "无法读取封面长度");
        return -1;
    }
    pos += 13;
    uint64_t frame_size = (uint64_t)cover_sizes[0] | ((uint64_t)cover_sizes[1] << 8) |
                          ((uint64_t)cover_sizes[2] << 16) | ((uint64_t)cover_sizes[3] << 24);
    uint64_t cover_size = (uint64_t)cover_sizes[4] | ((uint64_t)cover_sizes[5] << 8) |
                          ((uint64_t)cover_sizes[6] << 16) | ((uint64_t)cover_sizes[7] << 24);
    if (frame_size < cover_size) frame_size = cover_size;
    if (pos + frame_size > length) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "封面帧超出文件范围");
        return -1;
    }
    out->cover_offset = pos;
    out->cover_size = cover_size;
    out->cover_frame_size = frame_size;
    if (cover_size == 0) {
        strcpy(out->cover_format, "none");
    } else {
        uint8_t cover_header[12];
        size_t want = cover_size < 12 ? (size_t)cover_size : 12;
        if (read_at(file, pos, cover_header, want) != 0) {
            CloseHandle(file);
            ncm_parsed_free(out);
            ncm_set_error(err, err_cap, "无法读取封面");
            return -1;
        }
        strncpy(out->cover_format, ncm_detect_cover_format(cover_header, want),
                sizeof(out->cover_format) - 1);
    }
    out->audio_offset = pos + frame_size;
    out->audio_size = out->audio_offset <= length ? length - out->audio_offset : 0;
    if (out->audio_size == 0) {
        CloseHandle(file);
        ncm_parsed_free(out);
        ncm_set_error(err, err_cap, "容器中没有音频数据");
        return -1;
    }
    CloseHandle(file);
    if (profile) *profile = NCM_PROFILE_CLASSIC;
    return 0;
}

static int read_decrypted_header(HANDLE file, const ncm_parsed *parsed, uint8_t header[16],
                                 size_t *header_len)
{
    size_t want = parsed->audio_size < 16 ? (size_t)parsed->audio_size : 16;
    if (read_at(file, parsed->audio_offset, header, want) != 0) return -1;
    uint8_t keystream[256];
    ncm_keystream(parsed->stream_key, parsed->stream_key_len, keystream);
    ncm_keystream_apply(keystream, header, want, 0);
    *header_len = want;
    return 0;
}

void ncm_inspect(const wchar_t *path, ncm_inspection *out)
{
    memset(out, 0, sizeof(*out));
    strcpy(out->audio_format, "unknown");
    strcpy(out->cover_format, "none");
    HANDLE file = open_read(path);
    if (file != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size_li;
        if (GetFileSizeEx(file, &size_li)) out->source_size = (uint64_t)size_li.QuadPart;
        CloseHandle(file);
    }
    ncm_parsed parsed;
    ncm_profile profile = NCM_PROFILE_DAMAGED;
    char err[256] = {0};
    if (ncm_parse(path, &parsed, &profile, err, sizeof(err)) != 0) {
        out->profile = profile;
        snprintf(out->detail, sizeof(out->detail), "%s", err);
        return;
    }
    out->profile = NCM_PROFILE_CLASSIC;
    out->cover_size = parsed.cover_size;
    out->audio_size = parsed.audio_size;
    strncpy(out->cover_format, parsed.cover_format, sizeof(out->cover_format) - 1);
    HANDLE f = open_read(path);
    if (f != INVALID_HANDLE_VALUE) {
        uint8_t header[16];
        size_t header_len = 0;
        if (read_decrypted_header(f, &parsed, header, &header_len) == 0) {
            strncpy(out->audio_format, ncm_detect_audio_format(header, header_len),
                    sizeof(out->audio_format) - 1);
        }
        CloseHandle(f);
    }
    if (strcmp(out->audio_format, "unknown") == 0) {
        snprintf(out->detail, sizeof(out->detail), "经典容器可解析，但音频负载格式不受支持");
    } else {
        snprintf(out->detail, sizeof(out->detail), "经典 NCM 容器");
    }
    out->has_metadata = 1;
    out->metadata = parsed.metadata;
    parsed.metadata = (ncm_metadata){0};
    ncm_parsed_free(&parsed);
}

static int read_cover_from_file(HANDLE file, const ncm_parsed *parsed, ncm_buf *out_cover,
                                char *err, size_t err_cap)
{
    if (parsed->cover_size == 0 || strcmp(parsed->cover_format, "unknown") == 0) return 0;
    if (parsed->cover_size > MAX_COVER_BYTES) {
        ncm_set_error(err, err_cap, "封面图片过大，无法写入标签");
        return -1;
    }
    if (ncm_buf_reserve(out_cover, (size_t)parsed->cover_size) != 0) {
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    if (read_at(file, parsed->cover_offset, out_cover->data, (size_t)parsed->cover_size) != 0) {
        ncm_set_error(err, err_cap, "无法读取封面");
        return -1;
    }
    out_cover->len = (size_t)parsed->cover_size;
    return 0;
}

int ncm_cover_data(const wchar_t *path, ncm_buf *out_cover, char *err, size_t err_cap)
{
    ncm_parsed parsed;
    ncm_profile profile = NCM_PROFILE_DAMAGED;
    if (ncm_parse(path, &parsed, &profile, err, err_cap) != 0) return -1;
    HANDLE file = open_read(path);
    if (file == INVALID_HANDLE_VALUE) {
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "无法读取文件");
        return -1;
    }
    int rc = read_cover_from_file(file, &parsed, out_cover, err, err_cap);
    CloseHandle(file);
    ncm_parsed_free(&parsed);
    return rc;
}

int ncm_decode_audio(const wchar_t *source, const wchar_t *temporary, int include_cover,
                     ncm_decode_progress_cb progress, void *user, ncm_decoded *out, char *err,
                     size_t err_cap)
{
    memset(out, 0, sizeof(*out));
    strcpy(out->cover_format, "none");
    ncm_parsed parsed;
    ncm_profile profile = NCM_PROFILE_DAMAGED;
    if (ncm_parse(source, &parsed, &profile, err, err_cap) != 0) return -1;

    HANDLE file = open_read(source);
    if (file == INVALID_HANDLE_VALUE) {
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "无法读取文件");
        return -1;
    }
    uint8_t header[16];
    size_t header_len = 0;
    if (read_decrypted_header(file, &parsed, header, &header_len) != 0) {
        CloseHandle(file);
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "无法读取音频头部");
        return -1;
    }
    const char *format = ncm_detect_audio_format(header, header_len);
    if (strcmp(format, "unknown") == 0) {
        CloseHandle(file);
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "不支持的音频负载格式");
        return -1;
    }
    strncpy(out->format, format, sizeof(out->format) - 1);

    if (include_cover) {
        ncm_buf cover;
        ncm_buf_init(&cover);
        if (read_cover_from_file(file, &parsed, &cover, err, err_cap) != 0) {
            ncm_buf_free(&cover);
            CloseHandle(file);
            ncm_parsed_free(&parsed);
            return -1;
        }
        out->cover = cover.data;
        out->cover_len = cover.len;
        strncpy(out->cover_format, parsed.cover_format, sizeof(out->cover_format) - 1);
    }

    HANDLE output = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, NULL);
    if (output == INVALID_HANDLE_VALUE) {
        ncm_decoded_free(out);
        CloseHandle(file);
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "无法创建临时文件");
        return -1;
    }
    uint8_t keystream[256];
    ncm_keystream(parsed.stream_key, parsed.stream_key_len, keystream);
    uint8_t *buffer = (uint8_t *)malloc(BUFFER_SIZE);
    if (!buffer) {
        CloseHandle(output);
        ncm_decoded_free(out);
        CloseHandle(file);
        ncm_parsed_free(&parsed);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }

    uint64_t total = parsed.audio_size;
    uint64_t completed = 0;
    if (progress) progress(0, total, user);
    int failed = 0;
    while (completed < total) {
        size_t want = (size_t)((total - completed) < BUFFER_SIZE ? (total - completed) : BUFFER_SIZE);
        size_t got = (size_t)want;
        if (read_at(file, parsed.audio_offset + completed, buffer, want) != 0) {
            ncm_set_error(err, err_cap, "读取音频失败");
            failed = 1;
            break;
        }
        ncm_keystream_apply(keystream, buffer, got, completed);
        DWORD written = 0;
        if (!WriteFile(output, buffer, (DWORD)got, &written, NULL) || written != (DWORD)got) {
            ncm_set_error(err, err_cap, "写入音频失败");
            failed = 1;
            break;
        }
        completed += got;
        if (progress) progress(completed, total, user);
    }
    free(buffer);
    CloseHandle(output);
    CloseHandle(file);
    ncm_parsed_free(&parsed);
    if (failed) {
        ncm_decoded_free(out);
        return -1;
    }
    out->audio_bytes = completed;
    return 0;
}
