#include "json_lite.h"

#include <stdio.h>
#include <string.h>

static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t')) {
        ++p;
    }
    return p;
}

static const char *skip_string(const char *p)
{
    ++p; /* opening quote */
    while (*p) {
        if (*p == '\\' && p[1]) {
            p += 2;
            continue;
        }
        if (*p++ == '"') {
            break;
        }
    }
    return p;
}

static const char *skip_value(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') {
        return skip_string(p);
    }
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = skip_string(p);
                continue;
            }
            if (*p == '{' || *p == '[') {
                ++depth;
            } else if (*p == '}' || *p == ']') {
                if (--depth == 0) {
                    return p + 1;
                }
            }
            ++p;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') {
        ++p;
    }
    return p;
}

const char *json_member(const char *obj, const char *key)
{
    const char *p = skip_ws(obj);
    size_t len = strlen(key);

    if (!p || *p != '{') {
        return NULL;
    }
    ++p;
    while (*(p = skip_ws(p)) && *p != '}') {
        const char *k;
        size_t klen;
        if (*p != '"') {
            return NULL;
        }
        k = p + 1;
        p = skip_string(p);
        klen = (size_t)((p - 1) - k);
        p = skip_ws(p);
        if (*p != ':') {
            return NULL;
        }
        p = skip_ws(p + 1);
        if (klen == len && strncmp(k, key, len) == 0) {
            return p;
        }
        p = skip_ws(skip_value(p));
        if (*p == ',') {
            ++p;
        } else if (*p != '}') {
            return NULL;
        }
    }
    return NULL;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool json_string(const char *p, char *out, size_t capacity)
{
    size_t used = 0;

    if (!p || !out || !capacity) {
        return false;
    }
    p = skip_ws(p);
    if (*p != '"') {
        return false;
    }
    ++p;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\') {
            c = *p++;
            switch (c) {
            case 'n': case 'r': case 't': c = ' '; break;
            case 'b': case 'f': c = ' '; break;
            case 'u': {
                int v = 0;
                for (int i = 0; i < 4; ++i) {
                    int h = hex_val(p[i]);
                    if (h < 0) {
                        return false;
                    }
                    v = v * 16 + h;
                }
                p += 4;
                c = (v >= 32 && v < 127) ? (char)v : '?';
                break;
            }
            case '"': case '\\': case '/': break;
            default: return false;
            }
        } else if ((unsigned char)c >= 0x80U) {
            /* Skip UTF-8 continuation bytes; show one '?' per character. */
            while (((unsigned char)*p & 0xC0U) == 0x80U) {
                ++p;
            }
            c = '?';
        }
        if (used + 1U >= capacity) {
            return false;
        }
        out[used++] = c;
    }
    if (*p != '"') {
        return false;
    }
    out[used] = '\0';
    return true;
}

bool json_int64(const char *p, int64_t *out)
{
    int64_t v = 0;
    bool neg = false, any = false, quoted = false;

    if (!p || !out) {
        return false;
    }
    p = skip_ws(p);
    if (*p == '"') {
        quoted = true;
        ++p;
    }
    if (*p == '-') {
        neg = true;
        ++p;
    }
    while (*p >= '0' && *p <= '9') {
        if (v > (INT64_MAX - 9) / 10) {
            return false;
        }
        v = v * 10 + (*p++ - '0');
        any = true;
    }
    if (!any || (quoted && *p != '"')) {
        return false;
    }
    *out = neg ? -v : v;
    return true;
}

bool json_escape(const char *s, char *out, size_t capacity)
{
    size_t used = 0;

    if (!s || !out || capacity < 3U) {
        return false;
    }
    out[used++] = '"';
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        char tmp[8];
        const char *add = tmp;
        if (c == '"' || c == '\\') {
            tmp[0] = '\\'; tmp[1] = (char)c; tmp[2] = '\0';
        } else if (c < 0x20U) {
            (void)snprintf(tmp, sizeof(tmp), "\\u%04x", c);
        } else {
            tmp[0] = (char)c; tmp[1] = '\0';
        }
        size_t n = strlen(add);
        if (used + n + 2U > capacity) {
            return false;
        }
        memcpy(out + used, add, n);
        used += n;
    }
    out[used++] = '"';
    out[used] = '\0';
    return true;
}
