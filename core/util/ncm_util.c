#include "ncm_util.h"

#include <stdarg.h>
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

void ncm_buf_init(ncm_buf *b)
{
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void ncm_buf_free(ncm_buf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

int ncm_buf_reserve(ncm_buf *b, size_t extra)
{
    if (extra > (size_t)-1 - b->len) return -1;
    size_t need = b->len + extra;
    if (need <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    uint8_t *next = (uint8_t *)realloc(b->data, cap);
    if (!next) return -1;
    b->data = next;
    b->cap = cap;
    return 0;
}

int ncm_buf_append(ncm_buf *b, const void *data, size_t len)
{
    if (len == 0) return 0;
    if (ncm_buf_reserve(b, len) != 0) return -1;
    memcpy(b->data + b->len, data, len);
    b->len += len;
    return 0;
}

int ncm_buf_append_byte(ncm_buf *b, uint8_t value)
{
    return ncm_buf_append(b, &value, 1);
}

int ncm_buf_append_str(ncm_buf *b, const char *text)
{
    return ncm_buf_append(b, text, strlen(text));
}

int ncm_buf_printf(ncm_buf *b, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int need = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (need < 0) {
        va_end(args);
        return -1;
    }
    if (ncm_buf_reserve(b, (size_t)need + 1) != 0) {
        va_end(args);
        return -1;
    }
    vsnprintf((char *)b->data + b->len, (size_t)need + 1, fmt, args);
    va_end(args);
    b->len += (size_t)need;
    return 0;
}

char *ncm_buf_cstr(ncm_buf *b)
{
    if (ncm_buf_reserve(b, 1) != 0) return NULL;
    b->data[b->len] = 0;
    return (char *)b->data;
}

void ncm_set_error(char *err, size_t cap, const char *fmt, ...)
{
    if (!err || cap == 0) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(err, cap, fmt, args);
    va_end(args);
}

char *ncm_strdup(const char *text)
{
    if (!text) text = "";
    size_t len = strlen(text);
    char *copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, text, len + 1);
    return copy;
}

wchar_t *ncm_utf8_to_wide(const char *utf8)
{
    if (!utf8) return NULL;
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (len <= 0) return NULL;
    wchar_t *wide = (wchar_t *)malloc((size_t)len * sizeof(wchar_t));
    if (!wide) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, len) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

char *ncm_wide_to_utf8(const wchar_t *wide)
{
    if (!wide) return NULL;
    int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (len <= 0) return NULL;
    char *utf8 = (char *)malloc((size_t)len);
    if (!utf8) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, len, NULL, NULL) <= 0) {
        free(utf8);
        return NULL;
    }
    return utf8;
}

void ncm_warnings_init(ncm_warnings_list *warnings)
{
    warnings->items = NULL;
    warnings->count = 0;
    warnings->cap = 0;
}

void ncm_warnings_free(ncm_warnings_list *warnings)
{
    for (size_t i = 0; i < warnings->count; ++i) free(warnings->items[i]);
    free(warnings->items);
    warnings->items = NULL;
    warnings->count = 0;
    warnings->cap = 0;
}

int ncm_warnings_push(ncm_warnings_list *warnings, const char *fmt, ...)
{
    if (!warnings) return 0;
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int need = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (need < 0) {
        va_end(args);
        return -1;
    }
    char *text = (char *)malloc((size_t)need + 1);
    if (!text) {
        va_end(args);
        return -1;
    }
    vsnprintf(text, (size_t)need + 1, fmt, args);
    va_end(args);
    if (warnings->count == warnings->cap) {
        size_t cap = warnings->cap ? warnings->cap * 2 : 8;
        char **next = (char **)realloc(warnings->items, cap * sizeof(char *));
        if (!next) {
            free(text);
            return -1;
        }
        warnings->items = next;
        warnings->cap = cap;
    }
    warnings->items[warnings->count++] = text;
    return 0;
}

static ncm_log_cb g_log_callback;
static void *g_log_user;

void ncm_set_log_callback(ncm_log_cb callback, void *user)
{
    InterlockedExchangePointer(&g_log_user, user);
    InterlockedExchangePointer((PVOID volatile *)&g_log_callback, (PVOID)callback);
}

void ncm_log_message(int level, const char *fmt, ...)
{
    ncm_log_cb callback = (ncm_log_cb)InterlockedCompareExchangePointer((PVOID volatile *)&g_log_callback,
                                                                        NULL, NULL);
    if (!callback) return;
    void *user = InterlockedCompareExchangePointer(&g_log_user, NULL, NULL);
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    callback(level, buffer, user);
}
