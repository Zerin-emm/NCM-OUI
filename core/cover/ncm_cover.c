#include "ncm_cover.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../json/ncm_json.h"
#include "../ncm/ncm.h"
#include "../net/ncm_http.h"

static const size_t MAX_COVER_BYTES = 16 * 1024 * 1024;

static int is_space_char(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* 规整图片地址：去首尾空白，仅接受 http/https，并把 http 升级为 https（传输层只允许 https） */
static char *normalize_image_url(const char *raw)
{
    if (!raw) return NULL;
    while (is_space_char(*raw)) raw++;
    size_t len = strlen(raw);
    while (len > 0 && is_space_char(raw[len - 1])) len--;
    if (len == 0) return NULL;
    int is_https = len >= 8 && strncmp(raw, "https://", 8) == 0;
    int is_http = len >= 7 && strncmp(raw, "http://", 7) == 0;
    if (!is_https && !is_http) return NULL;
    if (is_https) {
        char *copy = (char *)malloc(len + 1);
        if (!copy) return NULL;
        memcpy(copy, raw, len);
        copy[len] = 0;
        return copy;
    }
    size_t rest = len - 7;
    char *copy = (char *)malloc(8 + rest + 1);
    if (!copy) return NULL;
    memcpy(copy, "https://", 8);
    memcpy(copy + 8, raw + 7, rest);
    copy[8 + rest] = 0;
    return copy;
}

static int download_cover(const char *url, uint8_t **out_data, size_t *out_len, char *out_format,
                          size_t format_cap, char *err, size_t err_cap)
{
    const char *names[] = {"Accept", "Referer"};
    const char *values[] = {"image/*", "https://music.163.com/"};
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    if (ncm_http_get(url, names, values, 2, &status, &body, &body_len, err, err_cap) != 0) {
        return -1;
    }
    if (status < 200 || status >= 300) {
        free(body);
        ncm_set_error(err, err_cap, "封面地址返回状态 %d", status);
        return -1;
    }
    if (!body || body_len == 0) {
        free(body);
        ncm_set_error(err, err_cap, "封面数据为空");
        return -1;
    }
    if (body_len > MAX_COVER_BYTES) {
        free(body);
        ncm_set_error(err, err_cap, "封面图片过大");
        return -1;
    }
    const char *fmt = ncm_detect_cover_format((const uint8_t *)body, body_len);
    if (strcmp(fmt, "png") != 0 && strcmp(fmt, "jpeg") != 0) {
        free(body);
        ncm_set_error(err, err_cap, "返回数据不是有效的 PNG/JPEG 图片");
        return -1;
    }
    *out_data = (uint8_t *)body;
    *out_len = body_len;
    if (out_format && format_cap > 0) snprintf(out_format, format_cap, "%s", fmt);
    return 0;
}

/* 请求网易云公开歌曲详情接口，解析 songs[0].album.picUrl（兼容 al.picUrl） */
static char *fetch_pic_url_from_detail(unsigned long long song_id, char *err, size_t err_cap)
{
    if (song_id == 0) {
        ncm_set_error(err, err_cap, "缺少歌曲 ID，无法查询在线封面");
        return NULL;
    }
    char url[192];
    snprintf(url, sizeof(url),
             "https://music.163.com/api/song/detail?id=%llu&ids=[%llu]", song_id, song_id);
    const char *names[] = {"Accept", "Referer"};
    const char *values[] = {"application/json", "https://music.163.com/"};
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    if (ncm_http_get(url, names, values, 2, &status, &body, &body_len, err, err_cap) != 0) {
        return NULL;
    }
    if (status < 200 || status >= 300) {
        free(body);
        ncm_set_error(err, err_cap, "歌曲详情接口返回状态 %d", status);
        return NULL;
    }
    ncm_json *root = ncm_json_parse(body ? body : "", body_len);
    free(body);
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        ncm_set_error(err, err_cap, "歌曲详情接口返回格式异常");
        return NULL;
    }
    const ncm_json *code = ncm_json_get(root, "code");
    if (code && code->type == NCM_JSON_NUMBER) {
        long long value = (long long)code->number;
        if (value != 200) {
            ncm_json_free(root);
            ncm_set_error(err, err_cap, "歌曲详情接口返回错误码 %lld", value);
            return NULL;
        }
    }
    const char *pic = NULL;
    const ncm_json *songs = ncm_json_get(root, "songs");
    if (songs && songs->type == NCM_JSON_ARRAY && songs->count > 0 &&
        songs->items[0]->type == NCM_JSON_OBJECT) {
        const ncm_json *album = ncm_json_get(songs->items[0], "album");
        if (!album || album->type != NCM_JSON_OBJECT) album = ncm_json_get(songs->items[0], "al");
        if (album && album->type == NCM_JSON_OBJECT) {
            const ncm_json *pic_value = ncm_json_get(album, "picUrl");
            if (pic_value && pic_value->type == NCM_JSON_STRING) pic = pic_value->string;
        }
    }
    char *copy = (pic && pic[0]) ? ncm_strdup(pic) : NULL;
    ncm_json_free(root);
    if (!copy) {
        ncm_set_error(err, err_cap, "歌曲详情接口未返回封面地址");
        return NULL;
    }
    return copy;
}

int ncm_cover_fetch_online(const char *album_pic_url, unsigned long long song_id,
                           uint8_t **out_data, size_t *out_len, char *out_format,
                           size_t format_cap, char *err, size_t err_cap)
{
    if (out_data) *out_data = NULL;
    if (out_len) *out_len = 0;
    if (out_format && format_cap > 0) out_format[0] = 0;
    if (!out_data || !out_len) {
        ncm_set_error(err, err_cap, "封面获取参数无效");
        return -1;
    }

    char first_err[256] = {0};
    int tried_album_pic = 0;
    char *url = normalize_image_url(album_pic_url);
    if (url) {
        tried_album_pic = 1;
        char dl_err[256] = {0};
        if (download_cover(url, out_data, out_len, out_format, format_cap, dl_err,
                           sizeof(dl_err)) == 0) {
            free(url);
            return 0;
        }
        snprintf(first_err, sizeof(first_err), "%s", dl_err);
        free(url);
    }

    /* 回退：网易云公开歌曲详情接口 */
    char detail_err[256] = {0};
    char *pic_url = fetch_pic_url_from_detail(song_id, detail_err, sizeof(detail_err));
    if (!pic_url) {
        if (tried_album_pic) {
            ncm_set_error(err, err_cap, "%s；%s", first_err,
                          detail_err[0] ? detail_err : "回退获取失败");
        } else {
            ncm_set_error(err, err_cap, "%s", detail_err[0] ? detail_err : "无可用封面地址");
        }
        return -1;
    }
    char *normalized = normalize_image_url(pic_url);
    free(pic_url);
    if (!normalized) {
        if (tried_album_pic) {
            ncm_set_error(err, err_cap, "%s；详情接口封面地址无效", first_err);
        } else {
            ncm_set_error(err, err_cap, "详情接口封面地址无效");
        }
        return -1;
    }
    char dl_err[256] = {0};
    if (download_cover(normalized, out_data, out_len, out_format, format_cap, dl_err,
                       sizeof(dl_err)) != 0) {
        free(normalized);
        if (tried_album_pic) {
            ncm_set_error(err, err_cap, "%s；回退封面下载失败：%s", first_err, dl_err);
        } else {
            ncm_set_error(err, err_cap, "%s", dl_err);
        }
        return -1;
    }
    free(normalized);
    return 0;
}
