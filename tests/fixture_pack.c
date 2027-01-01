/* 测试样本打包工具：把合法音频（FLAC/WAV/MP3）按经典 CTENFDAM NCM 容器格式封装，
 * 用于补齐 FLAC/WAV 多格式样本（非产品工具，仅测试用途）。
 * 用法：ncm_fixture_pack <out.ncm> <audio-file> <meta-json-file> [cover-file]
 *   meta-json-file 为 UTF-8 的网易云元数据 JSON（musicName/artist/album/format/...）。
 */

#include "../core/crypto/ncm_crypto.h"
#include "../core/util/ncm_util.h"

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

static const uint8_t CORE_KEY[16] = {'h', 'z', 'H', 'R', 'A', 'm', 's', 'o',
                                     '5', 'k', 'I', 'n', 'b', 'a', 'x', 'W'};
static const uint8_t METADATA_KEY[16] = {'#', '1', '4', 'l', 'j', 'k', '_', '!',
                                         '\\', ']', '&', '0', 'U', '<', '\'', '('};
static const char KEY_PREFIX[] = "neteasecloudmusic";
static const char METADATA_PREFIX[] = "163 key(Don't modify):";
static const char JSON_PREFIX[] = "music:";
static const uint8_t MAGIC[8] = {'C', 'T', 'E', 'N', 'F', 'D', 'A', 'M'};
/* 固定测试流密钥（48 字节，与真实样本长度一致） */
static const char STREAM_KEY[] = "NCM-OUI-FIXTURE-KEY-0123456789abcdef01234567";
static const size_t COVER_PADDING = 1024;

static int read_file_bytes(const wchar_t *path, uint8_t **out, size_t *out_len)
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
    *out = data;
    *out_len = total;
    return 0;
}

static int write_file_bytes(const wchar_t *path, const uint8_t *data, size_t len)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    size_t done = 0;
    int ok = 1;
    while (done < len) {
        DWORD chunk = (DWORD)((len - done) > 0x40000000u ? 0x40000000u : (len - done));
        DWORD written = 0;
        if (!WriteFile(h, data + done, chunk, &written, NULL) || written != chunk) {
            ok = 0;
            break;
        }
        done += written;
    }
    CloseHandle(h);
    return ok ? 0 : -1;
}

static void append_le32(ncm_buf *out, uint32_t value)
{
    uint8_t bytes[4];
    bytes[0] = (uint8_t)(value & 0xFF);
    bytes[1] = (uint8_t)((value >> 8) & 0xFF);
    bytes[2] = (uint8_t)((value >> 16) & 0xFF);
    bytes[3] = (uint8_t)((value >> 24) & 0xFF);
    ncm_buf_append(out, bytes, 4);
}

static void xor_all(uint8_t *data, size_t len, uint8_t value)
{
    for (size_t i = 0; i < len; ++i) data[i] ^= value;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 4) {
        fputs("usage: ncm_fixture_pack <out.ncm> <audio-file> <meta-json-file> [cover-file]\n",
              stderr);
        return 2;
    }
    const wchar_t *out_path = argv[1];
    const wchar_t *audio_path = argv[2];
    const wchar_t *meta_path = argv[3];
    const wchar_t *cover_path = argc > 4 ? argv[4] : NULL;

    uint8_t *audio = NULL;
    size_t audio_len = 0;
    uint8_t *json = NULL;
    size_t json_len = 0;
    uint8_t *cover = NULL;
    size_t cover_len = 0;
    if (read_file_bytes(audio_path, &audio, &audio_len) != 0 || audio_len == 0) {
        fwprintf(stderr, L"无法读取音频：%ls\n", audio_path);
        return 1;
    }
    if (read_file_bytes(meta_path, &json, &json_len) != 0 || json_len == 0) {
        fwprintf(stderr, L"无法读取元数据 JSON：%ls\n", meta_path);
        free(audio);
        return 1;
    }
    if (cover_path && (read_file_bytes(cover_path, &cover, &cover_len) != 0 || cover_len == 0)) {
        fwprintf(stderr, L"无法读取封面：%ls\n", cover_path);
        free(audio);
        free(json);
        return 1;
    }
    /* 去掉 JSON 尾部空白/换行与可选 BOM */
    if (json_len >= 3 && json[0] == 0xEF && json[1] == 0xBB && json[2] == 0xBF) {
        memmove(json, json + 3, json_len - 3);
        json_len -= 3;
    }
    while (json_len > 0 && (json[json_len - 1] == '\r' || json[json_len - 1] == '\n' ||
                            json[json_len - 1] == ' ' || json[json_len - 1] == '\t')) {
        json_len--;
    }
    json[json_len] = 0;

    int rc = 1;
    ncm_buf key_block, meta_plain, meta_cipher, meta_block, b64, out;
    ncm_buf_init(&key_block);
    ncm_buf_init(&meta_plain);
    ncm_buf_init(&meta_cipher);
    ncm_buf_init(&meta_block);
    ncm_buf_init(&b64);
    ncm_buf_init(&out);

    /* 密钥区：AES-ECB-PKCS7("neteasecloudmusic" + stream_key) 后整体 XOR 0x64 */
    {
        ncm_buf plain;
        ncm_buf_init(&plain);
        ncm_buf_append_str(&plain, KEY_PREFIX);
        ncm_buf_append_str(&plain, STREAM_KEY);
        if (ncm_aes128_ecb_encrypt(plain.data, plain.len, CORE_KEY, &key_block) != 0) {
            ncm_buf_free(&plain);
            goto cleanup;
        }
        ncm_buf_free(&plain);
        xor_all(key_block.data, key_block.len, 0x64);
    }

    /* 元数据区：base64(AES-ECB-PKCS7("music:" + json)) 加前缀后整体 XOR 0x63 */
    ncm_buf_append_str(&meta_plain, JSON_PREFIX);
    ncm_buf_append(&meta_plain, json, json_len);
    if (ncm_aes128_ecb_encrypt(meta_plain.data, meta_plain.len, METADATA_KEY, &meta_cipher) != 0) {
        goto cleanup;
    }
    if (ncm_base64_encode(meta_cipher.data, meta_cipher.len, &b64) != 0) goto cleanup;
    ncm_buf_append_str(&meta_block, METADATA_PREFIX);
    ncm_buf_append(&meta_block, b64.data, b64.len);
    xor_all(meta_block.data, meta_block.len, 0x63);

    uint32_t cover_size = cover ? (uint32_t)cover_len : 0;
    uint32_t frame_size = cover ? (uint32_t)(cover_len + COVER_PADDING) : 0;

    ncm_buf_append(&out, MAGIC, 8);
    ncm_buf_append_byte(&out, 0x01);
    ncm_buf_append_byte(&out, 0x70);
    append_le32(&out, (uint32_t)key_block.len);
    ncm_buf_append(&out, key_block.data, key_block.len);
    append_le32(&out, (uint32_t)meta_block.len);
    ncm_buf_append(&out, meta_block.data, meta_block.len);
    append_le32(&out, 0); /* CRC 占位 */
    ncm_buf_append_byte(&out, 0x01); /* 封面版本 */
    append_le32(&out, frame_size);
    append_le32(&out, cover_size);
    if (cover) {
        ncm_buf_append(&out, cover, cover_len);
        for (size_t i = 0; i < COVER_PADDING; ++i) ncm_buf_append_byte(&out, 0);
    }

    /* 音频区：明文按 256 字节周期密钥流加密 */
    uint8_t keystream[256];
    ncm_keystream((const uint8_t *)STREAM_KEY, strlen(STREAM_KEY), keystream);
    uint8_t *encrypted = (uint8_t *)malloc(audio_len);
    if (!encrypted) goto cleanup;
    memcpy(encrypted, audio, audio_len);
    ncm_keystream_apply(keystream, encrypted, audio_len, 0);
    if (ncm_buf_append(&out, encrypted, audio_len) != 0) {
        free(encrypted);
        goto cleanup;
    }
    free(encrypted);

    if (write_file_bytes(out_path, out.data, out.len) != 0) {
        fwprintf(stderr, L"无法写入输出：%ls\n", out_path);
        goto cleanup;
    }
    rc = 0;

cleanup:
    ncm_buf_free(&out);
    ncm_buf_free(&b64);
    ncm_buf_free(&meta_block);
    ncm_buf_free(&meta_cipher);
    ncm_buf_free(&meta_plain);
    ncm_buf_free(&key_block);
    free(cover);
    free(json);
    free(audio);
    return rc;
}
