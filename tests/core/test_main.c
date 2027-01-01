/* core 单元测试入口：util / json / crypto / ncm */
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/convert/ncm_task_meta.h"
#include "../../core/cover/ncm_cover.h"
#include "../../core/crypto/ncm_crypto.h"
#include "../../core/json/ncm_json.h"
#include "../../core/lyrics/ncm_lyrics.h"
#include "../../core/ncm/ncm.h"
#include "../../core/net/ncm_http.h"
#include "../../core/plan/ncm_plan.h"
#include "../../core/probe/ncm_probe.h"
#include "../../core/tag/ncm_tag.h"
#include "../../core/update/ncm_update.h"
#include "../../core/util/ncm_util.h"
#include "../../include/ncm_oui_core.h"

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            g_failures++;                                                                          \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                 \
        }                                                                                          \
    } while (0)

#define CHECK_STR(actual, expected)                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        const char *a_ = (actual);                                                                 \
        const char *e_ = (expected);                                                               \
        if (!a_ || strcmp(a_, e_) != 0) {                                                          \
            g_failures++;                                                                          \
            printf("FAIL %s:%d: got '%s' expected '%s'\n", __FILE__, __LINE__,                     \
                   a_ ? a_ : "(null)", e_);                                                        \
        }                                                                                          \
    } while (0)

static void test_crypto(void)
{
    /* FIPS-197 AES-128 测试向量 */
    const uint8_t key[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                             0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const uint8_t pt[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                            0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    const uint8_t ct[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                            0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    uint8_t out[16];
    ncm_aes128_encrypt_block(pt, key, out);
    CHECK(memcmp(out, ct, 16) == 0);
    ncm_aes128_decrypt_block(ct, key, out);
    CHECK(memcmp(out, pt, 16) == 0);

    /* PKCS7 往返 */
    const char *sample = "hello ncm metadata payload";
    ncm_buf enc, dec;
    ncm_buf_init(&enc);
    ncm_buf_init(&dec);
    CHECK(ncm_aes128_ecb_encrypt((const uint8_t *)sample, strlen(sample), key, &enc) == 0);
    CHECK(enc.len % 16 == 0 && enc.len > strlen(sample));
    CHECK(ncm_aes128_ecb_decrypt(enc.data, enc.len, key, &dec) == 0);
    CHECK(dec.len == strlen(sample) && memcmp(dec.data, sample, dec.len) == 0);
    ncm_buf_free(&enc);
    ncm_buf_free(&dec);

    /* PKCS7 边界：明文长度为 16 的整数倍时必须追加完整填充块（15/16/17/32/48 字节） */
    const size_t pkcs7_lengths[] = {0, 15, 16, 17, 32, 48};
    for (size_t i = 0; i < sizeof(pkcs7_lengths) / sizeof(pkcs7_lengths[0]); ++i) {
        size_t len = pkcs7_lengths[i];
        uint8_t *input = (uint8_t *)malloc(len ? len : 1);
        CHECK(input != NULL);
        if (!input) continue;
        for (size_t k = 0; k < len; ++k) input[k] = (uint8_t)(k * 7 + 3);
        ncm_buf e, d;
        ncm_buf_init(&e);
        ncm_buf_init(&d);
        CHECK(ncm_aes128_ecb_encrypt(input, len, key, &e) == 0);
        CHECK(e.len == len + (16 - (len % 16)));
        CHECK(ncm_aes128_ecb_decrypt(e.data, e.len, key, &d) == 0);
        CHECK(d.len == len && (len == 0 || memcmp(d.data, input, len) == 0));
        ncm_buf_free(&e);
        ncm_buf_free(&d);
        free(input);
    }

    /* Base64 */
    ncm_buf b;
    ncm_buf_init(&b);
    CHECK(ncm_base64_decode("aGVsbG8=", 8, &b) == 0);
    CHECK(b.len == 5 && memcmp(b.data, "hello", 5) == 0);
    ncm_buf_free(&b);
    ncm_buf_init(&b);
    CHECK(ncm_base64_decode("!!!", 3, &b) != 0);
    ncm_buf_free(&b);
    ncm_buf encoded, decoded;
    ncm_buf_init(&encoded);
    ncm_buf_init(&decoded);
    const uint8_t raw[] = {0x00, 0xff, 0x10, 0x20, 0x30, 0x99};
    CHECK(ncm_base64_encode(raw, sizeof(raw), &encoded) == 0);
    CHECK(ncm_base64_decode((const char *)encoded.data, encoded.len, &decoded) == 0);
    CHECK(decoded.len == sizeof(raw) && memcmp(decoded.data, raw, sizeof(raw)) == 0);
    ncm_buf_free(&encoded);
    ncm_buf_free(&decoded);

    /* 音频流密钥流：异或可逆 */
    const char *stream_key_text = "0123456789abcdef";
    uint8_t ks[256];
    ncm_keystream((const uint8_t *)stream_key_text, 16, ks);
    uint8_t data[5] = {1, 2, 3, 4, 5};
    ncm_keystream_apply(ks, data, 5, 250);
    ncm_keystream_apply(ks, data, 5, 250);
    CHECK(data[0] == 1 && data[4] == 5);
}

static void test_json(void)
{
    const char *text =
        "{\"musicName\":\"\\u6d4b\\u8bd5\\u6b4c\\u66f2\",\"artist\":[[\"\\u6d4b\\u8bd5\\u6b4c\\u624b\",1]],"
        "\"album\":\"A\\\"B\\\\C\",\"format\":\"mp3\",\"musicId\":\"123\",\"trackNumber\":3,"
        "\"nullValue\":null,\"ok\":true,\"n\":1.5}";
    ncm_json *root = ncm_json_parse(text, strlen(text));
    CHECK(root != NULL);
    if (!root) return;
    char *title = ncm_json_text(ncm_json_get(root, "musicName"));
    CHECK_STR(title, "测试歌曲");
    free(title);
    char *album = ncm_json_text(ncm_json_get(root, "album"));
    CHECK_STR(album, "A\"B\\C");
    free(album);
    CHECK(ncm_json_u64(ncm_json_get(root, "musicId")) == 123);
    CHECK(ncm_json_u64(ncm_json_get(root, "trackNumber")) == 3);
    CHECK(ncm_json_number(ncm_json_get(root, "n")) == 1.5);
    const ncm_json *artist = ncm_json_get(root, "artist");
    CHECK(artist && artist->type == NCM_JSON_ARRAY && artist->count == 1);
    const ncm_json *first = artist->items[0];
    CHECK(first && first->type == NCM_JSON_ARRAY &&
          strcmp(ncm_json_string(first->items[0]), "测试歌手") == 0);
    CHECK(ncm_json_parse("{bad", 4) == NULL);
    ncm_json_free(root);

    ncm_buf out;
    ncm_buf_init(&out);
    CHECK(ncm_json_append_escaped(&out, "a\"b\nc") == 0);
    CHECK_STR(ncm_buf_cstr(&out), "\"a\\\"b\\nc\"");
    ncm_buf_free(&out);
}

/* ---------------- NCM 构造与测试 ---------------- */

static const uint8_t HK_CORE_KEY[16] = {'h', 'z', 'H', 'R', 'A', 'm', 's', 'o',
                                        '5', 'k', 'I', 'n', 'b', 'a', 'x', 'W'};
static const uint8_t HK_METADATA_KEY[16] = {'#', '1', '4', 'l', 'j', 'k', '_', '!',
                                            '\\', ']', '&', '0', 'U', '<', '\'', '('};

static void write_file_bytes(const wchar_t *path, const uint8_t *data, size_t len)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, data, (DWORD)len, &written, NULL);
    CloseHandle(h);
}

static ncm_buf build_ncm_json(const uint8_t *audio, size_t audio_len, const uint8_t *cover,
                              size_t cover_len, size_t padding, const char *json)
{
    ncm_buf out;
    ncm_buf_init(&out);
    /* 密钥块 */
    ncm_buf key_plain;
    ncm_buf_init(&key_plain);
    ncm_buf_append_str(&key_plain, "neteasecloudmusic");
    ncm_buf_append_str(&key_plain, "0123456789abcdef");
    ncm_buf key_block;
    ncm_buf_init(&key_block);
    ncm_aes128_ecb_encrypt(key_plain.data, key_plain.len, HK_CORE_KEY, &key_block);
    for (size_t i = 0; i < key_block.len; ++i) key_block.data[i] ^= 0x64;

    /* 元数据块 */
    ncm_buf meta_plain;
    ncm_buf_init(&meta_plain);
    ncm_buf_append_str(&meta_plain, "music:");
    ncm_buf_append_str(&meta_plain, json);
    ncm_buf meta_cipher;
    ncm_buf_init(&meta_cipher);
    ncm_aes128_ecb_encrypt(meta_plain.data, meta_plain.len, HK_METADATA_KEY, &meta_cipher);
    ncm_buf meta_b64;
    ncm_buf_init(&meta_b64);
    ncm_base64_encode(meta_cipher.data, meta_cipher.len, &meta_b64);
    ncm_buf meta_block;
    ncm_buf_init(&meta_block);
    ncm_buf_append_str(&meta_block, "163 key(Don't modify):");
    ncm_buf_append(&meta_block, meta_b64.data, meta_b64.len);
    for (size_t i = 0; i < meta_block.len; ++i) meta_block.data[i] ^= 0x63;

    /* 加密音频 */
    ncm_buf encrypted_audio;
    ncm_buf_init(&encrypted_audio);
    ncm_buf_append(&encrypted_audio, audio, audio_len);
    uint8_t ks[256];
    ncm_keystream((const uint8_t *)"0123456789abcdef", 16, ks);
    ncm_keystream_apply(ks, encrypted_audio.data, encrypted_audio.len, 0);

    ncm_buf_append(&out, "CTENFDAM", 8);
    uint8_t marker[2] = {0x01, 0x70};
    ncm_buf_append(&out, marker, 2);
    uint32_t size = (uint32_t)key_block.len;
    ncm_buf_append(&out, &size, 4);
    ncm_buf_append(&out, key_block.data, key_block.len);
    size = (uint32_t)meta_block.len;
    ncm_buf_append(&out, &size, 4);
    ncm_buf_append(&out, meta_block.data, meta_block.len);
    uint8_t crc[4] = {0, 0, 0, 0};
    uint8_t version = 1;
    uint32_t frame = (uint32_t)(cover_len + padding);
    uint32_t cover_u32 = (uint32_t)cover_len;
    ncm_buf_append(&out, crc, 4);
    ncm_buf_append(&out, &version, 1);
    ncm_buf_append(&out, &frame, 4);
    ncm_buf_append(&out, &cover_u32, 4);
    if (cover_len > 0) ncm_buf_append(&out, cover, cover_len);
    for (size_t i = 0; i < padding; ++i) ncm_buf_append_byte(&out, 0);
    ncm_buf_append(&out, encrypted_audio.data, encrypted_audio.len);

    ncm_buf_free(&key_plain);
    ncm_buf_free(&key_block);
    ncm_buf_free(&meta_plain);
    ncm_buf_free(&meta_cipher);
    ncm_buf_free(&meta_b64);
    ncm_buf_free(&meta_block);
    ncm_buf_free(&encrypted_audio);
    return out;
}

static ncm_buf build_ncm(const uint8_t *audio, size_t audio_len, const uint8_t *cover,
                         size_t cover_len, size_t padding)
{
    return build_ncm_json(audio, audio_len, cover, cover_len, padding,
                          "{\"musicName\":\"测试歌曲\",\"artist\":[[\"测试歌手\",1]],\"album\":\"测试专辑\","
                          "\"format\":\"mp3\",\"musicId\":\"123\",\"albumId\":\"456\",\"trackNumber\":3,"
                          "\"discNumber\":1,\"duration\":1000}");
}

static ncm_buf make_audio(void)
{
    ncm_buf audio;
    ncm_buf_init(&audio);
    ncm_buf_append(&audio, "ID3\x04\x00\x00\x00\x00\x00\x00", 10);
    for (unsigned i = 0; i < 200000u; ++i) {
        ncm_buf_append_byte(&audio, (uint8_t)((i * 37u) & 0xFF));
    }
    return audio;
}

static ncm_buf make_cover(void)
{
    ncm_buf cover;
    ncm_buf_init(&cover);
    const uint8_t magic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    ncm_buf_append(&cover, magic, 8);
    for (unsigned i = 0; i < 1016u; ++i) ncm_buf_append_byte(&cover, (uint8_t)(i & 0xFF));
    return cover;
}

static void temp_path(const wchar_t *tag, wchar_t *out, size_t cap)
{
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(out, cap - 1, L"%sncm-oui-core-test-%s-%lu.ncm", dir, tag, GetCurrentProcessId());
    out[cap - 1] = 0;
}

static void test_ncm(void)
{
    ncm_buf audio = make_audio();
    ncm_buf cover = make_cover();
    wchar_t source[MAX_PATH], output[MAX_PATH];
    temp_path(L"decode", source, MAX_PATH);
    _snwprintf(output, MAX_PATH - 1, L"%s.out", source);
    output[MAX_PATH - 1] = 0;

    /* 三种封面布局：无封面 / 有封面 / 有 padding */
    for (int layout = 0; layout < 3; ++layout) {
        const uint8_t *cv = layout == 0 ? NULL : cover.data;
        size_t cv_len = layout == 0 ? 0 : cover.len;
        size_t padding = layout == 2 ? 4096 : 0;
        ncm_buf data = build_ncm(audio.data, audio.len, cv, cv_len, padding);
        write_file_bytes(source, data.data, data.len);

        ncm_inspection insp;
        ncm_inspect(source, &insp);
        CHECK(insp.profile == NCM_PROFILE_CLASSIC);
        CHECK_STR(insp.audio_format, "mp3");
        CHECK(insp.audio_size == audio.len);
        CHECK(insp.cover_size == cv_len);
        CHECK(insp.has_metadata == 1);
        CHECK_STR(insp.metadata.title, "测试歌曲");
        CHECK_STR(insp.metadata.artists, "测试歌手");
        CHECK_STR(insp.metadata.album, "测试专辑");
        CHECK_STR(insp.metadata.declared_format, "mp3");
        ncm_inspection_free(&insp);

        ncm_decoded decoded;
        char err[256] = {0};
        CHECK(ncm_decode_audio(source, output, 1, NULL, NULL, &decoded, err, sizeof(err)) == 0);
        CHECK_STR(decoded.format, "mp3");
        CHECK(decoded.audio_bytes == audio.len);
        CHECK(decoded.cover_len == cv_len);
        if (cv_len > 0) CHECK(memcmp(decoded.cover, cv, cv_len) == 0);
        ncm_decoded_free(&decoded);

        /* 输出音频逐字节等于明文 */
        HANDLE h = CreateFileW(output, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size;
            GetFileSizeEx(h, &size);
            CHECK((size_t)size.QuadPart == audio.len);
            uint8_t *buf = (uint8_t *)malloc((size_t)size.QuadPart + 1);
            DWORD read = 0;
            ReadFile(h, buf, (DWORD)size.QuadPart, &read, NULL);
            CHECK((size_t)read == audio.len && memcmp(buf, audio.data, audio.len) == 0);
            free(buf);
            CloseHandle(h);
        }
        DeleteFileW(output);
        ncm_buf_free(&data);
    }

    /* 损坏与外来文件 */
    write_file_bytes(source, (const uint8_t *)"CTENFDAM", 8);
    ncm_inspection insp;
    ncm_inspect(source, &insp);
    CHECK(insp.profile == NCM_PROFILE_DAMAGED);
    ncm_inspection_free(&insp);

    write_file_bytes(source, (const uint8_t *)"not an ncm file at all", 22);
    ncm_inspect(source, &insp);
    CHECK(insp.profile == NCM_PROFILE_NOT_NCM);
    ncm_inspection_free(&insp);

    /* 尾部截断：仍识别为经典容器，音频长度按 EOF 推导 */
    ncm_buf data = build_ncm(audio.data, audio.len, NULL, 0, 0);
    write_file_bytes(source, data.data, data.len - 1000);
    ncm_inspect(source, &insp);
    CHECK(insp.profile == NCM_PROFILE_CLASSIC);
    CHECK(insp.audio_size == audio.len - 1000);
    ncm_inspection_free(&insp);

    DeleteFileW(source);
    ncm_buf_free(&data);
    ncm_buf_free(&audio);
    ncm_buf_free(&cover);
}

/* ---------------- 标签写入测试 ---------------- */

static uint8_t *slurp_file(const wchar_t *path, size_t *out_len)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    GetFileSizeEx(h, &size);
    size_t len = (size_t)size.QuadPart;
    uint8_t *data = (uint8_t *)malloc(len + 1);
    DWORD read = 0;
    ReadFile(h, data, (DWORD)len, &read, NULL);
    CloseHandle(h);
    *out_len = (size_t)read;
    return data;
}

static int bytes_contains(const uint8_t *hay, size_t hlen, const void *needle, size_t nlen)
{
    if (nlen == 0) return 1;
    if (hlen < nlen) return 0;
    for (size_t i = 0; i + nlen <= hlen; ++i) {
        if (memcmp(hay + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int bytes_suffix(const uint8_t *data, size_t len, const void *suffix, size_t slen)
{
    if (len < slen) return 0;
    return memcmp(data + len - slen, suffix, slen) == 0;
}

static uint32_t t_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t t_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t t_syncsafe(const uint8_t *p)
{
    return ((uint32_t)(p[0] & 0x7F) << 21) | ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7) | (uint32_t)(p[3] & 0x7F);
}

static int flac_test_block(const uint8_t *file, size_t len, int want, const uint8_t **out,
                           size_t *out_len)
{
    if (len < 4 || memcmp(file, "fLaC", 4) != 0) return 0;
    size_t pos = 4;
    while (pos + 4 <= len) {
        uint8_t header = file[pos];
        uint32_t blen = ((uint32_t)file[pos + 1] << 16) | ((uint32_t)file[pos + 2] << 8) |
                        file[pos + 3];
        pos += 4;
        if (pos + blen > len) return 0;
        if ((header & 0x7F) == want) {
            *out = file + pos;
            *out_len = blen;
            return 1;
        }
        pos += blen;
        if (header & 0x80) break;
    }
    return 0;
}

static int id3_test_frame(const uint8_t *tag, size_t tag_len, const char *id, const uint8_t **out,
                          size_t *out_len)
{
    if (tag_len < 10 || memcmp(tag, "ID3", 3) != 0) return 0;
    int ver = tag[3];
    uint32_t size = t_syncsafe(tag + 6);
    size_t pos = 10;
    size_t end = 10 + (size_t)size;
    if (end > tag_len) end = tag_len;
    while (pos + 10 <= end) {
        if (tag[pos] == 0) break;
        uint32_t fsize = (ver == 4) ? t_syncsafe(tag + pos + 4) : t_be32(tag + pos + 4);
        pos += 10;
        if (fsize == 0 || pos + fsize > end) break;
        if (memcmp(tag + pos - 10, id, 4) == 0) {
            *out = tag + pos;
            *out_len = fsize;
            return 1;
        }
        pos += fsize;
    }
    return 0;
}

static char *id3_test_decode_text(const uint8_t *payload, size_t len)
{
    if (len < 1) return NULL;
    int enc = payload[0];
    if (enc == 3 || enc == 0) {
        size_t n = 0;
        while (n < len - 1 && payload[1 + n] != 0) n++;
        char *s = (char *)malloc(n + 1);
        memcpy(s, payload + 1, n);
        s[n] = 0;
        return s;
    }
    if (enc == 1) {
        const uint8_t *p = payload + 1;
        size_t n = len - 1;
        if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
            p += 2;
            n -= 2;
        }
        size_t chars = n / 2;
        wchar_t *wide = (wchar_t *)malloc((chars + 1) * sizeof(wchar_t));
        for (size_t i = 0; i < chars; ++i) {
            unsigned ch = (unsigned)p[i * 2] | ((unsigned)p[i * 2 + 1] << 8);
            if (ch == 0) {
                chars = i;
                break;
            }
            wide[i] = (wchar_t)ch;
        }
        wide[chars] = 0;
        int need = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
        char *s = (char *)malloc((size_t)(need > 0 ? need : 1));
        if (need > 0) WideCharToMultiByte(CP_UTF8, 0, wide, -1, s, need, NULL, NULL);
        else s[0] = 0;
        free(wide);
        return s;
    }
    return NULL;
}

static void append_id3_test_frame(ncm_buf *out, const char *id, const uint8_t *payload,
                                  size_t len)
{
    uint8_t header[10];
    memcpy(header, id, 4);
    header[4] = (uint8_t)((len >> 21) & 0x7F);
    header[5] = (uint8_t)((len >> 14) & 0x7F);
    header[6] = (uint8_t)((len >> 7) & 0x7F);
    header[7] = (uint8_t)(len & 0x7F);
    header[8] = 0;
    header[9] = 0;
    ncm_buf_append(out, header, 10);
    ncm_buf_append(out, payload, len);
}

static ncm_buf wrap_id3v24(const ncm_buf *frames)
{
    ncm_buf out;
    ncm_buf_init(&out);
    uint8_t header[10] = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0};
    size_t len = frames->len;
    header[6] = (uint8_t)((len >> 21) & 0x7F);
    header[7] = (uint8_t)((len >> 14) & 0x7F);
    header[8] = (uint8_t)((len >> 7) & 0x7F);
    header[9] = (uint8_t)(len & 0x7F);
    ncm_buf_append(&out, header, 10);
    ncm_buf_append(&out, frames->data, frames->len);
    return out;
}

static void test_tag(void)
{
    wchar_t path[MAX_PATH];
    temp_path(L"tag", path, MAX_PATH);
    const uint8_t cover[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3, 4, 5, 6, 7, 8};
    const char *lyrics = "[00:01.00]第一句\n[00:02.00]第二句";
    const char *flac_audio = "FLAC_AUDIO_PAYLOAD_0123456789";
    ncm_tag_fields fields;
    ncm_tag_options opt;
    char err[256] = {0};

    /* ---------- FLAC ---------- */
    {
        ncm_buf flac;
        ncm_buf_init(&flac);
        ncm_buf_append(&flac, "fLaC", 4);
        const uint8_t si_header[4] = {0x00, 0x00, 0x00, 34};
        ncm_buf_append(&flac, si_header, 4);
        uint8_t si[34];
        for (int i = 0; i < 34; ++i) si[i] = (uint8_t)(0x10 + i);
        ncm_buf_append(&flac, si, 34);
        const uint8_t pad_header[4] = {0x81, 0x00, 0x00, 0x08};
        ncm_buf_append(&flac, pad_header, 4);
        uint8_t pad[8] = {0};
        ncm_buf_append(&flac, pad, 8);
        ncm_buf_append(&flac, flac_audio, strlen(flac_audio));
        write_file_bytes(path, flac.data, flac.len);
        ncm_buf_free(&flac);

        memset(&fields, 0, sizeof(fields));
        fields.title = "测试标题";
        fields.artist = "歌手A";
        fields.album = "专辑A";
        fields.album_artist = "专辑歌手";
        fields.year = "2024";
        fields.track = 3;
        fields.disc = 1;
        fields.lyrics = lyrics;
        memset(&opt, 0, sizeof(opt));
        opt.write_text = 1;
        opt.write_cover = 1;
        opt.write_lyrics = 1;
        opt.cover = cover;
        opt.cover_len = sizeof(cover);
        opt.cover_mime = "image/png";
        CHECK(ncm_tag_write(path, "flac", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);

        size_t len = 0;
        uint8_t *data = slurp_file(path, &len);
        CHECK(data && len > 4 && memcmp(data, "fLaC", 4) == 0);
        const uint8_t *vc = NULL;
        size_t vc_len = 0;
        CHECK(flac_test_block(data, len, 4, &vc, &vc_len));
        if (vc) {
            CHECK(bytes_contains(vc, vc_len, "TITLE=测试标题", strlen("TITLE=测试标题")));
            CHECK(bytes_contains(vc, vc_len, "ARTIST=歌手A", strlen("ARTIST=歌手A")));
            CHECK(bytes_contains(vc, vc_len, "ALBUM=专辑A", strlen("ALBUM=专辑A")));
            CHECK(bytes_contains(vc, vc_len, "ALBUMARTIST=专辑歌手", strlen("ALBUMARTIST=专辑歌手")));
            CHECK(bytes_contains(vc, vc_len, "TRACKNUMBER=3", 13));
            CHECK(bytes_contains(vc, vc_len, "DISCNUMBER=1", 12));
            CHECK(bytes_contains(vc, vc_len, "DATE=2024", 9));
            CHECK(bytes_contains(vc, vc_len, "LYRICS=[00:01.00]第一句\n[00:02.00]第二句",
                                 strlen("LYRICS=[00:01.00]第一句\n[00:02.00]第二句")));
        }
        const uint8_t *si_out = NULL;
        size_t si_len = 0;
        CHECK(flac_test_block(data, len, 0, &si_out, &si_len));
        if (si_out && si_len == 34) {
            uint8_t expect_si[34];
            for (int i = 0; i < 34; ++i) expect_si[i] = (uint8_t)(0x10 + i);
            CHECK(memcmp(si_out, expect_si, 34) == 0);
        }
        const uint8_t *pic = NULL;
        size_t pic_len = 0;
        CHECK(flac_test_block(data, len, 6, &pic, &pic_len));
        if (pic && pic_len >= 8) {
            CHECK(t_be32(pic) == 3);
            CHECK(bytes_contains(pic, pic_len, cover, sizeof(cover)));
        }
        CHECK(bytes_suffix(data, len, flac_audio, strlen(flac_audio)));
        free(data);

        /* replace_existing=false：已有标题不被覆盖，新字段仍写入 */
        fields.title = "新标题";
        fields.artist = "";
        opt.write_cover = 0;
        opt.write_lyrics = 0;
        opt.replace_existing = 0;
        CHECK(ncm_tag_write(path, "flac", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);
        data = slurp_file(path, &len);
        vc = NULL;
        CHECK(data && flac_test_block(data, len, 4, &vc, &vc_len));
        if (vc) {
            CHECK(bytes_contains(vc, vc_len, "TITLE=测试标题", strlen("TITLE=测试标题")));
            CHECK(!bytes_contains(vc, vc_len, "新标题", strlen("新标题")));
            CHECK(bytes_contains(vc, vc_len, "ARTIST=歌手A", strlen("ARTIST=歌手A")));
        }
        free(data);

        /* replace_existing=true：标题被覆盖 */
        opt.replace_existing = 1;
        CHECK(ncm_tag_write(path, "flac", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);
        data = slurp_file(path, &len);
        vc = NULL;
        CHECK(data && flac_test_block(data, len, 4, &vc, &vc_len));
        if (vc) {
            CHECK(bytes_contains(vc, vc_len, "TITLE=新标题", strlen("TITLE=新标题")));
            CHECK(!bytes_contains(vc, vc_len, "测试标题", strlen("测试标题")));
        }
        free(data);
        DeleteFileW(path);
    }

    /* ---------- MP3（已有 ID3v2.4 标签） ---------- */
    {
        const uint8_t mp3_audio[] = {0xFF, 0xFB, 0x90, 0x00, 'A', 'U', 'D', 'I', 'O', '!', '!'};
        ncm_buf frames;
        ncm_buf_init(&frames);
        const uint8_t old_title[] = {0x03, 'O', 'l', 'd', 'T', 'i', 't', 'l', 'e'};
        append_id3_test_frame(&frames, "TIT2", old_title, sizeof(old_title));
        const uint8_t old_album[] = {0x03, 'O', 'l', 'd', 'A', 'l', 'b', 'u', 'm'};
        append_id3_test_frame(&frames, "TALB", old_album, sizeof(old_album));
        const uint8_t txxx[] = {0x00, 'X', '=', '1'};
        append_id3_test_frame(&frames, "TXXX", txxx, sizeof(txxx));
        ncm_buf tag = wrap_id3v24(&frames);
        ncm_buf mp3;
        ncm_buf_init(&mp3);
        ncm_buf_append(&mp3, tag.data, tag.len);
        ncm_buf_append(&mp3, mp3_audio, sizeof(mp3_audio));
        write_file_bytes(path, mp3.data, mp3.len);
        ncm_buf_free(&frames);
        ncm_buf_free(&tag);
        ncm_buf_free(&mp3);

        memset(&fields, 0, sizeof(fields));
        fields.title = "新标题";
        fields.artist = "歌手";
        fields.album = "新专辑";
        fields.year = "2021";
        fields.track = 5;
        fields.disc = 2;
        fields.lyrics = lyrics;
        memset(&opt, 0, sizeof(opt));
        opt.write_text = 1;
        opt.write_cover = 1;
        opt.write_lyrics = 1;
        opt.cover = cover;
        opt.cover_len = sizeof(cover);
        opt.cover_mime = "image/png";
        CHECK(ncm_tag_write(path, "mp3", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);

        size_t len = 0;
        uint8_t *data = slurp_file(path, &len);
        CHECK(data && len > 10 && memcmp(data, "ID3", 3) == 0 && data[3] == 4);
        const uint8_t *frame = NULL;
        size_t frame_len = 0;
        CHECK(id3_test_frame(data, len, "TIT2", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "OldTitle"); /* replace_existing=false 保留已有 */
            free(text);
        }
        CHECK(id3_test_frame(data, len, "TPE1", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "歌手");
            free(text);
        }
        CHECK(id3_test_frame(data, len, "TALB", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "OldAlbum");
            free(text);
        }
        CHECK(id3_test_frame(data, len, "TRCK", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "5");
            free(text);
        }
        CHECK(id3_test_frame(data, len, "TPOS", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "2");
            free(text);
        }
        CHECK(id3_test_frame(data, len, "TDRC", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "2021");
            free(text);
        }
        CHECK(id3_test_frame(data, len, "USLT", &frame, &frame_len));
        if (frame) {
            CHECK(bytes_contains(frame, frame_len, "第一句", strlen("第一句")));
        }
        CHECK(id3_test_frame(data, len, "APIC", &frame, &frame_len));
        if (frame) {
            CHECK(bytes_contains(frame, frame_len, cover, sizeof(cover)));
        }
        CHECK(id3_test_frame(data, len, "TXXX", &frame, &frame_len));
        if (frame) {
            CHECK(bytes_contains(frame, frame_len, "X=1", 3));
        }
        CHECK(bytes_suffix(data, len, mp3_audio, sizeof(mp3_audio)));
        free(data);

        /* replace_existing=true 覆盖标题，未知帧保留 */
        memset(&fields, 0, sizeof(fields));
        fields.title = "新标题2";
        fields.artist = "";
        opt.write_cover = 0;
        opt.write_lyrics = 0;
        opt.replace_existing = 1;
        CHECK(ncm_tag_write(path, "mp3", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);
        data = slurp_file(path, &len);
        CHECK(data && id3_test_frame(data, len, "TIT2", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "新标题2");
            free(text);
        }
        CHECK(data && id3_test_frame(data, len, "TXXX", &frame, &frame_len));
        CHECK(data && id3_test_frame(data, len, "TPE1", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "歌手");
            free(text);
        }
        free(data);
        DeleteFileW(path);
    }

    /* ---------- WAV ---------- */
    {
        ncm_buf wav;
        ncm_buf_init(&wav);
        ncm_buf_append(&wav, "RIFF", 4);
        uint8_t zero4[4] = {0, 0, 0, 0};
        ncm_buf_append(&wav, zero4, 4);
        ncm_buf_append(&wav, "WAVE", 4);
        ncm_buf_append(&wav, "fmt ", 4);
        uint8_t fmt_size[4] = {16, 0, 0, 0};
        ncm_buf_append(&wav, fmt_size, 4);
        uint8_t fmt[16] = {0};
        ncm_buf_append(&wav, fmt, 16);
        ncm_buf_append(&wav, "data", 4);
        uint8_t data_size[4] = {8, 0, 0, 0};
        ncm_buf_append(&wav, data_size, 4);
        const uint8_t pcm[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        ncm_buf_append(&wav, pcm, 8);
        write_file_bytes(path, wav.data, wav.len);
        ncm_buf_free(&wav);

        memset(&fields, 0, sizeof(fields));
        fields.title = "测试标题";
        fields.lyrics = lyrics;
        memset(&opt, 0, sizeof(opt));
        opt.write_text = 1;
        opt.write_lyrics = 1;
        opt.write_cover = 1;
        opt.cover = cover;
        opt.cover_len = sizeof(cover);
        opt.cover_mime = "image/png";
        CHECK(ncm_tag_write(path, "wav", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);
        size_t len = 0;
        uint8_t *file = slurp_file(path, &len);
        CHECK(file && len > 12 && memcmp(file, "RIFF", 4) == 0 &&
              memcmp(file + 8, "WAVE", 4) == 0);
        CHECK(file && bytes_contains(file, len, pcm, sizeof(pcm)));
        /* 定位 "ID3 " chunk */
        const uint8_t *tag = NULL;
        size_t tag_len = 0;
        if (file) {
            size_t pos = 12;
            while (pos + 8 <= len) {
                uint32_t csize = t_le32(file + pos + 4);
                if (memcmp(file + pos, "ID3 ", 4) == 0) {
                    tag = file + pos + 8;
                    tag_len = csize;
                    break;
                }
                pos += 8 + (size_t)csize + (csize & 1 ? 1 : 0);
            }
        }
        CHECK(tag != NULL);
        const uint8_t *frame = NULL;
        size_t frame_len = 0;
        CHECK(tag && id3_test_frame(tag, tag_len, "TIT2", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "测试标题");
            free(text);
        }
        CHECK(tag && id3_test_frame(tag, tag_len, "APIC", &frame, &frame_len));
        if (frame) CHECK(bytes_contains(frame, frame_len, cover, sizeof(cover)));
        free(file);

        /* 二次写入 replace_existing=false：旧字段保留 */
        memset(&fields, 0, sizeof(fields));
        fields.title = "WAV新标题";
        fields.artist = "歌手W";
        opt.write_cover = 0;
        opt.write_lyrics = 0;
        opt.replace_existing = 0;
        CHECK(ncm_tag_write(path, "wav", &fields, &opt, err, sizeof(err)) == NCM_TAG_OK);
        file = slurp_file(path, &len);
        tag = NULL;
        tag_len = 0;
        if (file) {
            size_t pos = 12;
            while (pos + 8 <= len) {
                uint32_t csize = t_le32(file + pos + 4);
                if (memcmp(file + pos, "ID3 ", 4) == 0) {
                    tag = file + pos + 8;
                    tag_len = csize;
                    break;
                }
                pos += 8 + (size_t)csize + (csize & 1 ? 1 : 0);
            }
        }
        frame = NULL;
        CHECK(tag && id3_test_frame(tag, tag_len, "TIT2", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "测试标题");
            free(text);
        }
        frame = NULL;
        CHECK(tag && id3_test_frame(tag, tag_len, "TPE1", &frame, &frame_len));
        if (frame) {
            char *text = id3_test_decode_text(frame, frame_len);
            CHECK_STR(text, "歌手W");
            free(text);
        }
        free(file);
        DeleteFileW(path);
    }

    /* 不支持的格式 */
    memset(&fields, 0, sizeof(fields));
    fields.title = "x";
    memset(&opt, 0, sizeof(opt));
    opt.write_text = 1;
    CHECK(ncm_tag_write(path, "m4a", &fields, &opt, err, sizeof(err)) ==
          NCM_TAG_UNSUPPORTED_FORMAT);
    CHECK(ncm_tag_write(path, "ogg", &fields, &opt, err, sizeof(err)) ==
          NCM_TAG_UNSUPPORTED_FORMAT);
}

/* ---------------- 路径规划测试 ---------------- */

static void write_wide_bytes(const wchar_t *path, const void *data, size_t len)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, data, (DWORD)len, &written, NULL);
    CloseHandle(h);
}

static int wide_exists(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static int wide_file_equals(const wchar_t *path, const void *data, size_t len)
{
    size_t got_len = 0;
    uint8_t *got = slurp_file(path, &got_len);
    if (!got) return 0;
    int equal = got_len == len && (len == 0 || memcmp(got, data, len) == 0);
    free(got);
    return equal;
}

static void test_plan(void)
{
    char err[256] = {0};

    /* 文件名清洗 */
    char *s = ncm_plan_safe_name("a/b:c*?\"<>|");
    CHECK_STR(s, "a_b_c______");
    free(s);
    s = ncm_plan_safe_name("  trailing.  ");
    CHECK_STR(s, "trailing");
    free(s);
    s = ncm_plan_safe_name("");
    CHECK_STR(s, "audio");
    free(s);
    s = ncm_plan_safe_name("CON");
    CHECK_STR(s, "_CON");
    free(s);
    s = ncm_plan_safe_name("con.txt");
    CHECK_STR(s, "_con.txt");
    free(s);
    char longtext[201];
    memset(longtext, 'x', 200);
    longtext[200] = 0;
    s = ncm_plan_safe_name(longtext);
    CHECK(s && strlen(s) == 120);
    free(s);

    /* 模板校验 */
    ncm_plan_options opts;
    ncm_plan_options_default(&opts);
    CHECK(opts.layout == NCM_LAYOUT_CURRENT && opts.name_format == NCM_NAME_TITLE_ARTIST &&
          opts.conflict == NCM_CONFLICT_RENAME);
    opts.layout = NCM_LAYOUT_CUSTOM;
    opts.template = "../{title}";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) != 0);
    opts.template = "C:/{title}";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) != 0);
    opts.template = "{unknown}/{title}";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) != 0);
    opts.template = "{artist";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) != 0);
    opts.template = "{artist}/{album}/{track} - {title}";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) == 0);
    opts.template = "   ";
    CHECK(ncm_plan_validate(&opts, err, sizeof(err)) != 0);
    ncm_plan_options_default(&opts);

    ncm_plan_meta meta;
    memset(&meta, 0, sizeof(meta));
    meta.song_id = 42;
    meta.title = "测试歌曲";
    meta.artist = "歌手甲 / 歌手乙";
    meta.album = "测试专辑";
    meta.album_artist = "歌手甲";
    meta.track = 3;
    meta.disc = 1;
    meta.duration_ms = 1000;

    ncm_plan_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.directory = L"C:\\out";
    ctx.collection = "本地转换";
    ctx.index = 2;
    ctx.source = L"C:\\in\\歌曲.ncm";
    ctx.input_root = L"C:\\in";

    wchar_t *path = NULL;
    CHECK(ncm_plan_path(&ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\测试歌曲-歌手甲 _ 歌手乙.flac") == 0);
    free(path);
    path = NULL;

    opts.name_format = NCM_NAME_TITLE;
    CHECK(ncm_plan_path(&ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\测试歌曲.flac") == 0);
    free(path);
    path = NULL;

    opts.name_format = NCM_NAME_ARTIST_TITLE;
    CHECK(ncm_plan_path(&ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\歌手甲 _ 歌手乙-测试歌曲.flac") == 0);
    free(path);
    path = NULL;

    opts.name_format = NCM_NAME_TITLE_ARTIST;
    opts.layout = NCM_LAYOUT_ARTIST_ALBUM;
    CHECK(ncm_plan_path(&ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\歌手甲\\测试专辑\\测试歌曲-歌手甲 _ 歌手乙.flac") == 0);
    free(path);
    path = NULL;

    opts.layout = NCM_LAYOUT_CUSTOM;
    opts.template = "{artist}/{album}/{track} - {title}";
    CHECK(ncm_plan_path(&ctx, &meta, "", "mp3", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\歌手甲 _ 歌手乙\\测试专辑\\03 - 测试歌曲.mp3") == 0);
    free(path);
    path = NULL;

    opts.layout = NCM_LAYOUT_PLAYLIST;
    CHECK(ncm_plan_path(&ctx, &meta, "", "mp3", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\本地转换\\02 - 歌手甲 _ 歌手乙 - 测试歌曲.mp3") == 0);
    free(path);
    path = NULL;

    /* Source 布局 */
    opts.layout = NCM_LAYOUT_SOURCE;
    ncm_plan_context src_ctx = ctx;
    src_ctx.source = L"C:\\in\\sub\\dir\\歌曲.ncm";
    CHECK(ncm_plan_path(&src_ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\sub\\dir\\测试歌曲-歌手甲 _ 歌手乙.flac") == 0);
    free(path);
    path = NULL;
    src_ctx.source = L"C:\\other\\歌曲.ncm";
    CHECK(ncm_plan_path(&src_ctx, &meta, "", "flac", &opts, &path, err, sizeof(err)) != 0);
    CHECK(path == NULL);

    /* 标题回退 */
    opts.layout = NCM_LAYOUT_CURRENT;
    ncm_plan_meta fallback = meta;
    fallback.title = "   ";
    fallback.song_id = 0;
    CHECK(ncm_plan_path(&ctx, &fallback, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\audio-歌手甲 _ 歌手乙.flac") == 0);
    free(path);
    path = NULL;
    fallback.song_id = 7;
    fallback.artist = "";
    CHECK(ncm_plan_path(&ctx, &fallback, "", "flac", &opts, &path, err, sizeof(err)) == 0);
    CHECK(path && wcscmp(path, L"C:\\out\\7.flac") == 0);
    free(path);
    path = NULL;

    /* 冲突命名与伴随文件 */
    wchar_t *numbered = ncm_plan_numbered(L"C:\\out\\歌曲.flac", 0);
    CHECK(numbered && wcscmp(numbered, L"C:\\out\\歌曲.flac") == 0);
    free(numbered);
    numbered = ncm_plan_numbered(L"C:\\out\\歌曲.flac", 1);
    CHECK(numbered && wcscmp(numbered, L"C:\\out\\歌曲 (1).flac") == 0);
    free(numbered);
    wchar_t *comp = ncm_plan_companion(L"C:\\out\\歌曲.flac", ".lrc");
    CHECK(comp && wcscmp(comp, L"C:\\out\\歌曲.lrc") == 0);
    free(comp);

    /* 提交 / 附加文件 / 歌单（临时目录） */
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-plan-%lu", temp_root, (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t base[MAX_PATH];
    wchar_t tmp1[MAX_PATH], tmp2[MAX_PATH], tmp3[MAX_PATH];
    _snwprintf(base, MAX_PATH - 1, L"%s\\out.flac", dir);
    _snwprintf(tmp1, MAX_PATH - 1, L"%s\\tmp1.tmp", dir);
    _snwprintf(tmp2, MAX_PATH - 1, L"%s\\tmp2.tmp", dir);
    _snwprintf(tmp3, MAX_PATH - 1, L"%s\\tmp3.tmp", dir);

    write_wide_bytes(tmp1, "AUDIO1", 6);
    wchar_t *out = NULL;
    int skipped = 0;
    CHECK(ncm_plan_commit(tmp1, base, NCM_CONFLICT_RENAME, NULL, 0, &out, &skipped, NULL, NULL,
                          err, sizeof(err)) == 0);
    CHECK(out && wcscmp(out, base) == 0 && skipped == 0);
    free(out);
    out = NULL;
    CHECK(wide_file_equals(base, "AUDIO1", 6));

    /* 已存在 + Rename -> (1) */
    write_wide_bytes(tmp2, "AUDIO2", 6);
    CHECK(ncm_plan_commit(tmp2, base, NCM_CONFLICT_RENAME, NULL, 0, &out, &skipped, NULL, NULL,
                          err, sizeof(err)) == 0);
    CHECK(out != NULL);
    if (out) {
        CHECK(wide_file_equals(out, "AUDIO2", 6));
        const wchar_t *name = out;
        for (const wchar_t *p = out; *p; ++p) {
            if (*p == L'\\') name = p + 1;
        }
        CHECK(wcscmp(name, L"out (1).flac") == 0);
        free(out);
        out = NULL;
    }

    /* 已存在 + Skip */
    write_wide_bytes(tmp3, "AUDIO3", 6);
    CHECK(ncm_plan_commit(tmp3, base, NCM_CONFLICT_SKIP, NULL, 0, &out, &skipped, NULL, NULL, err,
                          sizeof(err)) == 0);
    CHECK(out && wcscmp(out, base) == 0 && skipped == 1);
    free(out);
    out = NULL;
    CHECK(wide_exists(tmp3));
    CHECK(wide_file_equals(base, "AUDIO1", 6));

    /* 已存在 + Overwrite */
    CHECK(ncm_plan_commit(tmp3, base, NCM_CONFLICT_OVERWRITE, NULL, 0, &out, &skipped, NULL, NULL,
                          err, sizeof(err)) == 0);
    CHECK(out && wcscmp(out, base) == 0 && skipped == 0);
    free(out);
    out = NULL;
    CHECK(!wide_exists(tmp3));
    CHECK(wide_file_equals(base, "AUDIO3", 6));

    /* 伴随文件冲突触发重命名 */
    wchar_t song[MAX_PATH], song_lrc[MAX_PATH], tmp4[MAX_PATH], song1[MAX_PATH];
    _snwprintf(song, MAX_PATH - 1, L"%s\\song.flac", dir);
    _snwprintf(song_lrc, MAX_PATH - 1, L"%s\\song.lrc", dir);
    _snwprintf(tmp4, MAX_PATH - 1, L"%s\\tmp4.tmp", dir);
    _snwprintf(song1, MAX_PATH - 1, L"%s\\song (1).flac", dir);
    write_wide_bytes(song_lrc, "OLD", 3);
    write_wide_bytes(tmp4, "AUDIO4", 6);
    const char *companions[] = {".lrc"};
    CHECK(ncm_plan_commit(tmp4, song, NCM_CONFLICT_RENAME, companions, 1, &out, &skipped, NULL,
                          NULL, err, sizeof(err)) == 0);
    CHECK(out && wcscmp(out, song1) == 0);
    free(out);
    out = NULL;
    CHECK(wide_file_equals(song1, "AUDIO4", 6));

    /* 附加文件写入 */
    wchar_t side[MAX_PATH];
    _snwprintf(side, MAX_PATH - 1, L"%s\\side.lrc", dir);
    CHECK(ncm_plan_write_additional(side, (const uint8_t *)"LRC:DATA", 8, NCM_CONFLICT_RENAME,
                                    &out, err, sizeof(err)) == 0);
    CHECK(out && wcscmp(out, side) == 0);
    free(out);
    out = NULL;
    CHECK(wide_file_equals(side, "LRC:DATA", 8));
    /* 相同内容再次写入视为成功 */
    CHECK(ncm_plan_write_additional(side, (const uint8_t *)"LRC:DATA", 8, NCM_CONFLICT_RENAME,
                                    &out, err, sizeof(err)) == 0);
    free(out);
    out = NULL;
    /* 不同内容且不覆盖 -> 失败 */
    CHECK(ncm_plan_write_additional(side, (const uint8_t *)"LRC:NEW!", 8, NCM_CONFLICT_RENAME,
                                    &out, err, sizeof(err)) != 0);
    CHECK(out == NULL);
    CHECK(ncm_plan_write_additional(side, (const uint8_t *)"LRC:NEW!", 8, NCM_CONFLICT_OVERWRITE,
                                    &out, err, sizeof(err)) == 0);
    free(out);
    out = NULL;
    CHECK(wide_file_equals(side, "LRC:NEW!", 8));

    /* M3U8 */
    wchar_t m3u_song[MAX_PATH];
    _snwprintf(m3u_song, MAX_PATH - 1, L"%s\\m3u_song.flac", dir);
    write_wide_bytes(m3u_song, "X", 1);
    ncm_playlist_entry entries[2];
    memset(entries, 0, sizeof(entries));
    entries[0].path = m3u_song;
    entries[0].artist = "歌手A";
    entries[0].title = "标题A";
    entries[0].duration_ms = 1500;
    wchar_t missing[MAX_PATH];
    _snwprintf(missing, MAX_PATH - 1, L"%s\\missing.flac", dir);
    entries[1].path = missing;
    entries[1].artist = "B";
    entries[1].title = "T";
    entries[1].duration_ms = 0;
    CHECK(ncm_plan_write_playlist(dir, "我的歌单", entries, 2, NCM_CONFLICT_RENAME, &out, err,
                                  sizeof(err)) == 0);
    CHECK(out != NULL);
    if (out) {
        size_t pl_len = 0;
        uint8_t *pl = slurp_file(out, &pl_len);
        const char *expect = "#EXTM3U\n#EXTINF:1,歌手A - 标题A\n./m3u_song.flac\n";
        CHECK(pl && pl_len == strlen(expect) && memcmp(pl, expect, strlen(expect)) == 0);
        free(pl);
        free(out);
        out = NULL;
    }
    /* 全部不可用 -> 不生成 */
    CHECK(ncm_plan_write_playlist(dir, "空歌单", entries + 1, 1, NCM_CONFLICT_RENAME, &out, err,
                                  sizeof(err)) == 0);
    CHECK(out == NULL);

    /* 空间检查与临时路径 */
    CHECK(ncm_plan_check_space(dir, 0, 0, err, sizeof(err)) == 0);
    CHECK(ncm_plan_check_space(dir, 1024 * 1024, 0, err, sizeof(err)) == 0);
    CHECK(ncm_plan_check_space(dir, (uint64_t)-1 / 2, 1, err, sizeof(err)) != 0);
    wchar_t *temp_name = ncm_plan_temp_path(dir, "pre-", ".tmp");
    CHECK(temp_name && wcsstr(temp_name, L"pre-") != NULL && wcsstr(temp_name, L".tmp") != NULL);
    free(temp_name);

    /* 清理 */
    DeleteFileW(base);
    wchar_t out1[MAX_PATH];
    _snwprintf(out1, MAX_PATH - 1, L"%s\\out (1).flac", dir);
    DeleteFileW(out1);
    DeleteFileW(tmp2);
    DeleteFileW(tmp3);
    DeleteFileW(song_lrc);
    DeleteFileW(song1);
    DeleteFileW(tmp4);
    DeleteFileW(side);
    DeleteFileW(m3u_song);
    wchar_t pl_file[MAX_PATH];
    _snwprintf(pl_file, MAX_PATH - 1, L"%s\\我的歌单.m3u8", dir);
    DeleteFileW(pl_file);
    RemoveDirectoryW(dir);
}

/* ---------------- 网络传输 Mock（离线测试在线歌词与版本检查） ---------------- */

typedef struct net_mock_state {
    int calls;
    int status;
    int fail;
    char body[4096];
    char err[128];
    char last_url[512];
    int saw_accept;
    int saw_referer;
    int saw_github_version;
} net_mock_state;

static net_mock_state g_net_mock;

static int net_mock_transport(const char *url, const char *const *header_names,
                              const char *const *header_values, size_t header_count,
                              int *out_status, char **out_body, size_t *out_body_len, char *err,
                              size_t err_cap)
{
    g_net_mock.calls++;
    snprintf(g_net_mock.last_url, sizeof(g_net_mock.last_url), "%s", url ? url : "");
    g_net_mock.saw_accept = 0;
    g_net_mock.saw_referer = 0;
    g_net_mock.saw_github_version = 0;
    for (size_t i = 0; i < header_count; ++i) {
        if (!header_names[i] || !header_values[i]) continue;
        if (strcmp(header_names[i], "Accept") == 0) g_net_mock.saw_accept = 1;
        if (strcmp(header_names[i], "Referer") == 0) g_net_mock.saw_referer = 1;
        if (strcmp(header_names[i], "X-GitHub-Api-Version") == 0) g_net_mock.saw_github_version = 1;
    }
    if (g_net_mock.fail) {
        ncm_set_error(err, err_cap, "%s", g_net_mock.err);
        return -1;
    }
    if (out_status) *out_status = g_net_mock.status;
    if (out_body) {
        size_t len = strlen(g_net_mock.body);
        char *copy = (char *)malloc(len + 1);
        if (!copy) {
            ncm_set_error(err, err_cap, "内存不足");
            return -1;
        }
        memcpy(copy, g_net_mock.body, len + 1);
        *out_body = copy;
        if (out_body_len) *out_body_len = len;
    }
    return 0;
}

static void net_mock_reset(void)
{
    memset(&g_net_mock, 0, sizeof(g_net_mock));
    g_net_mock.status = 200;
    ncm_http_set_handler(net_mock_transport);
}

static void net_mock_reply(int status, const char *body)
{
    g_net_mock.calls = 0;
    g_net_mock.status = status;
    g_net_mock.fail = 0;
    snprintf(g_net_mock.body, sizeof(g_net_mock.body), "%s", body ? body : "");
    g_net_mock.last_url[0] = 0;
}

static void net_mock_failure(const char *message)
{
    g_net_mock.calls = 0;
    g_net_mock.fail = 1;
    snprintf(g_net_mock.err, sizeof(g_net_mock.err), "%s", message ? message : "");
    g_net_mock.last_url[0] = 0;
}

/* ---------------- 歌词测试 ---------------- */

static void test_lyrics(void)
{
    uint64_t ms = 0;
    CHECK(ncm_lyrics_parse_timestamp("00:07.351", &ms) && ms == 7351);
    CHECK(ncm_lyrics_parse_timestamp("01:02:5", &ms) && ms == 62500);
    CHECK(ncm_lyrics_parse_timestamp("1:05", &ms) && ms == 65000);
    CHECK(!ncm_lyrics_parse_timestamp("00:60.000", &ms));
    CHECK(!ncm_lyrics_parse_timestamp("00:7.000", &ms));
    CHECK(!ncm_lyrics_parse_timestamp("00:07.1234", &ms));
    CHECK(!ncm_lyrics_parse_timestamp("1000:00", &ms));

    /* 信用行 + offset + 时间轴合并 */
    ncm_lyrics l;
    ncm_lyrics_init(&l);
    CHECK(l.state == NCM_LYRICS_UNAVAILABLE);
    free(l.original);
    free(l.translated);
    free(l.romanized);
    l.state = NCM_LYRICS_AVAILABLE;
    l.original = ncm_strdup(
        "{\"t\":1000,\"c\":[{\"tx\":\"作词: \"},{\"tx\":\"无\"}]}\n[offset:500]\n[00:07.351]hello\n"
        "[00:08.00][00:09.500]repeat\nplain line\n");
    l.translated = ncm_strdup("");
    l.romanized = ncm_strdup("");
    char *out = ncm_lyrics_content(&l, 0, 0);
    CHECK_STR(out, "plain line\n[00:00.500]作词: 无\n[00:06.851]hello\n[00:07.500]repeat\n[00:09.000]repeat\n");
    free(out);
    ncm_lyrics_free(&l);

    /* 译文与音译合并 */
    ncm_lyrics m;
    ncm_lyrics_init(&m);
    free(m.original);
    free(m.translated);
    free(m.romanized);
    m.state = NCM_LYRICS_AVAILABLE;
    m.original = ncm_strdup("[00:01.000]あ\n");
    m.translated = ncm_strdup("[00:01.000]啊\n");
    m.romanized = ncm_strdup("[00:01.000]a\n");
    out = ncm_lyrics_content(&m, 0, 0);
    CHECK_STR(out, "[00:01.000]あ\n");
    free(out);
    out = ncm_lyrics_content(&m, 1, 1);
    CHECK_STR(out, "[00:01.000]あ\n[00:01.000]啊\n[00:01.000]a\n");
    free(out);
    ncm_lyrics_free(&m);

    /* 非法时间戳保留为无时间行；空白本地歌词视为不可用 */
    ncm_lyrics bad;
    ncm_lyrics_init(&bad);
    free(bad.original);
    free(bad.translated);
    free(bad.romanized);
    bad.state = NCM_LYRICS_AVAILABLE;
    bad.original = ncm_strdup("[00:60.00]bad\n");
    bad.translated = ncm_strdup("");
    bad.romanized = ncm_strdup("");
    out = ncm_lyrics_content(&bad, 0, 0);
    CHECK_STR(out, "[00:60.00]bad\n");
    free(out);
    ncm_lyrics_from_local(&bad, "   \n");
    CHECK(bad.state == NCM_LYRICS_UNAVAILABLE);
    out = ncm_lyrics_content(&bad, 1, 1);
    CHECK_STR(out, "");
    free(out);
    ncm_lyrics_free(&bad);

    /* 本地 .lrc：UTF-8 与 UTF-16LE BOM */
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-lyrics-%lu", temp_root, (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t ncm_path[MAX_PATH], lrc_path[MAX_PATH];
    _snwprintf(ncm_path, MAX_PATH - 1, L"%s\\song.ncm", dir);
    _snwprintf(lrc_path, MAX_PATH - 1, L"%s\\song.lrc", dir);
    ncm_path[MAX_PATH - 1] = 0;
    lrc_path[MAX_PATH - 1] = 0;

    const char *utf8_lrc = "[00:01.000]本地歌词\n";
    write_wide_bytes(lrc_path, utf8_lrc, strlen(utf8_lrc));
    ncm_lyrics_options opt;
    memset(&opt, 0, sizeof(opt));
    opt.save_lyrics = 1;
    ncm_warnings_list warnings;
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 0, &opt, &warnings);
    CHECK_STR(out, "[00:01.000]本地歌词\n");
    CHECK(warnings.count == 0);
    free(out);
    ncm_warnings_free(&warnings);

    {
        wchar_t wide_text[] = L"[00:02.000]测试\n";
        size_t text_len = wcslen(wide_text);
        uint8_t *buf = (uint8_t *)malloc(2 + text_len * 2);
        buf[0] = 0xFF;
        buf[1] = 0xFE;
        for (size_t i = 0; i < text_len; ++i) {
            buf[2 + i * 2] = (uint8_t)(wide_text[i] & 0xFF);
            buf[2 + i * 2 + 1] = (uint8_t)((wide_text[i] >> 8) & 0xFF);
        }
        write_wide_bytes(lrc_path, buf, 2 + text_len * 2);
        free(buf);
        ncm_warnings_init(&warnings);
        out = ncm_lyrics_resolve(ncm_path, 0, &opt, &warnings);
        CHECK_STR(out, "[00:02.000]测试\n");
        CHECK(warnings.count == 0);
        free(out);
        ncm_warnings_free(&warnings);
    }

    /* 本地存在 + 请求译文 + 无歌曲 ID：保留原词并提示未提供译文 */
    write_wide_bytes(lrc_path, utf8_lrc, strlen(utf8_lrc));
    memset(&opt, 0, sizeof(opt));
    opt.embed_lyrics = 1;
    opt.translation = 1;
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 0, &opt, &warnings);
    CHECK_STR(out, "[00:01.000]本地歌词\n");
    CHECK(warnings.count == 1 && strstr(warnings.items[0], "此歌曲未提供译文") != NULL);
    free(out);
    ncm_warnings_free(&warnings);

    /* 无本地且无歌曲 ID */
    DeleteFileW(lrc_path);
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 0, &opt, &warnings);
    CHECK_STR(out, "");
    CHECK(warnings.count == 1 && strstr(warnings.items[0], "缺少歌曲 ID") != NULL);
    free(out);
    ncm_warnings_free(&warnings);
    RemoveDirectoryW(dir);

    /* 以下离线 Mock：覆盖在线歌词接口成功/纯音乐/无歌词/错误码/状态码/异常与补充译文路径 */
    net_mock_reset();
    {
        ncm_lyrics remote;
        char err[256] = {0};
        net_mock_reply(200,
                       "{\"code\":200,\"lrc\":{\"lyric\":\"[00:01.000]Mock 原词\\n[00:02.500]第二行\\n\"},"
                       "\"tlyric\":{\"lyric\":\"[00:01.000]Mock 译文\\n\"},"
                       "\"romalrc\":{\"lyric\":\"[00:01.000]Mock roman\\n\"}}");
        int rc = ncm_lyrics_fetch_remote(1901371647ull, &remote, err, sizeof(err));
        CHECK(rc == 0);
        CHECK(g_net_mock.calls == 1);
        CHECK(strstr(g_net_mock.last_url, "music.163.com/api/song/lyric?id=1901371647") != NULL);
        CHECK(strstr(g_net_mock.last_url, "lv=-1") != NULL &&
              strstr(g_net_mock.last_url, "kv=-1") != NULL &&
              strstr(g_net_mock.last_url, "tv=-1") != NULL &&
              strstr(g_net_mock.last_url, "rv=-1") != NULL);
        CHECK(g_net_mock.saw_accept == 1 && g_net_mock.saw_referer == 1);
        CHECK(remote.state == NCM_LYRICS_AVAILABLE);
        CHECK_STR(remote.original, "[00:01.000]Mock 原词\n[00:02.500]第二行\n");
        CHECK_STR(remote.translated, "[00:01.000]Mock 译文\n");
        CHECK_STR(remote.romanized, "[00:01.000]Mock roman\n");
        char *merged = ncm_lyrics_content(&remote, 1, 1);
        CHECK_STR(merged,
                  "[00:01.000]Mock 原词\n[00:01.000]Mock 译文\n[00:01.000]Mock roman\n[00:02.500]第二行\n");
        free(merged);
        ncm_lyrics_free(&remote);
    }
    {
        ncm_lyrics remote;
        char err[256] = {0};
        net_mock_reply(200, "{\"code\":200,\"nolyric\":true,\"lrc\":{\"lyric\":\"\"}}");
        CHECK(ncm_lyrics_fetch_remote(42, &remote, err, sizeof(err)) == 0);
        CHECK(remote.state == NCM_LYRICS_INSTRUMENTAL);
        ncm_lyrics_free(&remote);
    }
    {
        ncm_lyrics remote;
        char err[256] = {0};
        net_mock_reply(200, "{\"code\":200,\"lrc\":{\"lyric\":\"   \\n\"}}");
        CHECK(ncm_lyrics_fetch_remote(43, &remote, err, sizeof(err)) == 0);
        CHECK(remote.state == NCM_LYRICS_UNAVAILABLE);
        ncm_lyrics_free(&remote);
    }
    {
        ncm_lyrics remote;
        char err[256] = {0};
        net_mock_reply(200, "{\"code\":404}");
        CHECK(ncm_lyrics_fetch_remote(44, &remote, err, sizeof(err)) != 0);
        CHECK(strstr(err, "错误码 404") != NULL);
        net_mock_reply(500, "oops");
        err[0] = 0;
        CHECK(ncm_lyrics_fetch_remote(44, &remote, err, sizeof(err)) != 0);
        CHECK(strstr(err, "歌词接口返回状态 500") != NULL);
        net_mock_reply(200, "not-json");
        err[0] = 0;
        CHECK(ncm_lyrics_fetch_remote(44, &remote, err, sizeof(err)) != 0);
        CHECK(strstr(err, "格式异常") != NULL);
        net_mock_failure("请求超时，请检查网络后重试");
        err[0] = 0;
        CHECK(ncm_lyrics_fetch_remote(44, &remote, err, sizeof(err)) != 0);
        CHECK(strstr(err, "请求超时") != NULL);
        CHECK(g_net_mock.calls == 1);
    }
    /* resolve：本地缺失（临时目录已删除同名 .lrc）→ 在线获取 */
    memset(&opt, 0, sizeof(opt));
    opt.save_lyrics = 1;
    net_mock_reply(200, "{\"code\":200,\"lrc\":{\"lyric\":\"[00:00.000]在线词\\n\"}}");
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 987654, &opt, &warnings);
    CHECK_STR(out, "[00:00.000]在线词\n");
    CHECK(warnings.count == 0);
    CHECK(g_net_mock.calls == 1 && strstr(g_net_mock.last_url, "id=987654") != NULL);
    free(out);
    ncm_warnings_free(&warnings);

    /* resolve：本地缺失 + 纯音乐 → 警告纯音乐 */
    net_mock_reply(200, "{\"code\":200,\"nolyric\":true}");
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 987654, &opt, &warnings);
    CHECK_STR(out, "");
    CHECK(warnings.count == 1 && strstr(warnings.items[0], "纯音乐，无歌词") != NULL);
    free(out);
    ncm_warnings_free(&warnings);

    /* resolve：本地缺失 + 接口失败 → 警告获取失败并透传原因 */
    net_mock_failure("请求超时，请检查网络后重试");
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 987654, &opt, &warnings);
    CHECK_STR(out, "");
    CHECK(warnings.count == 1 && strstr(warnings.items[0], "歌词获取失败") != NULL &&
          strstr(warnings.items[0], "请求超时") != NULL);
    free(out);
    ncm_warnings_free(&warnings);

    /* resolve：本地存在 + 请求译文 → 在线补充译文并与本地原词合并 */
    CreateDirectoryW(dir, NULL);
    write_wide_bytes(lrc_path, utf8_lrc, strlen(utf8_lrc));
    memset(&opt, 0, sizeof(opt));
    opt.embed_lyrics = 1;
    opt.translation = 1;
    net_mock_reply(200,
                   "{\"code\":200,\"lrc\":{\"lyric\":\"[00:01.000]本地歌词\\n\"},"
                   "\"tlyric\":{\"lyric\":\"[00:01.000]在线翻译\\n\"}}");
    ncm_warnings_init(&warnings);
    out = ncm_lyrics_resolve(ncm_path, 987654, &opt, &warnings);
    CHECK_STR(out, "[00:01.000]本地歌词\n[00:01.000]在线翻译\n");
    CHECK(warnings.count == 0);
    CHECK(g_net_mock.calls == 1);
    free(out);
    ncm_warnings_free(&warnings);
    DeleteFileW(lrc_path);
    RemoveDirectoryW(dir);

    net_mock_reset();
    ncm_http_set_handler(NULL);

    /* 可选联网测试（设置环境变量 NCM_TEST_LIVE=1 时运行） */
    const char *live = getenv("NCM_TEST_LIVE");
    if (live && strcmp(live, "1") == 0) {
        ncm_lyrics remote;
        char err[256] = {0};
        int rc = ncm_lyrics_fetch_remote(1901371647ull, &remote, err, sizeof(err));
        CHECK(rc == 0);
        if (rc == 0) {
            CHECK(remote.state == NCM_LYRICS_AVAILABLE);
            CHECK(remote.original && strstr(remote.original, "都 是勇敢的") != NULL);
            char *content = ncm_lyrics_content(&remote, 0, 0);
            CHECK(content && strstr(content, "[00:22.290]都 是勇敢的") != NULL);
            free(content);
            ncm_lyrics_free(&remote);
        } else {
            printf("live fetch failed: %s\n", err);
        }
    }
}

/* ---------------- 网易云目录探测测试 ---------------- */

static void test_probe(void)
{
    /* library.dat 原始字节扫描：按出现次数降序、大小写不敏感 .ncm */
    ncm_buf bytes;
    ncm_buf_init(&bytes);
    ncm_buf_append(&bytes, "\x00\x01junk-header", 14);
    const char *first = "D:\\Windows\\Music\\CloudMusic\\VipSongsDownload\\歌曲 A - 歌手.ncm";
    const char *second = "D:\\Windows\\Music\\CloudMusic\\VipSongsDownload\\Song B.NCM";
    const char *third = "D:\\Windows\\Downloads\\Other.ncm";
    ncm_buf_append_str(&bytes, first);
    ncm_buf_append(&bytes, "\x00\x1f", 2);
    ncm_buf_append_str(&bytes, second);
    ncm_buf_append_byte(&bytes, 0);
    ncm_buf_append_str(&bytes, third);
    ncm_buf_append_byte(&bytes, 0);
    ncm_path_list list;
    ncm_probe_extract_from_bytes(bytes.data, bytes.len, &list);
    CHECK(list.count == 2);
    if (list.count == 2) {
        CHECK(wcscmp(list.items[0], L"D:\\Windows\\Music\\CloudMusic\\VipSongsDownload") == 0);
        CHECK(wcscmp(list.items[1], L"D:\\Windows\\Downloads") == 0);
    }
    ncm_path_list_free(&list);
    ncm_buf_free(&bytes);

    /* 相对路径/非盘符前缀忽略 */
    const char *noise = "noise .ncm noise C:relative.ncm more";
    ncm_probe_extract_from_bytes((const uint8_t *)noise, strlen(noise), &list);
    CHECK(list.count == 0);
    ncm_path_list_free(&list);

    /* 只保留更具体的子目录并去重 */
    ncm_path_list prune;
    ncm_path_list_init(&prune);
    prune.items = (wchar_t **)malloc(4 * sizeof(wchar_t *));
    prune.cap = 4;
    prune.items[0] = _wcsdup(L"D:\\Music\\CloudMusic");
    prune.items[1] = _wcsdup(L"D:\\Music\\CloudMusic\\VipSongsDownload");
    prune.items[2] = _wcsdup(L"E:\\Other\\VipSongsDownload");
    prune.items[3] = _wcsdup(L"D:\\Music\\CloudMusic\\VipSongsDownload");
    prune.count = 4;
    ncm_probe_prune_most_specific(&prune);
    CHECK(prune.count == 2);
    if (prune.count == 2) {
        CHECK(wcscmp(prune.items[0], L"D:\\Music\\CloudMusic\\VipSongsDownload") == 0);
        CHECK(wcscmp(prune.items[1], L"E:\\Other\\VipSongsDownload") == 0);
    }
    ncm_path_list_free(&prune);

    /* INI / JSON 配置文本提取（使用真实临时目录，因候选必须是已存在目录） */
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-probe-%lu", temp_root, (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t music_dir[MAX_PATH];
    _snwprintf(music_dir, MAX_PATH - 1, L"%s\\music_dl", dir);
    music_dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(music_dir, NULL);
    char *music_dir_utf8 = ncm_wide_to_utf8(music_dir);
    CHECK(music_dir_utf8 != NULL);
    if (music_dir_utf8) {
        /* INI：带引号的 downloadPath */
        ncm_buf ini;
        ncm_buf_init(&ini);
        ncm_buf_append_str(&ini, "[Download]\r\ndownloadPath = \"");
        ncm_buf_append_str(&ini, music_dir_utf8);
        ncm_buf_append_str(&ini, "\"\r\nother = abc\r\n");
        ncm_probe_extract_config_text(ncm_buf_cstr(&ini), &list);
        CHECK(list.count == 1);
        if (list.count == 1) CHECK(wcscmp(list.items[0], music_dir) == 0);
        ncm_path_list_free(&list);
        ncm_buf_free(&ini);

        /* JSON：downloadPath（反斜杠转义） */
        ncm_buf json;
        ncm_buf_init(&json);
        ncm_buf_append_str(&json, "{\"downloadPath\":\"");
        for (const char *p = music_dir_utf8; *p; ++p) {
            if (*p == '\\') ncm_buf_append_str(&json, "\\\\");
            else ncm_buf_append_byte(&json, (uint8_t)*p);
        }
        ncm_buf_append_str(&json, "\",\"unrelated\":\"x\"}");
        ncm_probe_extract_config_text(ncm_buf_cstr(&json), &list);
        CHECK(list.count == 1);
        if (list.count == 1) CHECK(wcscmp(list.items[0], music_dir) == 0);
        ncm_path_list_free(&list);
        ncm_buf_free(&json);

        /* JSON：cache 路径不含 cloudmusic 时忽略 */
        ncm_buf json_cache;
        ncm_buf_init(&json_cache);
        ncm_buf_append_str(&json_cache, "{\"cachePath\":\"");
        for (const char *p = music_dir_utf8; *p; ++p) {
            if (*p == '\\') ncm_buf_append_str(&json_cache, "\\\\");
            else ncm_buf_append_byte(&json_cache, (uint8_t)*p);
        }
        ncm_buf_append_str(&json_cache, "\"}");
        ncm_probe_extract_config_text(ncm_buf_cstr(&json_cache), &list);
        CHECK(list.count == 0);
        ncm_path_list_free(&list);
        ncm_buf_free(&json_cache);
        free(music_dir_utf8);
    }
    RemoveDirectoryW(music_dir);
    RemoveDirectoryW(dir);

    /* detect 可正常调用（不依赖本机是否安装网易云） */
    CHECK(ncm_probe_detect(&list) == 0);
    ncm_path_list_free(&list);
}

/* ---------------- 更新检查测试 ---------------- */

static void test_update(void)
{
    CHECK(ncm_update_is_newer("v0.1.1", "0.1.0"));
    CHECK(!ncm_update_is_newer("v0.1.0", "0.1.0"));
    CHECK(!ncm_update_is_newer("0.1.0", "0.1.0"));
    CHECK(ncm_update_is_newer("v0.2.0", "0.1.9"));
    CHECK(ncm_update_is_newer("1.0.0", "0.9.9"));
    CHECK(ncm_update_is_newer("0.1.10", "0.1.9"));
    CHECK(!ncm_update_is_newer("v0.1.0-beta", "0.1.0"));
    CHECK(ncm_update_is_newer("v1.0.0-rc1", "0.9.9"));
    CHECK(ncm_update_is_newer("0.2.4", NCM_CURRENT_VERSION));
    CHECK(!ncm_update_is_newer("0.2.0", NCM_CURRENT_VERSION));

    char buf[256];
    ncm_update_describe_http_error(404, "Not Found", buf, sizeof(buf));
    CHECK_STR(buf, "未找到发布版本或仓库不存在");
    ncm_update_describe_http_error(403, "API rate limit exceeded", buf, sizeof(buf));
    CHECK(strstr(buf, "频繁") != NULL);
    ncm_update_describe_http_error(500, "", buf, sizeof(buf));
    CHECK(strstr(buf, "500") != NULL);
    ncm_update_describe_http_error(500, "   ", buf, sizeof(buf));
    CHECK(strstr(buf, "500") != NULL);
    ncm_update_describe_http_error(
        500, "some   long\nmessage that definitely exceeds twenty eight characters limit", buf,
        sizeof(buf));
    CHECK(strstr(buf, "GitHub 错误 500：") != NULL);
    CHECK(strstr(buf, "…") != NULL);
    CHECK(strstr(buf, "definitely") == NULL);
    ncm_update_describe_http_error(500, "boom", buf, sizeof(buf));
    CHECK_STR(buf, "GitHub 错误 500：boom");

    /* 以下离线 Mock：覆盖版本检查成功/无更新/字段缺失回退/HTTP 错误/异常与传输失败 */
    net_mock_reset();
    {
        ncm_release_info info;
        char err[256] = {0};
        net_mock_reply(200, "{\"tag_name\":\"v0.2.4\",\"html_url\":\"https://github.com/Zerin-emm/NCM-OUI/releases/tag/v0.2.4\"}");
        int rc = ncm_update_check_latest(&info, err, sizeof(err));
        CHECK(rc == 0);
        CHECK(g_net_mock.calls == 1);
        CHECK_STR(g_net_mock.last_url, NCM_RELEASES_API);
        CHECK(g_net_mock.saw_accept == 1 && g_net_mock.saw_github_version == 1);
        CHECK_STR(info.tag_name, "v0.2.4");
        CHECK_STR(info.html_url, "https://github.com/Zerin-emm/NCM-OUI/releases/tag/v0.2.4");
        CHECK(info.update_available == 1);
        ncm_release_info_free(&info);

        net_mock_reply(200, "{\"tag_name\":\"v0.2.0\"}");
        err[0] = 0;
        rc = ncm_update_check_latest(&info, err, sizeof(err));
        CHECK(rc == 0 && info.update_available == 0);
        CHECK_STR(info.html_url, "https://github.com/Zerin-emm/NCM-OUI/releases/tag/v0.2.0");
        ncm_release_info_free(&info);

        net_mock_reply(200, "{\"tag_name\":\" v0.1.9 \",\"html_url\":\"   \"}");
        err[0] = 0;
        rc = ncm_update_check_latest(&info, err, sizeof(err));
        CHECK(rc == 0 && info.update_available == 0);
        CHECK_STR(info.tag_name, "v0.1.9");
        CHECK_STR(info.html_url, "https://github.com/Zerin-emm/NCM-OUI/releases/tag/v0.1.9");
        ncm_release_info_free(&info);
    }
    {
        ncm_release_info info;
        char err[256] = {0};
        net_mock_reply(404, "{\"message\":\"Not Found\"}");
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "未找到发布版本或仓库不存在");
        net_mock_reply(403, "{\"message\":\"API rate limit exceeded\"}");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "GitHub API 请求过于频繁，请稍后重试");
        net_mock_reply(500, "{\"message\":\"\"}");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "GitHub 返回错误状态 500");
        net_mock_reply(200, "not-json");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "响应数据格式异常");
        net_mock_reply(200, "{\"html_url\":\"https://example.com\"}");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "发布信息缺少版本标签");
        net_mock_reply(200, "{\"tag_name\":\"   \"}");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "发布信息缺少版本标签");
        net_mock_failure("无法连接服务器，请检查网络或代理");
        err[0] = 0;
        CHECK(ncm_update_check_latest(&info, err, sizeof(err)) != 0);
        CHECK_STR(err, "无法连接服务器，请检查网络或代理");
        CHECK(g_net_mock.calls == 1);
    }
    net_mock_reset();
    ncm_http_set_handler(NULL);

    /* 可选联网测试（设置环境变量 NCM_TEST_LIVE=1 时运行） */
    const char *live = getenv("NCM_TEST_LIVE");
    if (live && strcmp(live, "1") == 0) {
        ncm_release_info info;
        char err[256] = {0};
        int rc = ncm_update_check_latest(&info, err, sizeof(err));
        if (rc == 0) {
            CHECK(info.tag_name && info.tag_name[0]);
            CHECK(info.html_url && strstr(info.html_url, "github.com/Zerin-emm/NCM-OUI") != NULL);
            printf("live release: %s update=%d url=%s\n", info.tag_name, info.update_available,
                   info.html_url);
            ncm_release_info_free(&info);
        } else {
            printf("live update result: %s\n", err);
            CHECK(err[0] != 0);
        }
    }
}

/* ---------------- 转换与会话测试 ---------------- */

typedef struct test_progress {
    int calls;
    int last;
} test_progress;

static void test_progress_cb(int percent, void *user)
{
    test_progress *p = (test_progress *)user;
    p->calls++;
    p->last = percent;
}

static void fill_test_meta(ncm_track_meta *meta, const char *title, const char *artist)
{
    memset(meta, 0, sizeof(*meta));
    meta->song_id = 123;
    meta->album_id = 456;
    meta->title = ncm_strdup(title);
    meta->artist = ncm_strdup(artist);
    meta->album = ncm_strdup("测试专辑");
    meta->album_artist = ncm_strdup("");
    meta->year = ncm_strdup("2024");
    meta->cover_url = ncm_strdup("");
    meta->track = 3;
    meta->disc = 1;
    meta->duration_ms = 1500;
}

static void test_convert(void)
{
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-convert-%lu", temp_root,
               (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t out_dir[MAX_PATH];
    _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out", dir);
    out_dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(out_dir, NULL);

    ncm_buf audio = make_audio();
    ncm_buf cover = make_cover();
    ncm_buf ncm = build_ncm(audio.data, audio.len, cover.data, cover.len, 0);
    wchar_t source[MAX_PATH], lrc[MAX_PATH];
    _snwprintf(source, MAX_PATH - 1, L"%s\\song.ncm", dir);
    _snwprintf(lrc, MAX_PATH - 1, L"%s\\song.lrc", dir);
    source[MAX_PATH - 1] = 0;
    lrc[MAX_PATH - 1] = 0;
    write_file_bytes(source, ncm.data, ncm.len);
    write_wide_bytes(lrc, "[00:01.000]本地歌词\n", strlen("[00:01.000]本地歌词\n"));

    ncm_task task;
    memset(&task, 0, sizeof(task));
    task.id = 1;
    task.index = 1;
    task.source = source;
    task.input_root = dir;
    task.audio_format = "mp3";
    task.audio_size = audio.len;
    fill_test_meta(&task.metadata, "测试歌曲", "测试歌手");

    ncm_options opt;
    ncm_options_default(&opt);
    CHECK(opt.tags == 1 && opt.cover == 1 && opt.name_format == 1 && opt.conflict == 0 &&
          opt.layout == 0 && opt.source_cleanup == 0 && opt.template != NULL);
    opt.save_lyrics = 1;
    opt.export_cover = 1;

    test_progress progress;
    memset(&progress, 0, sizeof(progress));
    ncm_result result;
    char err[512] = {0};
    CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, test_progress_cb, &progress, &result,
                          err, sizeof(err)) == 0);
    if (err[0]) printf("convert error: %s\n", err);
    CHECK(result.path != NULL && result.skipped == 0 && result.audio_bytes == audio.len);
    CHECK(progress.calls > 0 && progress.last == 100);
    CHECK(result.warnings.count == 0);
    CHECK(result.format && strcmp(result.format, "mp3") == 0);
    int failed = g_failures;
    if (result.path) {
        const wchar_t *fname = result.path;
        for (const wchar_t *p = result.path; *p; ++p) {
            if (*p == L'\\' || *p == L'/') fname = p + 1;
        }
        CHECK(wcscmp(fname, L"测试歌曲-测试歌手.mp3") == 0);
        size_t len = 0;
        uint8_t *data = slurp_file(result.path, &len);
        CHECK(data != NULL && len > audio.len && memcmp(data, "ID3", 3) == 0);
        if (data) {
            /* 测试音频自带 10 字节伪造 ID3 头，写标签时按其已有标签重写，剩余负载应完整保留 */
            CHECK(bytes_suffix(data, len, audio.data + 10, audio.len - 10));
            const uint8_t *frame = NULL;
            size_t frame_len = 0;
            CHECK(id3_test_frame(data, len, "TIT2", &frame, &frame_len));
            if (frame) {
                char *text = id3_test_decode_text(frame, frame_len);
                CHECK_STR(text, "测试歌曲");
                free(text);
            }
            CHECK(id3_test_frame(data, len, "TPE1", &frame, &frame_len));
            if (frame) {
                char *text = id3_test_decode_text(frame, frame_len);
                CHECK_STR(text, "测试歌手");
                free(text);
            }
            /* 导出封面伴随文件 */
            wchar_t *cover_path = ncm_plan_companion(result.path, ".png");
            CHECK(cover_path && wide_file_equals(cover_path, cover.data, cover.len));
            /* 保存的本地歌词 */
            wchar_t *lrc_path = ncm_plan_companion(result.path, ".lrc");
            const char *expect_lrc = "[00:01.000]本地歌词\n";
            CHECK(lrc_path && wide_file_equals(lrc_path, expect_lrc, strlen(expect_lrc)));
            DeleteFileW(lrc_path);
            DeleteFileW(cover_path);
            free(lrc_path);
            free(cover_path);
            free(data);
        }
        DeleteFileW(result.path);
    }
    (void)failed;
    ncm_result_free(&result);

    /* 冲突跳过：先正常生成，再用 skip 策略应被跳过 */
    ncm_options skip;
    ncm_options_default(&skip);
    skip.conflict = 1;
    memset(&result, 0, sizeof(result));
    CHECK(ncm_convert_one(&task, &skip, out_dir, NULL, NULL, NULL, NULL, &result, err,
                          sizeof(err)) == 0);
    CHECK(result.skipped == 0);
    ncm_result_free(&result);
    memset(&result, 0, sizeof(result));
    CHECK(ncm_convert_one(&task, &skip, out_dir, NULL, NULL, NULL, NULL, &result, err,
                          sizeof(err)) == 0);
    CHECK(result.skipped == 1);
    if (result.path) DeleteFileW(result.path);
    ncm_result_free(&result);

    ncm_track_meta_free(&task.metadata);
    ncm_buf_free(&ncm);
    ncm_buf_free(&audio);
    ncm_buf_free(&cover);
    DeleteFileW(source);
    DeleteFileW(lrc);
    RemoveDirectoryW(out_dir);
    RemoveDirectoryW(dir);
}

static void test_session(void)
{
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-session-%lu", temp_root,
               (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t out_dir[MAX_PATH];
    _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out", dir);
    out_dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(out_dir, NULL);

    ncm_buf audio = make_audio();
    ncm_buf ncm = build_ncm(audio.data, audio.len, NULL, 0, 0);
    wchar_t src1[MAX_PATH], src2[MAX_PATH];
    _snwprintf(src1, MAX_PATH - 1, L"%s\\songA.ncm", dir);
    _snwprintf(src2, MAX_PATH - 1, L"%s\\songB.ncm", dir);
    src1[MAX_PATH - 1] = 0;
    src2[MAX_PATH - 1] = 0;
    write_file_bytes(src1, ncm.data, ncm.len);
    write_file_bytes(src2, ncm.data, ncm.len);

    /* 文件收集 */
    ncm_file_list files;
    const wchar_t *roots[] = {dir};
    CHECK(ncm_collect_files(roots, 1, &files) == 0);
    CHECK(files.count == 2);
    if (files.count == 2) {
        CHECK(wcsstr(files.items[0].source, L"songA.ncm") != NULL ||
              wcsstr(files.items[1].source, L"songA.ncm") != NULL);
        CHECK(files.items[0].input_root && wcslen(files.items[0].input_root) > 0);
    }
    ncm_file_list_free(&files);

    ncm_task tasks[2];
    memset(tasks, 0, sizeof(tasks));
    tasks[0].id = 11;
    tasks[0].index = 1;
    tasks[0].source = src1;
    tasks[0].input_root = dir;
    tasks[0].audio_format = "mp3";
    tasks[0].audio_size = audio.len;
    fill_test_meta(&tasks[0].metadata, "歌曲A", "歌手A");
    tasks[1].id = 22;
    tasks[1].index = 2;
    tasks[1].source = src2;
    tasks[1].input_root = dir;
    tasks[1].audio_format = "mp3";
    tasks[1].audio_size = audio.len;
    fill_test_meta(&tasks[1].metadata, "歌曲B", "歌手B");

    ncm_options opt;
    ncm_options_default(&opt);
    opt.playlist = 1;
    opt.source_cleanup = 2; /* delete */

    char err[512] = {0};
    ncm_session *session = ncm_session_start(tasks, 2, out_dir, &opt, 2, err, sizeof(err));
    CHECK(session != NULL);
    int stage_count = 0, progress_events = 0, finished_count = 0, done_states = 0;
    int removed_count = 0, batch_done = 0, after_done = 0;
    wchar_t *playlist_path = NULL;
    if (session) {
        ncm_event ev;
        for (;;) {
            memset(&ev, 0, sizeof(ev));
            int rc = ncm_session_poll(session, &ev, 5000);
            if (rc != 1) {
                if (rc == -1) after_done = 1;
                break;
            }
            switch (ev.type) {
            case NCM_EVENT_STAGE:
                stage_count++;
                break;
            case NCM_EVENT_PROGRESS:
                progress_events++;
                break;
            case NCM_EVENT_FINISHED:
                finished_count++;
                if (ev.state == NCM_ROW_DONE) done_states++;
                if (ev.source_removed) removed_count++;
                break;
            case NCM_EVENT_BATCH_DONE:
                batch_done = 1;
                CHECK(ev.warning == NULL);
                playlist_path = ev.playlist; /* 接管释放 */
                ev.playlist = NULL;
                break;
            default:
                break;
            }
            ncm_event_free(&ev);
        }
        ncm_session_destroy(session);
    }
    CHECK(stage_count == 2);
    CHECK(progress_events > 0);
    CHECK(finished_count == 2);
    CHECK(done_states == 2);
    CHECK(removed_count == 2);
    CHECK(batch_done == 1);
    CHECK(after_done == 1);
    CHECK(!wide_exists(src1) && !wide_exists(src2));
    CHECK(playlist_path != NULL);
    if (playlist_path) {
        size_t pl_len = 0;
        uint8_t *pl = slurp_file(playlist_path, &pl_len);
        CHECK(pl && bytes_contains(pl, pl_len, "#EXTM3U", 7));
        CHECK(pl && bytes_contains(pl, pl_len, "歌曲A", strlen("歌曲A")));
        CHECK(pl && bytes_contains(pl, pl_len, "歌曲B", strlen("歌曲B")));
        free(pl);
        free(playlist_path);
    }

    /* 清理输出文件 */
    {
        wchar_t path[MAX_PATH];
        _snwprintf(path, MAX_PATH - 1, L"%s\\歌曲A-歌手A.mp3", out_dir);
        DeleteFileW(path);
        _snwprintf(path, MAX_PATH - 1, L"%s\\歌曲B-歌手B.mp3", out_dir);
        DeleteFileW(path);
        _snwprintf(path, MAX_PATH - 1, L"%s\\本地转换.m3u8", out_dir);
        DeleteFileW(path);
    }
    ncm_track_meta_free(&tasks[0].metadata);
    ncm_track_meta_free(&tasks[1].metadata);
    ncm_buf_free(&ncm);
    ncm_buf_free(&audio);
    RemoveDirectoryW(out_dir);
    RemoveDirectoryW(dir);
}

/* ---------------- 在线封面获取测试（按 URL 路由的 Mock） ---------------- */

typedef struct cover_route {
    const char *fragment;
    int status;
    const uint8_t *data;
    size_t len;
} cover_route;

static const cover_route *g_cover_routes;
static size_t g_cover_route_count;
static int g_cover_mock_calls;
static char g_cover_mock_urls[8][512];
static int g_cover_mock_saw_referer;

static int cover_mock_transport(const char *url, const char *const *header_names,
                                const char *const *header_values, size_t header_count,
                                int *out_status, char **out_body, size_t *out_body_len, char *err,
                                size_t err_cap)
{
    g_cover_mock_saw_referer = 0;
    for (size_t i = 0; i < header_count; ++i) {
        if (header_names[i] && header_values[i] && strcmp(header_names[i], "Referer") == 0) {
            g_cover_mock_saw_referer = 1;
        }
    }
    if (g_cover_mock_calls < 8) {
        snprintf(g_cover_mock_urls[g_cover_mock_calls], sizeof(g_cover_mock_urls[0]), "%s",
                 url ? url : "");
    }
    g_cover_mock_calls++;
    const char *target = url ? url : "";
    for (size_t i = 0; i < g_cover_route_count; ++i) {
        if (strstr(target, g_cover_routes[i].fragment) == NULL) continue;
        const cover_route *r = &g_cover_routes[i];
        if (out_status) *out_status = r->status;
        if (out_body) {
            char *body = (char *)malloc(r->len + 1);
            if (!body) {
                ncm_set_error(err, err_cap, "内存不足");
                return -1;
            }
            if (r->len) memcpy(body, r->data, r->len);
            body[r->len] = 0;
            *out_body = body;
        }
        if (out_body_len) *out_body_len = r->len;
        return 0;
    }
    if (out_status) *out_status = 404;
    if (out_body) {
        const char msg[] = "{\"code\":404}";
        size_t mlen = sizeof(msg) - 1;
        char *body = (char *)malloc(mlen + 1);
        if (!body) {
            ncm_set_error(err, err_cap, "内存不足");
            return -1;
        }
        memcpy(body, msg, mlen + 1);
        *out_body = body;
    }
    if (out_body_len) *out_body_len = 11;
    return 0;
}

static void cover_mock_set(const cover_route *routes, size_t count)
{
    g_cover_routes = routes;
    g_cover_route_count = count;
    g_cover_mock_calls = 0;
    g_cover_mock_saw_referer = 0;
    memset(g_cover_mock_urls, 0, sizeof(g_cover_mock_urls));
    ncm_http_set_handler(cover_mock_transport);
}

static void test_online_cover(void)
{
    static const uint8_t jpeg_cover[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F',
                                         0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    ncm_buf png_buf = make_cover();
    const uint8_t *png_cover = png_buf.data;
    size_t png_len = png_buf.len;

    /* 1) 直接调用：albumPic 为 http://，应升级为 https 并成功下载（JPEG） */
    {
        const cover_route routes[] = {
            {"p1.music.126.net/album.jpg", 200, jpeg_cover, sizeof(jpeg_cover)},
        };
        cover_mock_set(routes, 1);
        uint8_t *data = NULL;
        size_t len = 0;
        char fmt[16] = {0};
        char err[256] = {0};
        CHECK(ncm_cover_fetch_online("http://p1.music.126.net/album.jpg", 0, &data, &len, fmt,
                                     sizeof(fmt), err, sizeof(err)) == 0);
        CHECK(data && len == sizeof(jpeg_cover) && memcmp(data, jpeg_cover, len) == 0);
        CHECK_STR(fmt, "jpeg");
        CHECK(g_cover_mock_calls == 1 &&
              strcmp(g_cover_mock_urls[0], "https://p1.music.126.net/album.jpg") == 0);
        CHECK(g_cover_mock_saw_referer == 1);
        free(data);
    }

    /* 2) 直接调用：albumPic 下载失败 → 回退网易云公开详情接口 → 下载成功（PNG） */
    {
        const char *detail_json =
            "{\"code\":200,\"songs\":[{\"album\":{\"picUrl\":\"http://p2.music.126.net/detail.png\"}}]}";
        const cover_route routes[] = {
            {"music.163.com/api/song/detail?id=123&ids=[123]", 200,
             (const uint8_t *)detail_json, strlen(detail_json)},
            {"p1.music.126.net/broken.jpg", 404, (const uint8_t *)"{}", 2},
            {"p2.music.126.net/detail.png", 200, png_cover, png_len},
        };
        cover_mock_set(routes, 3);
        uint8_t *data = NULL;
        size_t len = 0;
        char fmt[16] = {0};
        char err[256] = {0};
        CHECK(ncm_cover_fetch_online("http://p1.music.126.net/broken.jpg", 123, &data, &len, fmt,
                                     sizeof(fmt), err, sizeof(err)) == 0);
        CHECK(data && len == png_len && memcmp(data, png_cover, png_len) == 0);
        CHECK_STR(fmt, "png");
        CHECK(g_cover_mock_calls == 3);
        if (g_cover_mock_calls == 3) {
            CHECK_STR(g_cover_mock_urls[0], "https://p1.music.126.net/broken.jpg");
            CHECK(strstr(g_cover_mock_urls[1], "music.163.com/api/song/detail") != NULL);
            CHECK(strstr(g_cover_mock_urls[2], "p2.music.126.net/detail.png") != NULL);
        }
        free(data);
    }

    /* 3) 直接调用：albumPic 与详情接口均失败 → 返回 -1 并合并原因 */
    {
        const char *detail_json = "{\"code\":200,\"songs\":[]}";
        const cover_route routes[] = {
            {"p1.music.126.net/none.jpg", 404, (const uint8_t *)"{}", 2},
            {"music.163.com/api/song/detail", 200, (const uint8_t *)detail_json,
             strlen(detail_json)},
        };
        cover_mock_set(routes, 2);
        uint8_t *data = NULL;
        size_t len = 0;
        char fmt[16] = {0};
        char err[256] = {0};
        CHECK(ncm_cover_fetch_online("http://p1.music.126.net/none.jpg", 123, &data, &len, fmt,
                                     sizeof(fmt), err, sizeof(err)) != 0);
        CHECK(data == NULL && len == 0);
        CHECK(strstr(err, "返回状态 404") != NULL && strstr(err, "未返回封面地址") != NULL);
    }

    /* 公共临时目录与样本 */
    wchar_t dir[MAX_PATH];
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    _snwprintf(dir, MAX_PATH - 1, L"%sncm-oui-online-%lu", temp_root,
               (unsigned long)GetCurrentProcessId());
    dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(dir, NULL);
    wchar_t source[MAX_PATH];
    _snwprintf(source, MAX_PATH - 1, L"%s\\online.ncm", dir);
    source[MAX_PATH - 1] = 0;

    ncm_buf audio = make_audio();
    const char *online_json =
        "{\"musicName\":\"在线歌\",\"artist\":[[\"在线歌手\",1]],\"album\":\"在线专辑\","
        "\"format\":\"mp3\",\"musicId\":\"123\",\"albumId\":\"456\",\"duration\":1000,"
        "\"albumPic\":\"http://p1.music.126.net/album.jpg\"}";
    ncm_buf ncm_no_cover =
        build_ncm_json(audio.data, audio.len, NULL, 0, 0, online_json);
    ncm_buf ncm_inline = build_ncm_json(audio.data, audio.len, png_cover, png_len, 0,
                                        online_json);

    /* 4) ncm_task_fill_meta 应从元数据 albumPic 提取 cover_url */
    write_file_bytes(source, ncm_no_cover.data, ncm_no_cover.len);
    {
        ncm_track_meta filled;
        char *fmt_holder = NULL;
        unsigned long long size_holder = 0;
        char ferr[256] = {0};
        CHECK(ncm_task_fill_meta(source, &fmt_holder, &size_holder, &filled, ferr,
                                 sizeof(ferr)) == 0);
        CHECK_STR(filled.cover_url, "http://p1.music.126.net/album.jpg");
        CHECK(filled.song_id == 123);
        free(fmt_holder);
        ncm_track_meta_free(&filled);
    }

    /* 5) 转换：无内嵌封面 + albumPic 成功 → 封面内嵌，无警告 */
    wchar_t out_dir[MAX_PATH];
    {
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_a", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        const cover_route routes[] = {
            {"p1.music.126.net/album.jpg", 200, jpeg_cover, sizeof(jpeg_cover)},
        };
        cover_mock_set(routes, 1);
        ncm_task task;
        memset(&task, 0, sizeof(task));
        task.id = 1;
        task.index = 1;
        task.source = source;
        task.input_root = dir;
        task.audio_format = "mp3";
        task.audio_size = audio.len;
        fill_test_meta(&task.metadata, "在线歌", "在线歌手");
        free(task.metadata.cover_url);
        task.metadata.cover_url = ncm_strdup("http://p1.music.126.net/album.jpg");
        ncm_options opt;
        ncm_options_default(&opt);
        ncm_result result;
        char err[512] = {0};
        CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, NULL, NULL, &result, err,
                              sizeof(err)) == 0);
        CHECK(result.warnings.count == 0);
        CHECK(g_cover_mock_calls == 1);
        if (result.path) {
            size_t out_len = 0;
            uint8_t *out_data = slurp_file(result.path, &out_len);
            CHECK(out_data && bytes_contains(out_data, out_len, jpeg_cover, sizeof(jpeg_cover)));
            free(out_data);
            DeleteFileW(result.path);
        }
        ncm_result_free(&result);
        ncm_track_meta_free(&task.metadata);
        RemoveDirectoryW(out_dir);
    }

    /* 6) 转换：无内嵌封面 + 联网失败 → 转换成功并追加 WARN 警告，不再产生封面 */
    {
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_b", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        cover_mock_set(NULL, 0);
        ncm_task task;
        memset(&task, 0, sizeof(task));
        task.id = 1;
        task.index = 1;
        task.source = source;
        task.input_root = dir;
        task.audio_format = "mp3";
        task.audio_size = audio.len;
        fill_test_meta(&task.metadata, "在线歌", "在线歌手");
        free(task.metadata.cover_url);
        task.metadata.cover_url = ncm_strdup("http://p1.music.126.net/album.jpg");
        ncm_options opt;
        ncm_options_default(&opt);
        ncm_result result;
        char err[512] = {0};
        CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, NULL, NULL, &result, err,
                              sizeof(err)) == 0);
        CHECK(result.warnings.count == 1 &&
              strstr(result.warnings.items[0], "在线封面获取失败") != NULL);
        CHECK(g_cover_mock_calls == 2);
        if (result.path) DeleteFileW(result.path);
        ncm_result_free(&result);
        ncm_track_meta_free(&task.metadata);
        RemoveDirectoryW(out_dir);
    }

    /* 7) 转换：--no-cover（不内嵌）+ 导出独立封面 → 仍联网获取并导出同目录同名图片，音频不内嵌 */
    {
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_c", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        const cover_route routes[] = {
            {"p1.music.126.net/album.jpg", 200, jpeg_cover, sizeof(jpeg_cover)},
        };
        cover_mock_set(routes, 1);
        ncm_task task;
        memset(&task, 0, sizeof(task));
        task.id = 1;
        task.index = 1;
        task.source = source;
        task.input_root = dir;
        task.audio_format = "mp3";
        task.audio_size = audio.len;
        fill_test_meta(&task.metadata, "在线歌", "在线歌手");
        free(task.metadata.cover_url);
        task.metadata.cover_url = ncm_strdup("http://p1.music.126.net/album.jpg");
        ncm_options opt;
        ncm_options_default(&opt);
        opt.cover = 0;
        opt.export_cover = 1;
        ncm_result result;
        char err[512] = {0};
        CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, NULL, NULL, &result, err,
                              sizeof(err)) == 0);
        CHECK(result.warnings.count == 0 && g_cover_mock_calls == 1);
        if (result.path) {
            size_t out_len = 0;
            uint8_t *out_data = slurp_file(result.path, &out_len);
            CHECK(out_data && !bytes_contains(out_data, out_len, jpeg_cover, sizeof(jpeg_cover)));
            free(out_data);
            wchar_t *cover_path = ncm_plan_companion(result.path, ".jpg");
            CHECK(cover_path && wide_file_equals(cover_path, jpeg_cover, sizeof(jpeg_cover)));
            if (cover_path) DeleteFileW(cover_path);
            free(cover_path);
            DeleteFileW(result.path);
        }
        ncm_result_free(&result);
        ncm_track_meta_free(&task.metadata);
        RemoveDirectoryW(out_dir);
    }

    /* 8) 转换：--no-cover 且不导出独立封面 → 不需要封面，不触发联网 */
    {
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_d", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        cover_mock_set(NULL, 0);
        ncm_task task;
        memset(&task, 0, sizeof(task));
        task.id = 1;
        task.index = 1;
        task.source = source;
        task.input_root = dir;
        task.audio_format = "mp3";
        task.audio_size = audio.len;
        fill_test_meta(&task.metadata, "在线歌", "在线歌手");
        free(task.metadata.cover_url);
        task.metadata.cover_url = ncm_strdup("http://p1.music.126.net/album.jpg");
        ncm_options opt;
        ncm_options_default(&opt);
        opt.cover = 0;
        opt.export_cover = 0;
        ncm_result result;
        char err[512] = {0};
        CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, NULL, NULL, &result, err,
                              sizeof(err)) == 0);
        CHECK(result.warnings.count == 0 && g_cover_mock_calls == 0);
        if (result.path) DeleteFileW(result.path);
        ncm_result_free(&result);
        ncm_track_meta_free(&task.metadata);
        RemoveDirectoryW(out_dir);
    }

    /* 9) 转换：有内嵌封面时不联网，直接使用内嵌封面 */
    {
        write_file_bytes(source, ncm_inline.data, ncm_inline.len);
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_e", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        cover_mock_set(NULL, 0);
        ncm_task task;
        memset(&task, 0, sizeof(task));
        task.id = 1;
        task.index = 1;
        task.source = source;
        task.input_root = dir;
        task.audio_format = "mp3";
        task.audio_size = audio.len;
        fill_test_meta(&task.metadata, "在线歌", "在线歌手");
        ncm_options opt;
        ncm_options_default(&opt);
        ncm_result result;
        char err[512] = {0};
        CHECK(ncm_convert_one(&task, &opt, out_dir, NULL, NULL, NULL, NULL, &result, err,
                              sizeof(err)) == 0);
        CHECK(result.warnings.count == 0 && g_cover_mock_calls == 0);
        if (result.path) DeleteFileW(result.path);
        ncm_result_free(&result);
        ncm_track_meta_free(&task.metadata);
        RemoveDirectoryW(out_dir);
    }

    /* 10) 独立导出封面：必须指定输出目录，否则报错 */
    {
        ncm_options opt;
        ncm_options_default(&opt);
        wchar_t *path = NULL;
        char err[256] = {0};
        CHECK(ncm_export_cover_only(source, NULL, &opt, NULL, 1, dir, &path, err,
                                    sizeof(err)) != 0);
        CHECK(strstr(err, "必须指定封面输出目录") != NULL);
        err[0] = 0;
        path = NULL;
        CHECK(ncm_export_cover_only(source, NULL, &opt, L"", 1, dir, &path, err,
                                    sizeof(err)) != 0);
        CHECK(strstr(err, "必须指定封面输出目录") != NULL);
    }

    /* 11) 独立导出封面：有内嵌封面时直接导出（不联网） */
    {
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_f", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        cover_mock_set(NULL, 0);
        ncm_options opt;
        ncm_options_default(&opt);
        wchar_t *path = NULL;
        char err[256] = {0};
        CHECK(ncm_export_cover_only(source, NULL, &opt, out_dir, 1, dir, &path, err,
                                    sizeof(err)) == 0);
        CHECK(path && wide_file_equals(path, png_cover, png_len));
        CHECK(g_cover_mock_calls == 0);
        if (path) DeleteFileW(path);
        free(path);
        RemoveDirectoryW(out_dir);
    }

    /* 12) 独立导出封面：无内嵌封面 → 自动联网获取并导出；失败返回错误 */
    {
        write_file_bytes(source, ncm_no_cover.data, ncm_no_cover.len);
        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_g", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        const cover_route routes[] = {
            {"p1.music.126.net/album.jpg", 200, jpeg_cover, sizeof(jpeg_cover)},
        };
        cover_mock_set(routes, 1);
        ncm_options opt;
        ncm_options_default(&opt);
        wchar_t *path = NULL;
        char err[256] = {0};
        CHECK(ncm_export_cover_only(source, NULL, &opt, out_dir, 1, dir, &path, err,
                                    sizeof(err)) == 0);
        CHECK(path && wide_file_equals(path, jpeg_cover, sizeof(jpeg_cover)));
        CHECK(g_cover_mock_calls == 1);
        if (path) DeleteFileW(path);
        free(path);
        RemoveDirectoryW(out_dir);

        _snwprintf(out_dir, MAX_PATH - 1, L"%s\\out_h", dir);
        out_dir[MAX_PATH - 1] = 0;
        CreateDirectoryW(out_dir, NULL);
        cover_mock_set(NULL, 0);
        path = NULL;
        err[0] = 0;
        CHECK(ncm_export_cover_only(source, NULL, &opt, out_dir, 1, dir, &path, err,
                                    sizeof(err)) != 0);
        CHECK(path == NULL && strstr(err, "在线封面获取失败") != NULL);
        RemoveDirectoryW(out_dir);
    }

    ncm_http_set_handler(NULL);
    ncm_buf_free(&ncm_no_cover);
    ncm_buf_free(&ncm_inline);
    ncm_buf_free(&audio);
    ncm_buf_free(&png_buf);
    DeleteFileW(source);
    RemoveDirectoryW(dir);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("[test] crypto\n");
    test_crypto();
    printf("[test] json\n");
    test_json();
    printf("[test] ncm\n");
    test_ncm();
    printf("[test] tag\n");
    test_tag();
    printf("[test] plan\n");
    test_plan();
    printf("[test] lyrics\n");
    test_lyrics();
    printf("[test] probe\n");
    test_probe();
    printf("[test] update\n");
    test_update();
    printf("[test] convert\n");
    test_convert();
    printf("[test] session\n");
    test_session();
    printf("[test] online cover\n");
    test_online_cover();
    printf("core tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
