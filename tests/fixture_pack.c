/* 测试样本打包工具：把合法音频（FLAC/WAV/MP3）按经典 CTENFDAM NCM 容器格式封装，
 * 用于补齐 FLAC/WAV 多格式样本（非产品工具，仅测试用途）。
 * 用法：ncm_fixture_pack <out.ncm> <audio-file> <meta-json-file> [cover-file]
 *   meta-json-file 为 UTF-8 的网易云元数据 JSON（musicName/artist/album/format/...）。
 *
 * 容器构成对齐本地真实 NCM 样本统计结果：
 *  - 固定标识 + marker 01 70；key 区密文 128 字节（明文 "neteasecloudmusic" + 97 字节字母数字流密钥）；
 *  - CRC 字段为 CRC32（IEEE）覆盖从文件开头到 CRC 字段之前的所有字节；
 *  - 封面版本 1，封面帧长度 = 封面长度（无额外填充），封面为明文图片；
 *  - 若输入为 FLAC 且缺少 SEEKTABLE，则在 STREAMINFO 后插入占位 SEEKTABLE（块序 0,3,4,1）。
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
/* 真实样本流密钥长度分布 94-99，取 97 字节使得 key 明文 114 字节、密文 128 字节 */
enum { STREAM_KEY_LEN = 97, SEEKPOINT_COUNT = 32 };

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

/* 标准 CRC32（IEEE 802.3，多边形 0xEDB88320） */
static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

/* 按种子确定性派生 ASCII 字母数字流密钥（真实样本的流密钥为随机字母数字串） */
static void build_stream_key(const char *seed, size_t seed_len, uint8_t *out, size_t out_len)
{
    static const char ALNUM[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    uint64_t state = 1469598103934665603ull;
    for (size_t i = 0; i < seed_len; ++i) {
        state ^= (uint8_t)seed[i];
        state *= 1099511628211ull;
    }
    for (size_t i = 0; i < out_len; ++i) {
        state ^= state >> 33;
        state *= 0xff51afd7ed558ccdull;
        state ^= state >> 29;
        out[i] = (uint8_t)ALNUM[state % (sizeof(ALNUM) - 1)];
    }
}

/* 在 FLAC 的 STREAMINFO 之后插入占位 SEEKTABLE（type 3），使块序与真实 NCM 内 FLAC 一致。
 * 返回 1 已写入 out；0 无需处理（非 FLAC 或已有 SEEKTABLE）；-1 结构异常。 */
static int flac_add_seektable(const uint8_t *in, size_t len, ncm_buf *out)
{
    if (len < 4 || memcmp(in, "fLaC", 4) != 0) return 0;
    size_t pos = 4;
    size_t insert_pos = len;
    int streaminfo_last = 0;
    int parsed_streaminfo = 0;
    int has_seektable = 0;
    while (pos + 4 <= len) {
        uint8_t header = in[pos];
        int type = header & 0x7F;
        int last = (header & 0x80) != 0;
        size_t block_len =
            ((size_t)in[pos + 1] << 16) | ((size_t)in[pos + 2] << 8) | (size_t)in[pos + 3];
        if (pos + 4 + block_len > len) return -1;
        if (pos == 4) {
            insert_pos = pos + 4 + block_len;
            streaminfo_last = last;
            parsed_streaminfo = 1;
        } else if (type == 3) {
            has_seektable = 1;
        }
        pos += 4 + block_len;
        if (last) break;
    }
    if (!parsed_streaminfo || has_seektable) return 0;
    if (insert_pos < 8) return -1;

    uint8_t table[SEEKPOINT_COUNT * 18];
    memset(table, 0, sizeof(table));
    for (size_t i = 0; i < SEEKPOINT_COUNT; ++i) {
        /* placeholder seekpoint：sample number = 0xFFFFFFFFFFFFFFFF，其余为 0 */
        memset(table + i * 18, 0xFF, 8);
    }
    ncm_buf_append(out, in, 4);
    ncm_buf_append_byte(out, (uint8_t)(in[4] & 0x7F)); /* 清除 STREAMINFO 的 last 位 */
    ncm_buf_append(out, in + 5, insert_pos - 5);
    ncm_buf_append_byte(out, (uint8_t)(0x03 | (streaminfo_last ? 0x80 : 0)));
    ncm_buf_append_byte(out, (uint8_t)((sizeof(table) >> 16) & 0xFF));
    ncm_buf_append_byte(out, (uint8_t)((sizeof(table) >> 8) & 0xFF));
    ncm_buf_append_byte(out, (uint8_t)(sizeof(table) & 0xFF));
    ncm_buf_append(out, table, sizeof(table));
    ncm_buf_append(out, in + insert_pos, len - insert_pos);
    return 1;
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

    ncm_buf flac_prepared;
    ncm_buf_init(&flac_prepared);
    const uint8_t *audio_data = audio;
    size_t audio_data_len = audio_len;
    {
        int seek_rc = flac_add_seektable(audio, audio_len, &flac_prepared);
        if (seek_rc < 0) {
            fwprintf(stderr, L"FLAC 元数据块结构异常：%ls\n", audio_path);
            ncm_buf_free(&flac_prepared);
            free(cover);
            free(json);
            free(audio);
            return 1;
        }
        if (seek_rc > 0) {
            audio_data = flac_prepared.data;
            audio_data_len = flac_prepared.len;
        }
    }

    uint8_t stream_key[STREAM_KEY_LEN];
    build_stream_key((const char *)json, json_len, stream_key, sizeof(stream_key));

    int rc = 1;
    ncm_buf key_block, meta_plain, meta_cipher, meta_block, b64, out;
    ncm_buf_init(&key_block);
    ncm_buf_init(&meta_plain);
    ncm_buf_init(&meta_cipher);
    ncm_buf_init(&meta_block);
    ncm_buf_init(&b64);
    ncm_buf_init(&out);

    /* 密钥区：AES-ECB-PKCS7("neteasecloudmusic" + 流密钥) 后整体 XOR 0x64 */
    {
        ncm_buf plain;
        ncm_buf_init(&plain);
        ncm_buf_append_str(&plain, KEY_PREFIX);
        ncm_buf_append(&plain, stream_key, sizeof(stream_key));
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
    uint32_t frame_size = cover_size; /* 真实样本封面帧无额外填充 */

    ncm_buf_append(&out, MAGIC, 8);
    ncm_buf_append_byte(&out, 0x01);
    ncm_buf_append_byte(&out, 0x70);
    append_le32(&out, (uint32_t)key_block.len);
    ncm_buf_append(&out, key_block.data, key_block.len);
    append_le32(&out, (uint32_t)meta_block.len);
    ncm_buf_append(&out, meta_block.data, meta_block.len);
    /* CRC32 覆盖文件开头到 CRC 字段之前的全部字节 */
    {
        uint32_t crc = crc32_update(0xFFFFFFFFu, out.data, out.len) ^ 0xFFFFFFFFu;
        append_le32(&out, crc);
    }
    ncm_buf_append_byte(&out, 0x01); /* 封面版本 */
    append_le32(&out, frame_size);
    append_le32(&out, cover_size);
    if (cover) ncm_buf_append(&out, cover, cover_len);

    /* 音频区：明文按 256 字节周期密钥流加密 */
    uint8_t keystream[256];
    ncm_keystream(stream_key, sizeof(stream_key), keystream);
    uint8_t *encrypted = (uint8_t *)malloc(audio_data_len);
    if (!encrypted) goto cleanup;
    memcpy(encrypted, audio_data, audio_data_len);
    ncm_keystream_apply(keystream, encrypted, audio_data_len, 0);
    if (ncm_buf_append(&out, encrypted, audio_data_len) != 0) {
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
    ncm_buf_free(&flac_prepared);
    free(cover);
    free(json);
    free(audio);
    return rc;
}
