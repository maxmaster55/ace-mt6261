/*
 * ace_log.h - one-line diagnostic log for the loader_diag build and the
 * diagnostic/real players (shared so all write the same, parseable format).
 * The normal loader does not include it and logs nothing.
 *
 * ace_log(drv, tag, text, a, b) appends "tag [text] aaaaaaaa bbbbbbbb\r\n" to
 * <drv>:\acelog.txt (drv is normally the video's drive, i.e. the card).
 * Every line is its own FS_Open(FS_CREATE) / FS_GetFileSize / FS_Seek(end) /
 * FS_Write / FS_Close, so a hang or reset right after it still leaves the
 * line on the card. Once the file has reached ACE_LOG_MAX_BYTES nothing more
 * is written (delete the file to start over), so a forgotten diagnostic
 * build cannot fill the card. No state: usable from flash code without
 * .data/.bss. text is UCS-2 (may be NULL); non-ASCII characters are written
 * as '?', at most 56 of them.
 *
 * Needs fw_ace.h for the FS entry points.
 */
#ifndef ACE_LOG_H
#define ACE_LOG_H

#include <stddef.h>
#include <stdint.h>
#include "fw_ace.h"

#define ACE_LOG_MAX_BYTES   (16u * 1024u)

/* Writes ' ' and v as 8 lower-case hex digits at d; returns the end. */
static char *__attribute__((noinline)) ace_log_hex(char *d, uint32_t v)
{
    *d++ = ' ';
    for (int sh = 28; sh >= 0; sh -= 4) {
        uint32_t x = (v >> sh) & 15u;
        *d++ = (char)(x + (x < 10u ? '0' : 'a' - 10u));
    }
    return d;
}

static void __attribute__((noinline))
ace_log(uint32_t drv, const char *tag, const uint16_t *text, uint32_t a, uint32_t b)
{
    typedef int (*open_fn)(const uint16_t *, uint32_t);
    typedef int (*size_fn)(int, uint32_t *);
    typedef int (*seek_fn)(int, int32_t, uint32_t);
    typedef int (*write_fn)(int, const void *, uint32_t, uint32_t *);
    typedef int (*close_fn)(int);
    static const char k_log[] = "?:\\acelog.txt";
    uint16_t name[sizeof(k_log)];
    char line[96];
    uint32_t n = 0, size = ACE_LOG_MAX_BYTES;

    drv &= ~0x20u;                      /* upper case */
    if (drv - 'A' > (uint32_t)('Z' - 'A'))
        return;
    for (uint32_t i = 0; i < sizeof(k_log); i++)
        name[i] = (uint8_t)k_log[i];
    name[0] = (uint16_t)drv;
    int h = FW_FN(open_fn, FW_FS_OPEN)(name, FW_FS_CREATE);
    if (h < 0)
        return;
    if (FW_FN(size_fn, FW_FS_GET_FILE_SIZE)(h, &size) == 0 && size < ACE_LOG_MAX_BYTES) {
        while (*tag)
            line[n++] = *tag++;
        line[n++] = ' ';
        for (uint32_t i = 0; text != NULL && text[i] != 0 && i < 56; i++)
            line[n++] = text[i] < 0x80u ? (char)text[i] : '?';
        char *end = ace_log_hex(ace_log_hex(line + n, a), b);
        *end++ = '\r';
        *end++ = '\n';
        uint32_t wr;
        FW_FN(seek_fn, FW_FS_SEEK)(h, 0, FW_FS_SEEK_END);
        FW_FN(write_fn, FW_FS_WRITE)(h, line, (uint32_t)(end - line), &wr);
    }
    FW_FN(close_fn, FW_FS_CLOSE)(h);
}

#define ACE_LOG(drv, tag, text, a, b) \
    ace_log((uint32_t)(drv), (tag), (text), (uint32_t)(a), (uint32_t)(b))

#endif
