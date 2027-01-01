#ifndef NCM_HTTP_H
#define NCM_HTTP_H

#include <stddef.h>

#include "../util/ncm_util.h"

/* 轻量 HTTPS GET（WinHTTP 系统实现，不弹控制台窗口）。
 * 成功返回 0，*out_status 为 HTTP 状态码，*out_body 为 malloc 的 UTF-8 响应正文（NUL 结尾）；
 * 失败返回 -1 并在 err 中写入可读消息。
 */
int ncm_http_get(const char *url, const char *const *header_names,
                 const char *const *header_values, size_t header_count, int *out_status,
                 char **out_body, size_t *out_body_len, char *err, size_t err_cap);

/* 测试用传输注入：与 ncm_http_get 契约一致，Mock 成功返回 0 并填充 *out_status / *out_body
 * （malloc，NUL 结尾）/ *out_body_len；失败返回 -1 并写 err。
 * 传入 NULL 恢复默认 WinHTTP 实现（仅单线程测试场景使用，无并发保护）。 */
typedef int (*ncm_http_handler)(const char *url, const char *const *header_names,
                                const char *const *header_values, size_t header_count,
                                int *out_status, char **out_body, size_t *out_body_len, char *err,
                                size_t err_cap);
void ncm_http_set_handler(ncm_http_handler handler);

#endif /* NCM_HTTP_H */
