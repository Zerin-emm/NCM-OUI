#include "ncm_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct parser {
    const char *text;
    size_t len;
    size_t pos;
} parser;

static ncm_json *parse_value(parser *p, int depth);

static void skip_ws(parser *p)
{
    while (p->pos < p->len) {
        char c = p->text[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p->pos++;
        } else {
            break;
        }
    }
}

static ncm_json *new_node(ncm_json_type type)
{
    ncm_json *node = (ncm_json *)calloc(1, sizeof(ncm_json));
    if (node) node->type = type;
    return node;
}

void ncm_json_free(ncm_json *value)
{
    if (!value) return;
    free(value->string);
    if (value->items) {
        for (size_t i = 0; i < value->count; ++i) {
            ncm_json_free(value->items[i]);
        }
        free(value->items);
    }
    if (value->keys) {
        for (size_t i = 0; i < value->count; ++i) {
            free(value->keys[i]);
        }
        free(value->keys);
    }
    free(value);
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_u16(parser *p, unsigned *out)
{
    if (p->pos + 4 > p->len) return -1;
    unsigned value = 0;
    for (int i = 0; i < 4; ++i) {
        int digit = hex_digit(p->text[p->pos + (size_t)i]);
        if (digit < 0) return -1;
        value = (value << 4) | (unsigned)digit;
    }
    p->pos += 4;
    *out = value;
    return 0;
}

static int append_utf8(ncm_buf *b, unsigned cp)
{
    uint8_t bytes[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        bytes[0] = (uint8_t)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        bytes[0] = (uint8_t)(0xC0 | (cp >> 6));
        bytes[1] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        bytes[0] = (uint8_t)(0xE0 | (cp >> 12));
        bytes[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        bytes[2] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        bytes[0] = (uint8_t)(0xF0 | (cp >> 18));
        bytes[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
        bytes[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        bytes[3] = (uint8_t)(0x80 | (cp & 0x3F));
        n = 4;
    }
    return ncm_buf_append(b, bytes, n);
}

static char *parse_string_raw(parser *p)
{
    if (p->pos >= p->len || p->text[p->pos] != '"') return NULL;
    p->pos++;
    ncm_buf b;
    ncm_buf_init(&b);
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->text[p->pos++];
        if (c == '"') {
            char *text = ncm_buf_cstr(&b);
            if (!text) {
                ncm_buf_free(&b);
                return NULL;
            }
            return text;
        }
        if (c == '\\') {
            if (p->pos >= p->len) break;
            char esc = p->text[p->pos++];
            switch (esc) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (parse_u16(p, &cp) != 0) goto fail;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (p->pos + 6 <= p->len && p->text[p->pos] == '\\' &&
                        p->text[p->pos + 1] == 'u') {
                        size_t save = p->pos;
                        p->pos += 2;
                        unsigned low = 0;
                        if (parse_u16(p, &low) == 0 && low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            p->pos = save;
                        }
                    }
                }
                if (append_utf8(&b, cp) != 0) goto fail;
                continue;
            }
            default:
                goto fail;
            }
        }
        if (ncm_buf_append_byte(&b, c) != 0) goto fail;
    }
fail:
    ncm_buf_free(&b);
    return NULL;
}

static ncm_json *parse_array(parser *p, int depth)
{
    ncm_json *arr = new_node(NCM_JSON_ARRAY);
    if (!arr) return NULL;
    p->pos++; /* [ */
    skip_ws(p);
    if (p->pos < p->len && p->text[p->pos] == ']') {
        p->pos++;
        return arr;
    }
    for (;;) {
        ncm_json *item = parse_value(p, depth + 1);
        if (!item) goto fail;
        if (arr->count == arr->cap) {
            size_t cap = arr->cap ? arr->cap * 2 : 8;
            ncm_json **next = (ncm_json **)realloc(arr->items, cap * sizeof(ncm_json *));
            if (!next) {
                ncm_json_free(item);
                goto fail;
            }
            arr->items = next;
            arr->cap = cap;
        }
        arr->items[arr->count++] = item;
        skip_ws(p);
        if (p->pos < p->len && p->text[p->pos] == ',') {
            p->pos++;
            skip_ws(p);
            continue;
        }
        if (p->pos < p->len && p->text[p->pos] == ']') {
            p->pos++;
            return arr;
        }
        goto fail;
    }
fail:
    ncm_json_free(arr);
    return NULL;
}

static ncm_json *parse_object(parser *p, int depth)
{
    ncm_json *obj = new_node(NCM_JSON_OBJECT);
    if (!obj) return NULL;
    p->pos++; /* { */
    skip_ws(p);
    if (p->pos < p->len && p->text[p->pos] == '}') {
        p->pos++;
        return obj;
    }
    for (;;) {
        skip_ws(p);
        char *key = parse_string_raw(p);
        if (!key) goto fail;
        skip_ws(p);
        if (p->pos >= p->len || p->text[p->pos] != ':') {
            free(key);
            goto fail;
        }
        p->pos++;
        skip_ws(p);
        ncm_json *value = parse_value(p, depth + 1);
        if (!value) {
            free(key);
            goto fail;
        }
        if (obj->count == obj->cap) {
            size_t cap = obj->cap ? obj->cap * 2 : 8;
            ncm_json **items = (ncm_json **)realloc(obj->items, cap * sizeof(ncm_json *));
            char **keys = (char **)realloc(obj->keys, cap * sizeof(char *));
            if (!items || !keys) {
                if (items) obj->items = items;
                if (keys) obj->keys = keys;
                free(key);
                ncm_json_free(value);
                goto fail;
            }
            obj->items = items;
            obj->keys = keys;
            obj->cap = cap;
        }
        obj->keys[obj->count] = key;
        obj->items[obj->count] = value;
        obj->count++;
        skip_ws(p);
        if (p->pos < p->len && p->text[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->text[p->pos] == '}') {
            p->pos++;
            return obj;
        }
        goto fail;
    }
fail:
    ncm_json_free(obj);
    return NULL;
}

static ncm_json *parse_number(parser *p)
{
    size_t start = p->pos;
    if (p->pos < p->len && (p->text[p->pos] == '-' || p->text[p->pos] == '+')) p->pos++;
    while (p->pos < p->len) {
        char c = p->text[p->pos];
        if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
            p->pos++;
        } else {
            break;
        }
    }
    size_t n = p->pos - start;
    if (n == 0 || n > 63) return NULL;
    char temp[64];
    memcpy(temp, p->text + start, n);
    temp[n] = 0;
    char *end = NULL;
    double value = strtod(temp, &end);
    if (!end || *end != 0) return NULL;
    ncm_json *node = new_node(NCM_JSON_NUMBER);
    if (node) node->number = value;
    return node;
}

static int match_literal(parser *p, const char *lit)
{
    size_t n = strlen(lit);
    if (p->pos + n > p->len) return 0;
    if (memcmp(p->text + p->pos, lit, n) != 0) return 0;
    p->pos += n;
    return 1;
}

static ncm_json *parse_value(parser *p, int depth)
{
    if (depth > 64) return NULL;
    skip_ws(p);
    if (p->pos >= p->len) return NULL;
    char c = p->text[p->pos];
    if (c == '{') return parse_object(p, depth);
    if (c == '[') return parse_array(p, depth);
    if (c == '"') {
        char *text = parse_string_raw(p);
        if (!text) return NULL;
        ncm_json *node = new_node(NCM_JSON_STRING);
        if (!node) {
            free(text);
            return NULL;
        }
        node->string = text;
        return node;
    }
    if (match_literal(p, "true")) {
        ncm_json *node = new_node(NCM_JSON_BOOL);
        if (node) node->boolean = true;
        return node;
    }
    if (match_literal(p, "false")) {
        ncm_json *node = new_node(NCM_JSON_BOOL);
        if (node) node->boolean = false;
        return node;
    }
    if (match_literal(p, "null")) return new_node(NCM_JSON_NULL);
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(p);
    return NULL;
}

ncm_json *ncm_json_parse(const char *text, size_t len)
{
    if (!text) return NULL;
    parser p;
    p.text = text;
    p.len = len;
    p.pos = 0;
    ncm_json *value = parse_value(&p, 0);
    if (!value) return NULL;
    skip_ws(&p);
    if (p.pos != p.len) {
        ncm_json_free(value);
        return NULL;
    }
    return value;
}

const ncm_json *ncm_json_get(const ncm_json *object, const char *key)
{
    if (!object || object->type != NCM_JSON_OBJECT) return NULL;
    for (size_t i = 0; i < object->count; ++i) {
        if (strcmp(object->keys[i], key) == 0) return object->items[i];
    }
    return NULL;
}

const char *ncm_json_string(const ncm_json *value)
{
    if (!value || value->type != NCM_JSON_STRING) return NULL;
    return value->string;
}

double ncm_json_number(const ncm_json *value)
{
    if (!value || value->type != NCM_JSON_NUMBER) return 0.0;
    return value->number;
}

unsigned long long ncm_json_u64(const ncm_json *value)
{
    if (!value) return 0;
    if (value->type == NCM_JSON_NUMBER) {
        if (value->number < 0.0) return 0;
        return (unsigned long long)value->number;
    }
    if (value->type == NCM_JSON_STRING) {
        char *end = NULL;
        unsigned long long result = strtoull(value->string, &end, 10);
        if (end == value->string) return 0;
        return result;
    }
    return 0;
}

char *ncm_json_text(const ncm_json *value)
{
    if (!value) return ncm_strdup("");
    switch (value->type) {
    case NCM_JSON_STRING:
        return ncm_strdup(value->string ? value->string : "");
    case NCM_JSON_NUMBER: {
        if (value->number == floor(value->number) && fabs(value->number) < 1e18) {
            char temp[64];
            snprintf(temp, sizeof(temp), "%lld", (long long)value->number);
            return ncm_strdup(temp);
        }
        char temp[64];
        snprintf(temp, sizeof(temp), "%.17g", value->number);
        return ncm_strdup(temp);
    }
    case NCM_JSON_NULL:
        return ncm_strdup("");
    case NCM_JSON_BOOL:
        return ncm_strdup(value->boolean ? "true" : "false");
    default:
        return NULL;
    }
}

int ncm_json_append_escaped(ncm_buf *out, const char *text)
{
    if (ncm_buf_append_byte(out, '"') != 0) return -1;
    if (text) {
        for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
            unsigned char c = *p;
            switch (c) {
            case '"': if (ncm_buf_append_str(out, "\\\"") != 0) return -1; break;
            case '\\': if (ncm_buf_append_str(out, "\\\\") != 0) return -1; break;
            case '\b': if (ncm_buf_append_str(out, "\\b") != 0) return -1; break;
            case '\f': if (ncm_buf_append_str(out, "\\f") != 0) return -1; break;
            case '\n': if (ncm_buf_append_str(out, "\\n") != 0) return -1; break;
            case '\r': if (ncm_buf_append_str(out, "\\r") != 0) return -1; break;
            case '\t': if (ncm_buf_append_str(out, "\\t") != 0) return -1; break;
            default:
                if (c < 0x20) {
                    if (ncm_buf_printf(out, "\\u%04x", (unsigned)c) != 0) return -1;
                } else if (ncm_buf_append_byte(out, c) != 0) {
                    return -1;
                }
                break;
            }
        }
    }
    return ncm_buf_append_byte(out, '"');
}
