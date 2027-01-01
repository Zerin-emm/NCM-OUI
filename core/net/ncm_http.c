#include "ncm_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

static void http_error_text(DWORD code, char *err, size_t err_cap)
{
    switch (code) {
    case ERROR_WINHTTP_TIMEOUT:
        ncm_set_error(err, err_cap, "请求超时，请检查网络后重试");
        break;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        ncm_set_error(err, err_cap, "无法解析域名，请检查网络");
        break;
    case ERROR_WINHTTP_CANNOT_CONNECT:
        ncm_set_error(err, err_cap, "无法连接服务器，请检查网络或代理");
        break;
    case ERROR_WINHTTP_SECURE_FAILURE:
        ncm_set_error(err, err_cap, "安全连接失败，请检查系统证书或代理");
        break;
    default:
        ncm_set_error(err, err_cap, "网络请求失败（WinHTTP 错误 %lu）", (unsigned long)code);
        break;
    }
}

static ncm_http_handler g_transport_handler;

void ncm_http_set_handler(ncm_http_handler handler)
{
    g_transport_handler = handler;
}

int ncm_http_get(const char *url, const char *const *header_names,
                 const char *const *header_values, size_t header_count, int *out_status,
                 char **out_body, size_t *out_body_len, char *err, size_t err_cap)
{
    if (out_status) *out_status = 0;
    if (out_body) *out_body = NULL;
    if (out_body_len) *out_body_len = 0;
    if (!url) {
        ncm_set_error(err, err_cap, "请求地址无效");
        return -1;
    }
    if (g_transport_handler) {
        return g_transport_handler(url, header_names, header_values, header_count, out_status,
                                   out_body, out_body_len, err, err_cap);
    }
    if (strncmp(url, "https://", 8) != 0) {
        ncm_set_error(err, err_cap, "仅支持 HTTPS 请求");
        return -1;
    }
    const char *rest = url + 8;
    const char *slash = strchr(rest, '/');
    size_t host_len = slash ? (size_t)(slash - rest) : strlen(rest);
    wchar_t *host_w = NULL;
    {
        char *host = (char *)malloc(host_len + 1);
        if (!host) {
            ncm_set_error(err, err_cap, "内存不足");
            return -1;
        }
        memcpy(host, rest, host_len);
        host[host_len] = 0;
        host_w = ncm_utf8_to_wide(host);
        free(host);
        if (!host_w) {
            ncm_set_error(err, err_cap, "请求地址无效");
            return -1;
        }
    }
    char *path_utf8 = NULL;
    if (slash) {
        path_utf8 = ncm_strdup(slash);
    } else {
        path_utf8 = ncm_strdup("/");
    }
    wchar_t *path_w = path_utf8 ? ncm_utf8_to_wide(path_utf8) : NULL;
    free(path_utf8);
    wchar_t *verb_w = ncm_utf8_to_wide("GET");
    wchar_t *agent_w = ncm_utf8_to_wide("Mozilla/5.0 (Windows NT 10.0; Win64; x64) NCM-OUI");
    if (!path_w || !verb_w || !agent_w) {
        free(host_w);
        free(path_w);
        free(verb_w);
        free(agent_w);
        ncm_set_error(err, err_cap, "内存不足");
        return -1;
    }

    ncm_buf header_text;
    ncm_buf_init(&header_text);
    for (size_t i = 0; i < header_count; ++i) {
        if (!header_names[i] || !header_values[i]) continue;
        ncm_buf_append_str(&header_text, header_names[i]);
        ncm_buf_append_str(&header_text, ": ");
        ncm_buf_append_str(&header_text, header_values[i]);
        ncm_buf_append_str(&header_text, "\r\n");
    }
    wchar_t *headers_w = NULL;
    if (header_text.len > 0) {
        char *headers_cstr = ncm_buf_cstr(&header_text);
        if (headers_cstr) headers_w = ncm_utf8_to_wide(headers_cstr);
    }
    ncm_buf_free(&header_text);

    HINTERNET session = NULL, connection = NULL, request = NULL;
    char *body = NULL;
    int result = -1;

    session = WinHttpOpen(agent_w, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!session) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    WinHttpSetTimeouts(session, 15000, 15000, 15000, 15000);
    connection = WinHttpConnect(session, host_w, 443, 0);
    if (!connection) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    request = WinHttpOpenRequest(connection, verb_w, path_w, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (!request) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    if (!WinHttpSendRequest(request, headers_w, headers_w ? (DWORD)-1L : 0, NULL, 0, 0, 0)) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    if (!WinHttpReceiveResponse(request, NULL)) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                             WINHTTP_NO_HEADER_INDEX)) {
        http_error_text(GetLastError(), err, err_cap);
        goto cleanup;
    }
    {
        ncm_buf collected;
        ncm_buf_init(&collected);
        uint8_t buffer[4096];
        for (;;) {
            DWORD got = 0;
            if (!WinHttpReadData(request, buffer, sizeof(buffer), &got)) {
                ncm_buf_free(&collected);
                http_error_text(GetLastError(), err, err_cap);
                goto cleanup;
            }
            if (got == 0) break;
            if (ncm_buf_append(&collected, buffer, got) != 0) {
                ncm_buf_free(&collected);
                ncm_set_error(err, err_cap, "内存不足");
                goto cleanup;
            }
            if (collected.len > 16 * 1024 * 1024) {
                ncm_buf_free(&collected);
                ncm_set_error(err, err_cap, "响应数据过大");
                goto cleanup;
            }
        }
        body = ncm_buf_cstr(&collected);
        if (!body) {
            ncm_buf_free(&collected);
            ncm_set_error(err, err_cap, "内存不足");
            goto cleanup;
        }
        if (out_status) *out_status = (int)status;
        if (out_body) {
            *out_body = body;
            body = NULL;
        } else {
            ncm_buf_free(&collected);
        }
        if (out_body_len) *out_body_len = collected.len;
        result = 0;
    }

cleanup:
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    free(headers_w);
    free(agent_w);
    free(verb_w);
    free(path_w);
    free(host_w);
    return result;
}
