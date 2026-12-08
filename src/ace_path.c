#include "ace_path.h"

static uint16_t fold(uint16_t c) {
    return (c >= 'A' && c <= 'Z') ? (uint16_t)(c + 32) : c;
}

uint32_t ace_ucs2_len(const uint16_t *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

int ace_ucs2_copy(uint16_t *dst, uint32_t cap, const uint16_t *src) {
    uint32_t n = ace_ucs2_len(src);
    if (cap == 0) return -1;
    if (n + 1 > cap) { dst[0] = 0; return -1; }
    for (uint32_t i = 0; i <= n; i++) dst[i] = src[i];
    return 0;
}

/* Index of the '.' starting the extension, or len if none. */
static uint32_t ext_dot(const uint16_t *s, uint32_t len) {
    for (uint32_t i = len; i > 0; i--) {
        uint16_t c = s[i - 1];
        if (c == '.') return i - 1;
        if (c == '\\' || c == '/' || c == ':') break;
    }
    return len;
}

int ace_ucs2_replace_ext(uint16_t *dst, uint32_t cap, const uint16_t *src, const char *ext) {
    uint32_t len = ace_ucs2_len(src);
    uint32_t base = ext_dot(src, len);
    uint32_t elen = 0;
    while (ext[elen]) elen++;
    if (base + 1 + elen + 1 > cap) { if (cap) dst[0] = 0; return -1; }
    for (uint32_t i = 0; i < base; i++) dst[i] = src[i];
    dst[base] = '.';
    for (uint32_t i = 0; i < elen; i++) dst[base + 1 + i] = (uint16_t)(uint8_t)ext[i];
    dst[base + 1 + elen] = 0;
    return 0;
}

int ace_ucs2_on_drive(uint16_t *dst, uint32_t cap, const uint16_t *src, const char *name) {
    if (!src[0] || src[1] != ':') { if (cap) dst[0] = 0; return -1; }
    uint32_t nlen = 0;
    while (name[nlen]) nlen++;
    if (3 + nlen + 1 > cap) { if (cap) dst[0] = 0; return -1; }
    dst[0] = src[0];
    dst[1] = ':';
    dst[2] = '\\';
    for (uint32_t i = 0; i < nlen; i++) dst[3 + i] = (uint16_t)(uint8_t)name[i];
    dst[3 + nlen] = 0;
    return 0;
}

int ace_ucs2_ext_is(const uint16_t *s, const char *ext) {
    uint32_t len = ace_ucs2_len(s);
    uint32_t dot = ext_dot(s, len);
    if (dot == len) return 0;
    uint32_t i = 0;
    for (; ext[i]; i++) {
        if (dot + 1 + i >= len) return 0;
        if (fold(s[dot + 1 + i]) != fold((uint16_t)(uint8_t)ext[i])) return 0;
    }
    return dot + 1 + i == len;
}

uint32_t ace_ucs2_hash(const uint16_t *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        uint16_t c = fold(*s);
        h = (h ^ (c & 0xFFu)) * 16777619u;
        h = (h ^ (c >> 8)) * 16777619u;
    }
    return h;
}
