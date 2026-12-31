#ifndef NCM_TAG_H
#define NCM_TAG_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

/* 标签写入（自研实现，按公开格式规范）：
 *   flac  -> VORBIS_COMMENT + PICTURE metadata block
 *   mp3   -> ID3v2.3 / ID3v2.4
 *   wav   -> RIFF 中的 "ID3 " chunk（ID3v2）
 * 其余格式返回 NCM_TAG_UNSUPPORTED_FORMAT。
 */

typedef struct ncm_tag_fields {
    const char *title;
    const char *artist;
    const char *album;
    const char *album_artist;
    const char *year;      /* 4 位年份字符串；空或非法不写 */
    const char *lyrics;
    unsigned track;        /* 0 表示不写 */
    unsigned disc;
} ncm_tag_fields;

typedef struct ncm_tag_options {
    int write_text;        /* 写入文本字段 */
    int write_cover;       /* 写入封面 */
    int write_lyrics;      /* 内嵌歌词（lyrics 非空时） */
    int replace_existing;  /* true: 覆盖已有字段；false: 仅在原字段为空时写入 */
    const uint8_t *cover;
    size_t cover_len;
    const char *cover_mime; /* 例如 image/png；为空按 image/png 处理 */
} ncm_tag_options;

#define NCM_TAG_OK 0
#define NCM_TAG_UNSUPPORTED_FORMAT 1
#define NCM_TAG_ERROR (-1)

int ncm_tag_write(const wchar_t *path, const char *audio_format, const ncm_tag_fields *fields,
                  const ncm_tag_options *options, char *err, size_t err_cap);

#endif /* NCM_TAG_H */
