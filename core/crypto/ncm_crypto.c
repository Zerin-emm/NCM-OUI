#include "ncm_crypto.h"

#include <string.h>

/* ---------------- AES-128 ---------------- */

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

static uint8_t gf_pow(uint8_t a, unsigned exponent)
{
    uint8_t result = 1;
    while (exponent) {
        if (exponent & 1) result = gf_mul(result, a);
        a = gf_mul(a, a);
        exponent >>= 1;
    }
    return result;
}

static void build_sboxes(uint8_t sbox[256], uint8_t inv_sbox[256])
{
    for (unsigned i = 0; i < 256; ++i) {
        uint8_t inv = (i == 0) ? 0 : gf_pow((uint8_t)i, 254);
        uint8_t s = (uint8_t)(inv ^ (uint8_t)((inv << 1) | (inv >> 7)) ^
                              (uint8_t)((inv << 2) | (inv >> 6)) ^
                              (uint8_t)((inv << 3) | (inv >> 5)) ^
                              (uint8_t)((inv << 4) | (inv >> 4)) ^ 0x63);
        sbox[i] = s;
        inv_sbox[s] = (uint8_t)i;
    }
}

static void expand_key(const uint8_t key[16], uint8_t round_keys[176], uint8_t sbox[256],
                       uint8_t inv_sbox[256])
{
    build_sboxes(sbox, inv_sbox);
    memcpy(round_keys, key, 16);
    uint8_t rcon = 1;
    for (unsigned i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, round_keys + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t temp = t[0];
            t[0] = (uint8_t)(sbox[t[1]] ^ rcon);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[temp];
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

void ncm_aes128_encrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16])
{
    uint8_t round_keys[176];
    uint8_t sbox[256], inv_sbox[256];
    expand_key(key, round_keys, sbox, inv_sbox);

    uint8_t state[16];
    memcpy(state, in, 16);
    add_round_key(state, round_keys);
    for (unsigned round = 1; round <= 10; ++round) {
        for (unsigned i = 0; i < 16; ++i) state[i] = sbox[state[i]];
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

void ncm_aes128_decrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16])
{
    uint8_t round_keys[176];
    uint8_t sbox[256], inv_sbox[256];
    expand_key(key, round_keys, sbox, inv_sbox);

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
        for (unsigned i = 0; i < 16; ++i) state[i] = inv_sbox[state[i]];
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
        for (unsigned i = 0; i < 16; ++i) state[i] = inv_sbox[state[i]];
        add_round_key(state, round_keys);
    }
    memcpy(out, state, 16);
}

int ncm_aes128_ecb_encrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out)
{
    size_t padding = 16 - (len % 16);
    uint8_t block[16];
    for (size_t offset = 0; offset < len; offset += 16) {
        size_t chunk = len - offset;
        if (chunk > 16) chunk = 16;
        memcpy(block, in + offset, chunk);
        if (chunk < 16) memset(block + chunk, (int)padding, 16 - chunk);
        uint8_t encrypted[16];
        ncm_aes128_encrypt_block(block, key, encrypted);
        if (ncm_buf_append(out, encrypted, 16) != 0) return -1;
    }
    if (len == 0) {
        memset(block, (int)padding, 16);
        uint8_t encrypted[16];
        ncm_aes128_encrypt_block(block, key, encrypted);
        if (ncm_buf_append(out, encrypted, 16) != 0) return -1;
    }
    return 0;
}

int ncm_aes128_ecb_decrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out)
{
    if (len == 0 || len % 16 != 0) return -1;
    for (size_t offset = 0; offset < len; offset += 16) {
        uint8_t block[16];
        ncm_aes128_decrypt_block(in + offset, key, block);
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
