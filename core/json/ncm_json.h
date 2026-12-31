#ifndef NCM_JSON_H
#define NCM_JSON_H

#include <stdbool.h>
#include <stddef.h>

#include "../util/ncm_util.h"

typedef enum ncm_json_type {
    NCM_JSON_NULL,
    NCM_JSON_BOOL,
    NCM_JSON_NUMBER,
    NCM_JSON_STRING,
    NCM_JSON_ARRAY,
    NCM_JSON_OBJECT
} ncm_json_type;

typedef struct ncm_json ncm_json;
struct ncm_json {
    ncm_json_type type;
    bool boolean;
    double number;
    char *string;
    ncm_json **items;
    char **keys;
    size_t count;
    size_t cap;
};

ncm_json *ncm_json_parse(const char *text, size_t len);
void ncm_json_free(ncm_json *value);
const ncm_json *ncm_json_get(const ncm_json *object, const char *key);
const char *ncm_json_string(const ncm_json *value);
double ncm_json_number(const ncm_json *value);
unsigned long long ncm_json_u64(const ncm_json *value);
/* 取文本值：字符串返回内容，数字返回格式化文本，空值返回 ""，其他返回 NULL */
char *ncm_json_text(const ncm_json *value);
/* 追加一个带引号并转义的 JSON 字符串到缓冲 */
int ncm_json_append_escaped(ncm_buf *out, const char *text);

#endif /* NCM_JSON_H */
