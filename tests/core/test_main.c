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

#include "../../core/crypto/ncm_crypto.h"
#include "../../core/json/ncm_json.h"
#include "../../core/ncm/ncm.h"
#include "../../core/util/ncm_util.h"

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

static ncm_buf build_ncm(const uint8_t *audio, size_t audio_len, const uint8_t *cover,
                         size_t cover_len, size_t padding)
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
    const char *json =
        "{\"musicName\":\"测试歌曲\",\"artist\":[[\"测试歌手\",1]],\"album\":\"测试专辑\","
        "\"format\":\"mp3\",\"musicId\":\"123\",\"albumId\":\"456\",\"trackNumber\":3,"
        "\"discNumber\":1,\"duration\":1000}";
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

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("[test] crypto\n");
    test_crypto();
    printf("[test] json\n");
    test_json();
    printf("[test] ncm\n");
    test_ncm();
    printf("core tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
