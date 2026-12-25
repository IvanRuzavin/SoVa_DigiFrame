#include "utf8_text.h"

uint32_t utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp, min;
    int i, extra;

    if (s[0] < 0x80U) {
        *p += s[0] ? 1 : 0;
        return s[0];
    }
    if ((s[0] & 0xE0U) == 0xC0U) {
        extra = 1; cp = s[0] & 0x1FU; min = 0x80U;
    } else if ((s[0] & 0xF0U) == 0xE0U) {
        extra = 2; cp = s[0] & 0x0FU; min = 0x800U;
    } else if ((s[0] & 0xF8U) == 0xF0U) {
        extra = 3; cp = s[0] & 0x07U; min = 0x10000U;
    } else {
        ++*p;
        return '?';
    }
    for (i = 1; i <= extra; ++i) {
        if ((s[i] & 0xC0U) != 0x80U) {      /* cut short (or the end) */
            *p += i;
            return '?';
        }
        cp = (cp << 6) | (s[i] & 0x3FU);
    }
    *p += extra + 1;
    if (cp < min || cp > 0x10FFFFU || (cp >= 0xD800U && cp <= 0xDFFFU)) {
        return '?';
    }
    return cp;
}

size_t utf8_put(uint32_t cp, char out[4])
{
    if (cp < 0x80U) {
        out[0] = (char)cp;
        return 1U;
    }
    if (cp < 0x800U) {
        out[0] = (char)(0xC0U | (cp >> 6));
        out[1] = (char)(0x80U | (cp & 0x3FU));
        return 2U;
    }
    if (cp < 0x10000U) {
        out[0] = (char)(0xE0U | (cp >> 12));
        out[1] = (char)(0x80U | ((cp >> 6) & 0x3FU));
        out[2] = (char)(0x80U | (cp & 0x3FU));
        return 3U;
    }
    out[0] = (char)(0xF0U | (cp >> 18));
    out[1] = (char)(0x80U | ((cp >> 12) & 0x3FU));
    out[2] = (char)(0x80U | ((cp >> 6) & 0x3FU));
    out[3] = (char)(0x80U | (cp & 0x3FU));
    return 4U;
}

static bool hex4(const char *p, uint32_t *out)
{
    uint32_t v = 0;
    int i;

    for (i = 0; i < 4; ++i) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return false;
    }
    *out = v;
    return true;
}

bool utf8_json_unicode(const char **p, uint32_t *cp)
{
    uint32_t v, low;

    if (!hex4(*p, &v)) {
        return false;
    }
    *p += 4;
    if (v >= 0xD800U && v <= 0xDBFFU && (*p)[0] == '\\' && (*p)[1] == 'u' &&
        hex4(*p + 2, &low) && low >= 0xDC00U && low <= 0xDFFFU) {
        *p += 6;
        v = 0x10000U + ((v - 0xD800U) << 10) + (low - 0xDC00U);
    } else if (v < 0x20U || (v >= 0xD800U && v <= 0xDFFFU)) {
        v = '?';
    }
    *cp = v;
    return true;
}

/* What phone keyboards put in place of plain punctuation. 0 = drop it. */
static uint32_t displayable(uint32_t cp)
{
    if (cp < 0x20U) return ' ';
    if (cp < 0x7FU) return cp;
    if ((cp >= 0x410U && cp <= 0x44FU) || cp == 0x401U || cp == 0x451U) return cp;
    switch (cp) {
    case 0xA0U: case 0x202FU:                              return ' ';
    case 0xABU: case 0xBBU:                                /* << >> */
    case 0x201CU: case 0x201DU: case 0x201EU:              return '"';
    case 0x2018U: case 0x2019U:                            return '\'';
    case 0x2010U: case 0x2011U: case 0x2012U:
    case 0x2013U: case 0x2014U: case 0x2212U:              return '-';
    case 0x2026U:                                          return '.';
    case 0x200BU: case 0x200DU: case 0xFE0FU: case 0xFEFFU: return 0U;
    default:                                               return '?';
    }
}

void message_clean(char *dst, size_t capacity, size_t max_chars, const char *src)
{
    size_t used = 0, chars = 0;

    if (!dst || !capacity) {
        return;
    }
    while (src && *src && chars < max_chars) {
        uint32_t cp = utf8_next(&src);
        uint32_t c = displayable(cp);
        /* An ellipsis character is three dots. */
        size_t repeat = cp == 0x2026U ? 3U : 1U;

        for (; c && repeat && chars < max_chars; --repeat, ++chars) {
            char buf[4];
            size_t i, n = utf8_put(c, buf);

            if (used + n >= capacity) {
                dst[used] = '\0';
                return;
            }
            for (i = 0; i < n; ++i) {
                dst[used++] = buf[i];
            }
        }
    }
    dst[used] = '\0';
}

void message_upper(char *s)
{
    while (*s) {
        const char *next = s;
        uint32_t cp = utf8_next(&next);

        /* Each pair has the same encoded length, so in place is safe. */
        if (cp >= 'a' && cp <= 'z') (void)utf8_put(cp - 32U, s);
        else if (cp >= 0x430U && cp <= 0x44FU) (void)utf8_put(cp - 32U, s);
        else if (cp == 0x451U) (void)utf8_put(0x401U, s);
        s += next - s;
    }
}
