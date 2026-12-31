#ifndef NCM_UTIL_H
#define NCM_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 动态字节缓冲（也用作 UTF-8 字符串构造器） */
typedef struct ncm_buf {
    uint8_t *data;
    size_t len;
    size_t cap;
} ncm_buf;

void ncm_buf_init(ncm_buf *b);
void ncm_buf_free(ncm_buf *b);
int ncm_buf_reserve(ncm_buf *b, size_t extra);
int ncm_buf_append(ncm_buf *b, const void *data, size_t len);
int ncm_buf_append_byte(ncm_buf *b, uint8_t value);
int ncm_buf_append_str(ncm_buf *b, const char *text);
int ncm_buf_printf(ncm_buf *b, const char *fmt, ...);
char *ncm_buf_cstr(ncm_buf *b);

void ncm_set_error(char *err, size_t cap, const char *fmt, ...);
char *ncm_strdup(const char *text);

wchar_t *ncm_utf8_to_wide(const char *utf8);
char *ncm_wide_to_utf8(const wchar_t *wide);

/* 警告消息列表（UTF-8 字符串，供转换结果返回给前端） */
#ifndef NCM_WARNINGS_LIST_DEFINED
#define NCM_WARNINGS_LIST_DEFINED
typedef struct ncm_warnings_list {
    char **items;
    size_t count;
    size_t cap;
} ncm_warnings_list;
#endif

void ncm_warnings_init(ncm_warnings_list *warnings);
void ncm_warnings_free(ncm_warnings_list *warnings);
int ncm_warnings_push(ncm_warnings_list *warnings, const char *fmt, ...);

/* 日志回调（level：0=info 1=warn 2=error）；默认无输出 */
#ifndef NCM_LOG_CB_DEFINED
#define NCM_LOG_CB_DEFINED
typedef void (*ncm_log_cb)(int level, const char *message, void *user);
#endif
void ncm_set_log_callback(ncm_log_cb callback, void *user);
void ncm_log_message(int level, const char *fmt, ...);

#endif /* NCM_UTIL_H */
