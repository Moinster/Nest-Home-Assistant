/* Tiny JSON reader; see json.h. */
#include "json.h"

#include <stdlib.h>
#include <string.h>

static size_t skip_ws(const char *s, size_t i, size_t n)
{
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    return i;
}

/* Index just past the string starting at s[i] == '"', or n on error. */
static size_t skip_string(const char *s, size_t i, size_t n)
{
    for (i++; i < n; i++) {
        if (s[i] == '\\') { i++; continue; }
        if (s[i] == '"') return i + 1;
    }
    return n;
}

/* Index just past the value starting at s[i]. */
static size_t skip_value(const char *s, size_t i, size_t n)
{
    int depth = 0;
    if (i >= n) return n;
    if (s[i] == '"') return skip_string(s, i, n);
    if (s[i] != '{' && s[i] != '[') {
        while (i < n && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
               s[i] != ' ' && s[i] != '\n' && s[i] != '\r' && s[i] != '\t') i++;
        return i;
    }
    for (; i < n; i++) {
        if (s[i] == '"') { i = skip_string(s, i, n) - 1; continue; }
        if (s[i] == '{' || s[i] == '[') depth++;
        else if (s[i] == '}' || s[i] == ']') { if (--depth == 0) return i + 1; }
    }
    return n;
}

static int type_of(char c)
{
    switch (c) {
    case '"': return 's';
    case '{': return 'o';
    case '[': return 'a';
    case 't': case 'f': return 'b';
    case 'n': return 'z';
    default: return (c == '-' || (c >= '0' && c <= '9')) ? 'n' : 0;
    }
}

int json_find(const char *js, size_t len, const char *key, const char **val, size_t *vlen)
{
    size_t i = skip_ws(js, 0, len), klen = strlen(key);
    if (i >= len || js[i] != '{') return 0;
    i++;
    while (1) {
        size_t ks, ke, vs, ve;
        i = skip_ws(js, i, len);
        if (i >= len || js[i] != '"') return 0;
        ks = i + 1;
        ke = skip_string(js, i, len) - 1;
        if (ke >= len) return 0;
        i = skip_ws(js, ke + 1, len);
        if (i >= len || js[i] != ':') return 0;
        vs = skip_ws(js, i + 1, len);
        ve = skip_value(js, vs, len);
        if (vs >= len) return 0;
        if (ke - ks == klen && !memcmp(js + ks, key, klen)) {
            int t = type_of(js[vs]);
            if (t == 's') { *val = js + vs + 1; *vlen = ve - vs - 2; }
            else { *val = js + vs; *vlen = ve - vs; }
            return t;
        }
        i = skip_ws(js, ve, len);
        if (i >= len || js[i] != ',') return 0;
        i++;
    }
}

int json_get_str(const char *js, size_t len, const char *key, char *out, size_t cap)
{
    const char *v;
    size_t vl, i, k = 0;
    if (cap == 0 || json_find(js, len, key, &v, &vl) != 's') return -1;
    for (i = 0; i < vl && k + 1 < cap; i++) {
        if (v[i] == '\\' && i + 1 < vl) {
            char e = v[++i];
            if (e == '"' || e == '\\' || e == '/') out[k++] = e;
            else if (e == 'n') out[k++] = ' ';
            else if (e == 'u') i += 4; /* non-ASCII escapes dropped */
            continue;
        }
        out[k++] = v[i];
    }
    out[k] = 0;
    return 0;
}

int json_get_num(const char *js, size_t len, const char *key, double *out)
{
    const char *v;
    size_t vl;
    char tmp[32];
    char *end;
    if (json_find(js, len, key, &v, &vl) != 'n' || vl >= sizeof tmp) return -1;
    memcpy(tmp, v, vl);
    tmp[vl] = 0;
    *out = strtod(tmp, &end);
    return end == tmp ? -1 : 0;
}

int json_array_next(const char *a, size_t alen, size_t *pos, const char **el, size_t *ellen)
{
    size_t i = *pos, e;
    if (i == 0) {
        i = skip_ws(a, 0, alen);
        if (i >= alen || a[i] != '[') return 0;
        i++;
    }
    i = skip_ws(a, i, alen);
    if (i < alen && a[i] == ',') i = skip_ws(a, i + 1, alen);
    if (i >= alen || a[i] == ']') return 0;
    e = skip_value(a, i, alen);
    *el = a + i;
    *ellen = e - i;
    *pos = e;
    return e > i;
}

int json_put_str(char *out, size_t cap, const char *s)
{
    size_t k = 0;
    if (cap < 3) return -1;
    out[k++] = '"';
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20) continue;
        if (c == '"' || c == '\\') { if (k + 2 >= cap) return -1; out[k++] = '\\'; }
        if (k + 1 >= cap) return -1;
        out[k++] = (char)c;
    }
    if (k + 2 > cap) return -1;
    out[k++] = '"';
    out[k] = 0;
    return (int)k;
}
