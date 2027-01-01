#include "ncm_crypto.h"

#include <string.h>

/* ---------------- AES-128 ---------------- */

/* 标准 AES S 盒 / 逆 S 盒常量表。
 * 原实现每个 16 字节块都重新计算 GF(2^8) 逆元生成整张 S 盒，单次 inspect 约 1.6ms；
 * 改为查表并让 ECB 整段只展开一次密钥，扫描大量 NCM 时不再反复做无效计算。 */
static const uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};
static const uint8_t kInvSbox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d,
};

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t result = 0;
    while (b) {
        if (b & 1) result ^= a;
        uint8_t high = (uint8_t)(a & 0x80);
        a = (uint8_t)(a << 1);
        if (high) a ^= 0x1B;
        b >>= 1;
    }
    return result;
}

static void expand_key(const uint8_t key[16], uint8_t round_keys[176])
{
    memcpy(round_keys, key, 16);
    uint8_t rcon = 1;
    for (unsigned i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, round_keys + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t temp = t[0];
            t[0] = (uint8_t)(kSbox[t[1]] ^ rcon);
            t[1] = kSbox[t[2]];
            t[2] = kSbox[t[3]];
            t[3] = kSbox[temp];
            rcon = gf_mul(rcon, 2);
        }
        for (unsigned k = 0; k < 4; ++k) {
            round_keys[i + k] = (uint8_t)(round_keys[i - 16 + k] ^ t[k]);
        }
    }
}

static void add_round_key(uint8_t state[16], const uint8_t *key)
{
    for (unsigned i = 0; i < 16; ++i) state[i] ^= key[i];
}

static void encrypt_block_prepared(const uint8_t in[16], const uint8_t round_keys[176],
                                   uint8_t out[16])
{
    uint8_t state[16];
    memcpy(state, in, 16);
    add_round_key(state, round_keys);
    for (unsigned round = 1; round <= 10; ++round) {
        for (unsigned i = 0; i < 16; ++i) state[i] = kSbox[state[i]];
        /* ShiftRows（列主序 state[r + 4c]） */
        uint8_t temp;
        temp = state[1]; state[1] = state[5]; state[5] = state[9]; state[9] = state[13]; state[13] = temp;
        temp = state[2]; state[2] = state[10]; state[10] = temp;
        temp = state[6]; state[6] = state[14]; state[14] = temp;
        temp = state[15]; state[15] = state[11]; state[11] = state[7]; state[7] = state[3]; state[3] = temp;
        if (round != 10) {
            for (unsigned c = 0; c < 4; ++c) {
                uint8_t *col = state + c * 4;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                col[0] = (uint8_t)(gf_mul(a0, 2) ^ gf_mul(a1, 3) ^ a2 ^ a3);
                col[1] = (uint8_t)(a0 ^ gf_mul(a1, 2) ^ gf_mul(a2, 3) ^ a3);
                col[2] = (uint8_t)(a0 ^ a1 ^ gf_mul(a2, 2) ^ gf_mul(a3, 3));
                col[3] = (uint8_t)(gf_mul(a0, 3) ^ a1 ^ a2 ^ gf_mul(a3, 2));
            }
        }
        add_round_key(state, round_keys + round * 16);
    }
    memcpy(out, state, 16);
}

static void decrypt_block_prepared(const uint8_t in[16], const uint8_t round_keys[176],
                                   uint8_t out[16])
{
    uint8_t state[16];
    memcpy(state, in, 16);
    add_round_key(state, round_keys + 160);
    for (int round = 9; round >= 1; --round) {
        /* InvShiftRows */
        uint8_t temp;
        temp = state[13]; state[13] = state[9]; state[9] = state[5]; state[5] = state[1]; state[1] = temp;
        temp = state[2]; state[2] = state[10]; state[10] = temp;
        temp = state[6]; state[6] = state[14]; state[14] = temp;
        temp = state[3]; state[3] = state[7]; state[7] = state[11]; state[11] = state[15]; state[15] = temp;
        for (unsigned i = 0; i < 16; ++i) state[i] = kInvSbox[state[i]];
        add_round_key(state, round_keys + (unsigned)round * 16);
        for (unsigned c = 0; c < 4; ++c) {
            uint8_t *col = state + c * 4;
            uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
            col[0] = (uint8_t)(gf_mul(a0, 0x0e) ^ gf_mul(a1, 0x0b) ^ gf_mul(a2, 0x0d) ^ gf_mul(a3, 0x09));
            col[1] = (uint8_t)(gf_mul(a0, 0x09) ^ gf_mul(a1, 0x0e) ^ gf_mul(a2, 0x0b) ^ gf_mul(a3, 0x0d));
            col[2] = (uint8_t)(gf_mul(a0, 0x0d) ^ gf_mul(a1, 0x09) ^ gf_mul(a2, 0x0e) ^ gf_mul(a3, 0x0b));
            col[3] = (uint8_t)(gf_mul(a0, 0x0b) ^ gf_mul(a1, 0x0d) ^ gf_mul(a2, 0x09) ^ gf_mul(a3, 0x0e));
        }
    }
    /* 最终轮：InvShiftRows + InvSubBytes + AddRoundKey(0) */
    {
        uint8_t temp;
        temp = state[13]; state[13] = state[9]; state[9] = state[5]; state[5] = state[1]; state[1] = temp;
        temp = state[2]; state[2] = state[10]; state[10] = temp;
        temp = state[6]; state[6] = state[14]; state[14] = temp;
        temp = state[3]; state[3] = state[7]; state[7] = state[11]; state[11] = state[15]; state[15] = temp;
        for (unsigned i = 0; i < 16; ++i) state[i] = kInvSbox[state[i]];
        add_round_key(state, round_keys);
    }
    memcpy(out, state, 16);
}

void ncm_aes128_encrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16])
{
    uint8_t round_keys[176];
    expand_key(key, round_keys);
    encrypt_block_prepared(in, round_keys, out);
}

void ncm_aes128_decrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16])
{
    uint8_t round_keys[176];
    expand_key(key, round_keys);
    decrypt_block_prepared(in, round_keys, out);
}

int ncm_aes128_ecb_encrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out)
{
    uint8_t round_keys[176];
    expand_key(key, round_keys);
    size_t padding = 16 - (len % 16);
    size_t blocks = (len + padding) / 16;
    for (size_t block_index = 0; block_index < blocks; ++block_index) {
        uint8_t block[16];
        for (size_t i = 0; i < 16; ++i) {
            size_t pos = block_index * 16 + i;
            block[i] = pos < len ? in[pos] : (uint8_t)padding;
        }
        uint8_t encrypted[16];
        encrypt_block_prepared(block, round_keys, encrypted);
        if (ncm_buf_append(out, encrypted, 16) != 0) return -1;
    }
    return 0;
}

int ncm_aes128_ecb_decrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out)
{
    if (len == 0 || len % 16 != 0) return -1;
    uint8_t round_keys[176];
    expand_key(key, round_keys);
    for (size_t offset = 0; offset < len; offset += 16) {
        uint8_t block[16];
        decrypt_block_prepared(in + offset, round_keys, block);
        if (offset + 16 == len) {
            uint8_t padding = block[15];
            if (padding == 0 || padding > 16) return -1;
            for (unsigned i = 0; i < padding; ++i) {
                if (block[15 - i] != padding) return -1;
            }
            if (ncm_buf_append(out, block, 16 - padding) != 0) return -1;
        } else {
            if (ncm_buf_append(out, block, 16) != 0) return -1;
        }
    }
    return 0;
}

/* ---------------- NCM 音频流密钥流 ---------------- */

void ncm_keystream(const uint8_t *key, size_t keylen, uint8_t keystream[256])
{
    uint8_t boxed[256];
    for (unsigned i = 0; i < 256; ++i) boxed[i] = (uint8_t)i;
    unsigned swap_index = 0;
    for (unsigned i = 0; i < 256; ++i) {
        unsigned key_byte = keylen ? key[i % keylen] : 0;
        swap_index = (swap_index + boxed[i] + key_byte) & 0xFF;
        uint8_t temp = boxed[i];
        boxed[i] = boxed[swap_index];
        boxed[swap_index] = temp;
    }
    for (unsigned offset = 0; offset < 256; ++offset) {
        unsigned index = (offset + 1) & 0xFF;
        unsigned swap = (boxed[index] + index) & 0xFF;
        keystream[offset] = boxed[(boxed[index] + boxed[swap]) & 0xFF];
    }
}

void ncm_keystream_apply(const uint8_t keystream[256], uint8_t *data, size_t len, uint64_t offset)
{
    for (size_t i = 0; i < len; ++i) {
        data[i] ^= keystream[(size_t)((offset + i) & 0xFF)];
    }
}

/* ---------------- Base64 ---------------- */

static int b64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int ncm_base64_decode(const char *input, size_t len, ncm_buf *out)
{
    unsigned buffer = 0;
    int bits = 0;
    size_t i = 0;
    /* 允许末尾一个或两个 '=' 填充 */
    size_t real_len = len;
    while (real_len > 0 && (input[real_len - 1] == '=' || input[real_len - 1] == '\r' ||
                            input[real_len - 1] == '\n')) {
        real_len--;
    }
    for (; i < real_len; ++i) {
        int value = b64_value((unsigned char)input[i]);
        if (value < 0) return -1;
        buffer = (buffer << 6) | (unsigned)value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (ncm_buf_append_byte(out, (uint8_t)((buffer >> bits) & 0xFF)) != 0) return -1;
        }
    }
    if (bits >= 6) return -1;
    return 0;
}

int ncm_base64_encode(const uint8_t *input, size_t len, ncm_buf *out)
{
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < len; i += 3) {
        unsigned chunk = (unsigned)input[i] << 16;
        if (i + 1 < len) chunk |= (unsigned)input[i + 1] << 8;
        if (i + 2 < len) chunk |= input[i + 2];
        char encoded[4];
        encoded[0] = table[(chunk >> 18) & 0x3F];
        encoded[1] = table[(chunk >> 12) & 0x3F];
        encoded[2] = (i + 1 < len) ? table[(chunk >> 6) & 0x3F] : '=';
        encoded[3] = (i + 2 < len) ? table[chunk & 0x3F] : '=';
        if (ncm_buf_append(out, encoded, 4) != 0) return -1;
    }
    return 0;
}
