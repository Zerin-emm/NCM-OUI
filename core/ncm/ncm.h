#ifndef NCM_PARSER_H
#define NCM_PARSER_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

typedef enum ncm_profile {
    NCM_PROFILE_CLASSIC = 1,          /* 经典 CTENFDAM 容器 */
    NCM_PROFILE_DAMAGED = 2,          /* 结构损坏 */
    NCM_PROFILE_NOT_NCM = 3,          /* 不是 NCM 文件 */
    NCM_PROFILE_UNSUPPORTED_VARIANT = 4 /* 变体不受支持 */
} ncm_profile;

typedef struct ncm_metadata {
    char *title;
    char *artists;            /* 显示串：多个歌手以 ", " 连接 */
    char *album;
    char *declared_format;
    char *raw_json;
} ncm_metadata;

typedef struct ncm_parsed {
    uint8_t marker[2];
    uint8_t *stream_key;
    size_t stream_key_len;
    ncm_metadata metadata;
    uint64_t cover_offset;
    uint64_t cover_size;
    uint64_t cover_frame_size;
    uint64_t audio_offset;
    uint64_t audio_size;
    char cover_format[8];
} ncm_parsed;

typedef struct ncm_inspection {
    ncm_profile profile;
    char audio_format[8];
    char cover_format[8];
    uint64_t cover_size;
    uint64_t audio_size;
    uint64_t source_size;
    int has_metadata;
    ncm_metadata metadata;
    char detail[256];
} ncm_inspection;

typedef struct ncm_decoded {
    char format[8];
    uint64_t audio_bytes;
    uint8_t *cover;
    size_t cover_len;
    char cover_format[8];
} ncm_decoded;

typedef void (*ncm_decode_progress_cb)(uint64_t done, uint64_t total, void *user);

const char *ncm_detect_audio_format(const uint8_t *header, size_t len);
const char *ncm_detect_cover_format(const uint8_t *header, size_t len);

int ncm_parse(const wchar_t *path, ncm_parsed *out, ncm_profile *profile, char *err, size_t err_cap);
void ncm_parsed_free(ncm_parsed *parsed);
void ncm_metadata_free(ncm_metadata *metadata);

void ncm_inspect(const wchar_t *path, ncm_inspection *out);
void ncm_inspection_free(ncm_inspection *inspection);

int ncm_decode_audio(const wchar_t *source, const wchar_t *temporary, int include_cover,
                     ncm_decode_progress_cb progress, void *user, ncm_decoded *out, char *err,
                     size_t err_cap);
void ncm_decoded_free(ncm_decoded *decoded);

int ncm_cover_data(const wchar_t *path, ncm_buf *out_cover, char *err, size_t err_cap);

#endif /* NCM_PARSER_H */
