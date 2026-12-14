/*
 * Allocation-free JSON helpers for the small Firebase replies.
 * Keys are matched only among the direct members of the given object.
 */
#ifndef SOVA_JSON_LITE_H
#define SOVA_JSON_LITE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pointer to the value of obj[key], or NULL. obj points at '{'. */
const char *json_member(const char *obj, const char *key);
/* Decode a JSON string value (p at '"') into out. \uXXXX outside ASCII
 * becomes '?', since the matrix font is ASCII only. */
bool json_string(const char *p, char *out, size_t capacity);
/* Parse an integer that may be a bare number or a quoted one ("12"). */
bool json_int64(const char *p, int64_t *out);
/* Write s as a JSON string literal (with quotes) into out. */
bool json_escape(const char *s, char *out, size_t capacity);

#endif
