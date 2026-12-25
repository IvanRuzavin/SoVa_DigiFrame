/*
 * UTF-8 helpers for the texts that Telegram and the SoVa app send.
 * Used by both cores: the M33 decodes the JSON, the M85 draws the text.
 */
#ifndef SOVA_UTF8_TEXT_H
#define SOVA_UTF8_TEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Read one character and move *p past it. Malformed bytes give '?'.
 * Never reads past the terminating zero. */
uint32_t utf8_next(const char **p);
/* Write one character (no terminator); returns its length, 1..4 bytes. */
size_t utf8_put(uint32_t cp, char out[4]);
/* Decode a JSON \uXXXX escape; *p points just after the "\u" and is moved
 * past it (and past the second half of a surrogate pair). Control
 * characters and lone surrogates give '?'. False: not four hex digits. */
bool utf8_json_unicode(const char **p, uint32_t *cp);

/* Reduce a message to what the matrix font can show: ASCII and Russian
 * letters, at most max_chars of them. Typographic quotes, dashes and the
 * like become their ASCII look-alikes, anything else '?'. The result has
 * at most 2 bytes per character and is never cut inside one. */
void message_clean(char *dst, size_t capacity, size_t max_chars, const char *src);
/* Upper-case a message_clean() result in place (Latin and Russian). */
void message_upper(char *s);

#endif
