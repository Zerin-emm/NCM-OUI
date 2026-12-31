#include "ncm_update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../json/ncm_json.h"
#include "../net/ncm_http.h"

void ncm_release_info_free(ncm_release_info *info)
{
    if (!info) return;
    free(info->tag_name);
    free(info->html_url);
    memset(info, 0, sizeof(*info));
}

static void parse_version(const char *text, unsigned long long *parts, size_t max_parts,
                          size_t *out_count)
{
    *out_count = 0;
    if (!text) return;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t' || text[len - 1] == '\r' ||
                       text[len - 1] == '\n')) {
        len--;
    }
    while (len > 0 && (text[0] == 'v' || text[0] == 'V')) {
        text++;
        len--;
    }
    for (size_t i = 0; i < len && *out_count < max_parts; ++i) {
        if (text[i] == '-' || text[i] == '+') {
            len = i;
            break;
        }
    }
    size_t pos = 0;
    while (pos <= len && *out_count < max_parts) {
        size_t start = pos;
        while (pos < len && text[pos] != '.') pos++;
        /* 解析数字部分（非法则为 0） */
        char temp[32];
        size_t n = pos - start;
        unsigned long long value = 0;
        if (n > 0 && n < sizeof(temp)) {
            memcpy(temp, text + start, n);
            temp[n] = 0;
            char *endptr = NULL;
            value = strtoull(temp, &endptr, 10);
            if (!endptr || *endptr != 0) value = 0;
        }
        parts[(*out_count)++] = value;
        if (pos >= len) break;
        pos++; /* 跳过 '.' */
    }
}

int ncm_update_is_newer(const char *latest, const char *current)
{
    unsigned long long left[16];
    unsigned long long right[16];
    size_t left_count = 0, right_count = 0;
    memset(left, 0, sizeof(left));
    memset(right, 0, sizeof(right));
    parse_version(latest, left, 16, &left_count);
    parse_version(current, right, 16, &right_count);
    size_t length = left_count > right_count ? left_count : right_count;
    for (size_t i = 0; i < length; ++i) {
        unsigned long long l = i < left_count ? left[i] : 0;
        unsigned long long r = i < right_count ? right[i] : 0;
        if (l != r) return l > r;
    }
    return 0;
}

/* 取 UTF-8 前 count 个码点，返回所用字节数 */
static size_t utf8_prefix_bytes(const char *text, size_t count)
{
    size_t total = strlen(text);
    size_t bytes = 0;
    size_t codepoints = 0;
    while (bytes < total && codepoints < count) {
        unsigned char c = (unsigned char)text[bytes];
        size_t step = 1;
        if (c >= 0xF0) step = 4;
        else if (c >= 0xE0) step = 3;
        else if (c >= 0xC0) step = 2;
        bytes += step;
        if (bytes > total) bytes = total;
        codepoints++;
    }
    return bytes;
}

static size_t utf8_codepoint_count(const char *text)
{
    size_t count = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if ((*p & 0xC0) != 0x80) count++;
    }
    return count;
}

void ncm_update_describe_http_error(int status, const char *message, char *out, size_t cap)
{
    if (!message) message = "";
    char *lower = (char *)malloc(strlen(message) + 1);
    if (!lower) {
        ncm_set_error(out, cap, "GitHub 返回错误状态 %d", status);
        return;
    }
    size_t i = 0;
    for (; message[i]; ++i) {
        char c = message[i];
        lower[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    lower[i] = 0;
    if (status == 404 || strstr(lower, "not found")) {
        ncm_set_error(out, cap, "未找到发布版本或仓库不存在");
        free(lower);
        return;
    }
    if (status == 403 || strstr(lower, "rate limit")) {
        ncm_set_error(out, cap, "GitHub API 请求过于频繁，请稍后重试");
        free(lower);
        return;
    }
    free(lower);
    int blank = 1;
    for (const char *p = message; *p; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            blank = 0;
            break;
        }
    }
    if (blank) {
        ncm_set_error(out, cap, "GitHub 返回错误状态 %d", status);
        return;
    }
    /* 折叠空白 */
    ncm_buf flat;
    ncm_buf_init(&flat);
    int pending_space = 0;
    for (const char *p = message; *p; ++p) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            if (flat.len > 0) pending_space = 1;
        } else {
            if (pending_space) ncm_buf_append_byte(&flat, ' ');
            pending_space = 0;
            ncm_buf_append_byte(&flat, (uint8_t)*p);
        }
    }
    char *text = ncm_buf_cstr(&flat);
    if (!text) {
        ncm_buf_free(&flat);
        ncm_set_error(out, cap, "GitHub 返回错误状态 %d", status);
        return;
    }
    size_t total = utf8_codepoint_count(text);
    size_t prefix = utf8_prefix_bytes(text, 28);
    char short_buf[128];
    if (prefix >= sizeof(short_buf)) prefix = sizeof(short_buf) - 1;
    memcpy(short_buf, text, prefix);
    short_buf[prefix] = 0;
    if (total > 28) {
        ncm_set_error(out, cap, "GitHub 错误 %d：%s…", status, short_buf);
    } else {
        ncm_set_error(out, cap, "GitHub 错误 %d：%s", status, short_buf);
    }
    ncm_buf_free(&flat);
}

int ncm_update_check_latest(ncm_release_info *out, char *err, size_t err_cap)
{
    memset(out, 0, sizeof(*out));
    const char *names[] = {"Accept", "X-GitHub-Api-Version"};
    const char *values[] = {"application/vnd.github+json", "2022-11-28"};
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    if (ncm_http_get(NCM_RELEASES_API, names, values, 2, &status, &body, &body_len, err,
                     err_cap) != 0) {
        return -1;
    }
    if (status < 200 || status >= 300) {
        char message[512] = {0};
        ncm_json *root = ncm_json_parse(body ? body : "", body_len);
        if (root) {
            const ncm_json *value = ncm_json_get(root, "message");
            if (value && value->type == NCM_JSON_STRING && value->string) {
                snprintf(message, sizeof(message), "%s", value->string);
            }
            ncm_json_free(root);
        }
        free(body);
        ncm_update_describe_http_error(status, message, err, err_cap);
        return -1;
    }
    ncm_json *root = ncm_json_parse(body ? body : "", body_len);
    free(body);
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        ncm_set_error(err, err_cap, "响应数据格式异常");
        return -1;
    }
    const ncm_json *tag_value = ncm_json_get(root, "tag_name");
    const char *tag_raw = (tag_value && tag_value->type == NCM_JSON_STRING && tag_value->string)
                              ? tag_value->string
                              : "";
    char *tag = ncm_strdup(tag_raw);
    if (!tag) {
        ncm_json_free(root);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    {
        size_t start = 0;
        while (tag[start] == ' ' || tag[start] == '\t' || tag[start] == '\r' || tag[start] == '\n') {
            start++;
        }
        size_t len = strlen(tag + start);
        while (len > 0 && (tag[start + len - 1] == ' ' || tag[start + len - 1] == '\t' ||
                           tag[start + len - 1] == '\r' || tag[start + len - 1] == '\n')) {
            len--;
        }
        memmove(tag, tag + start, len);
        tag[len] = 0;
    }
    if (tag[0] == 0) {
        free(tag);
        ncm_json_free(root);
        ncm_set_error(err, err_cap, "发布信息缺少版本标签");
        return -1;
    }
    const ncm_json *url_value = ncm_json_get(root, "html_url");
    const char *url_raw = (url_value && url_value->type == NCM_JSON_STRING && url_value->string)
                              ? url_value->string
                              : "";
    char *url = NULL;
    {
        size_t start = 0;
        while (url_raw[start] == ' ' || url_raw[start] == '\t' || url_raw[start] == '\r' ||
               url_raw[start] == '\n') {
            start++;
        }
        size_t len = strlen(url_raw + start);
        while (len > 0 && (url_raw[start + len - 1] == ' ' || url_raw[start + len - 1] == '\t' ||
                           url_raw[start + len - 1] == '\r' ||
                           url_raw[start + len - 1] == '\n')) {
            len--;
        }
        if (len == 0) {
            ncm_buf built;
            ncm_buf_init(&built);
            ncm_buf_append_str(&built, NCM_RELEASES_TAG_PREFIX);
            ncm_buf_append_str(&built, tag);
            char *text = ncm_buf_cstr(&built);
            url = text ? ncm_strdup(text) : NULL;
            ncm_buf_free(&built);
        } else {
            url = (char *)malloc(len + 1);
            if (url) {
                memcpy(url, url_raw + start, len);
                url[len] = 0;
            }
        }
    }
    ncm_json_free(root);
    if (!url) {
        free(tag);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }
    out->tag_name = tag;
    out->html_url = url;
    out->update_available = ncm_update_is_newer(tag, NCM_CURRENT_VERSION);
    return 0;
}
