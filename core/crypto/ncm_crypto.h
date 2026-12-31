#ifndef NCM_CRYPTO_H
#define NCM_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

/* AES-128 ECB 单块加解密（输入输出均为 16 字节） */
void ncm_aes128_encrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16]);
void ncm_aes128_decrypt_block(const uint8_t in[16], const uint8_t key[16], uint8_t out[16]);

/* AES-128 ECB + PKCS7 填充（返回 0 成功，-1 失败） */
int ncm_aes128_ecb_encrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out);
int ncm_aes128_ecb_decrypt(const uint8_t *in, size_t len, const uint8_t key[16], ncm_buf *out);

/* NCM 音频流密钥流（256 字节周期） */
void ncm_keystream(const uint8_t *key, size_t keylen, uint8_t keystream[256]);
void ncm_keystream_apply(const uint8_t keystream[256], uint8_t *data, size_t len, uint64_t offset);

/* Base64 编解码（返回 0 成功，-1 失败） */
int ncm_base64_decode(const char *input, size_t len, ncm_buf *out);
int ncm_base64_encode(const uint8_t *input, size_t len, ncm_buf *out);

#endif /* NCM_CRYPTO_H */
