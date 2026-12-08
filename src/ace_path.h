#ifndef ACE_PATH_H
#define ACE_PATH_H

/* UCS-2 (MAUI WCHAR) path helpers. Portable; paths look like L"E:\\Videos\\a.mp4". */

#include <stdint.h>

#define ACE_UCS2_PATH_CAP 261   /* UCS-2 code units incl. terminator (MAUI FS limit 260 + NUL) */

uint32_t ace_ucs2_len(const uint16_t *s);

/* Copy with truncation check. Returns 0, or -1 if src does not fit (dst = ""). */
int ace_ucs2_copy(uint16_t *dst, uint32_t cap, const uint16_t *src);

/* dst = src with its extension (after the last '.' of the last path component)
 * replaced by ASCII `ext` (without dot), or appended if there is none.
 * Returns 0, or -1 if it does not fit. */
int ace_ucs2_replace_ext(uint16_t *dst, uint32_t cap, const uint16_t *src, const char *ext);

/* dst = "<drive>:\<ASCII name>" using the drive of src ("E:\..."); -1 if src has no drive. */
int ace_ucs2_on_drive(uint16_t *dst, uint32_t cap, const uint16_t *src, const char *name);

/* Case-insensitive (ASCII) compare of the extension of s with `ext` (no dot). */
int ace_ucs2_ext_is(const uint16_t *s, const char *ext);

/* FNV-1a over the path, ASCII letters folded to lower case (FAT is case-insensitive). */
uint32_t ace_ucs2_hash(const uint16_t *s);

#endif
