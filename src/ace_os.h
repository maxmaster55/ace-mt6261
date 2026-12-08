/*
 * ace_os.h - firmware entry points the player calls directly.
 *
 * Everything the loader's ace_api table (hook/include/ace_abi.h) covers goes
 * through the table: FS open/close/read/size, memory, UI lifetime, screen,
 * keys, timers, rect fill, blt_previous, colour. This header holds only what
 * the table lacks. Each entry cites the evidence; "V" = read from the code,
 * "I" = inferred from call sites (same convention as hook/README.md).
 *
 * All addresses are Thumb functions in plain ROM (< 0x10212000) or ALICE,
 * so the pointer value carries bit 0. Integer constants, not symbols, so the
 * player image gets no relocation for them.
 */
#ifndef ACE_OS_H
#define ACE_OS_H

#include <stdint.h>

#define ACE_OS_FN(type, addr) ((type)(uintptr_t)((addr) | 1u))

/* FS_Seek(handle, int32 offset, whence) -> new position (>= 0) or error (< 0).
 * 0x10059F98: PUSH {R3-R5,LR}; STR R2,[SP] (whence); R2:R3 = sign-extended
 * offset; BL 0x1003F7B0 (64-bit seek core); maps a position >= 2^31 to -37.
 * The core 0x1003F7B0 takes (h, -, int64 off, whence) - V. */
typedef int (*ace_fs_seek_fn)(int handle, int32_t offset, int whence);
#define ACE_FS_Seek         ACE_OS_FN(ace_fs_seek_fn, 0x10059F98u)
#define ACE_FS_SEEK_BEGIN   0

/* FS_Write(handle, buf, len, &written) -> 0 ok, < 0 error.
 * 0x1003DBCC -> 0x1003FFC0 (fails with -45 when the handle is FS_READ_ONLY,
 * flag 0x100); same shape as FS_Read 0x1003FFA4 - V. */
typedef int (*ace_fs_write_fn)(int handle, const void *buf, uint32_t len, uint32_t *written);
#define ACE_FS_Write        ACE_OS_FN(ace_fs_write_fn, 0x1003DBCCu)

/* FS_Open flags (MAUI fs_gprot.h values; usage counts from the 108 FS_Open
 * call sites: 0x100 x11 read-only file, 0x900 x9 dir, 0x20000 x7, 0x10000 x5) - I. */
#define ACE_FS_READ_ONLY     0x00000100u
#define ACE_FS_CREATE_ALWAYS 0x00020000u

/* 32 kHz free-running counter (reads 0xA0180104). 0x1004545C: LDR R0,=0xA0180100;
 * LDR R0,[R0,#4]; BX LR. The firmware's ms delay 0x1003B5CC polls it and
 * converts with x125/4096 (= 1000/32768) - V. */
typedef uint32_t (*ace_ticks32k_fn)(void);
#define ACE_GetTicks32k     ACE_OS_FN(ace_ticks32k_fn, 0x1004545Cu)

/* Active GDI layer: gdi_act_layer = *(gdi_layer_struct **)0xF00E3AE0.
 * Field offsets from gdi_layer_clear 0x1003C7FC (bpp switch 16/24/32 at +10,
 * buffer at +32, width/height u16 at +4/+6, buffer size at +308),
 * gdi_draw_point16 0x100501AC (buf[+32][y * w(+4) + x] = c) and
 * gdi_layer_reset_clip 0x10035CF4 (clip x1,y1,x2,y2 s16 at +40..+46) - V.
 * The player renders straight into this buffer, then calls blt_previous. */
#define ACE_GDI_ACT_LAYER_PTR   0xF00E3AE0u
#define ACE_GDI_LAYER_W(l)      (*(const volatile uint16_t *)((uintptr_t)(l) + 4))
#define ACE_GDI_LAYER_H(l)      (*(const volatile uint16_t *)((uintptr_t)(l) + 6))
#define ACE_GDI_LAYER_BPP(l)    (*(const volatile uint8_t *)((uintptr_t)(l) + 10))
#define ACE_GDI_LAYER_BUF(l)    (*(uint16_t *const volatile *)((uintptr_t)(l) + 32))

static inline const void *ace_gdi_active_layer(void) {
    return *(const void *const volatile *)ACE_GDI_ACT_LAYER_PTR;
}

/* MMI key codes (MAUI mmi_keypads_enum). From 0x103766A0/0x1037AB88/0x1037B5F8
 * call-site immediates: 0..9 registered in sequence, 10/11 paired (LSK/RSK),
 * 13/14/15/16 registered together with repeat handlers (arrows), 18 special-
 * cased by the core 0x1035EC44 (END-down never NULL), stock player dcm_17
 * shares handlers 22+21 (vol up / #) and 23+20 (vol down / *) and puts
 * play/pause on 12, 24 and 30 - I (order), V (the 18 special case). */
enum {
    ACE_MMI_KEY_0 = 0, ACE_MMI_KEY_1, ACE_MMI_KEY_2, ACE_MMI_KEY_3, ACE_MMI_KEY_4,
    ACE_MMI_KEY_5, ACE_MMI_KEY_6, ACE_MMI_KEY_7, ACE_MMI_KEY_8, ACE_MMI_KEY_9,
    ACE_MMI_KEY_LSK = 10, ACE_MMI_KEY_RSK = 11, ACE_MMI_KEY_CSK = 12,
    ACE_MMI_KEY_UP = 13, ACE_MMI_KEY_DOWN = 14, ACE_MMI_KEY_LEFT = 15, ACE_MMI_KEY_RIGHT = 16,
    ACE_MMI_KEY_SEND = 17, ACE_MMI_KEY_END = 18, ACE_MMI_KEY_CLEAR = 19,
    ACE_MMI_KEY_STAR = 20, ACE_MMI_KEY_POUND = 21, ACE_MMI_KEY_VOL_UP = 22, ACE_MMI_KEY_VOL_DOWN = 23,
    ACE_MMI_KEY_24 = 24,   /* stock player: play/pause (camera/side key?) */
    ACE_MMI_KEY_ENTER = 30 /* stock player: play/pause */
};

#endif
