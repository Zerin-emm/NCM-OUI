#ifndef NCM_COVER_H
#define NCM_COVER_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

/* 在线封面获取（网易云公开接口，免登录）：
 *  1. 优先下载元数据中的 albumPic 地址；
 *  2. 地址缺失或下载失败时，按歌曲 ID 请求网易云公开歌曲详情接口获取专辑封面地址再下载。
 * 成功返回 0，*out_data（malloc，调用方 free）、*out_len 与 out_format（"png"/"jpeg"）有效；
 * 失败返回 -1 并在 err 中写入中文原因。
 */
int ncm_cover_fetch_online(const char *album_pic_url, unsigned long long song_id,
                           uint8_t **out_data, size_t *out_len, char *out_format,
                           size_t format_cap, char *err, size_t err_cap);

#endif /* NCM_COVER_H */
