/* Tiny JSON reader for the small, flat messages nest-ha receives over MQTT.
 * Not a general parser: it finds values by key in one object and walks arrays of objects.
 * Inputs are (pointer, length) pairs and need not be NUL-terminated. */
#ifndef NEST_HA_JSON_H
#define NEST_HA_JSON_H

#include <stddef.h>

/* Find "key" at the top level of the object js[0..len). On success sets *val and *vlen to the
 * raw value (strings without quotes, escapes left as-is) and returns its JSON type:
 * 's' string, 'n' number, 'b' true/false, 'z' null, 'o' object, 'a' array; 0 if not found. */
int json_find(const char *js, size_t len, const char *key, const char **val, size_t *vlen);

/* Copy a string value (unescaping \" \\ \/ and dropping other escapes). Returns 0 if found. */
int json_get_str(const char *js, size_t len, const char *key, char *out, size_t cap);

/* Read a number value. Returns 0 if found and numeric. */
int json_get_num(const char *js, size_t len, const char *key, double *out);

/* Iterate the elements of an array a[0..alen) (as returned by json_find, including the
 * brackets). *pos starts at 0. Returns 1 and sets *el and *ellen for each element, 0 at the end. */
int json_array_next(const char *a, size_t alen, size_t *pos, const char **el, size_t *ellen);

/* Append s to out as a JSON string literal (with quotes and escapes). Returns chars written,
 * or -1 if it does not fit. */
int json_put_str(char *out, size_t cap, const char *s);

#endif
