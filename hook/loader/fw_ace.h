/*
 * fw_ace.h - firmware entry points and globals used by the loader.
 *
 * Firmware: Ace MT6261D, MAUI 11C, dump ace-mt6261-flash-4mb-20261207-mtkclient.bin.
 * Function addresses include the Thumb bit. "V" = verified from the code
 * itself, "I" = inferred from call sites (see hook/README.md, "Evidence").
 */
#ifndef FW_ACE_H
#define FW_ACE_H

#include <stdint.h>

#define FW_FN(type, addr)   ((type)(uintptr_t)(addr))
#define FW_U32(addr)        (*(volatile uint32_t *)(uintptr_t)(addr))

/* --- file manager option dispatch (V: 0x103162D0) --- */
#define FW_FMGR_GLOBAL_EXEC     0xF017AE30u /* fn(menu, path, info), set at boot to 0x102F1A80 */
#define FW_FMGR_CUR_PATH        0xF017AE38u /* path while the global handler runs */
#define FW_FMGR_CUR_INFO        0xF017AE3Cu /* 24-byte info while the global handler runs */

/* --- file system (ROM) --- */
#define FW_FS_OPEN              0x100405DDu /* V: int (const u16 *path, u32 flags) */
#define FW_FS_CLOSE             0x100405E7u /* V: int (int h) */
#define FW_FS_READ              0x1003FFA5u /* V: int (int h, void *buf, u32 len, u32 *rd) -> 0 ok */
#define FW_FS_GET_FILE_SIZE     0x1003E8C7u /* V: int (int h, u32 *size) */
#define FW_FS_GET_DRIVE         0x1005BCE1u /* V: int (u32 type, u32 serial, u32 alt) -> letter */
#define FW_FS_READ_ONLY         0x00000100u
#define FW_FS_WRITE             0x1003DBCDu /* V: int (int h, const void *buf, u32 len, u32 *wr); -45 on a read-only handle */
#define FW_FS_SEEK              0x10059F99u /* V: int (int h, s32 off, whence) -> 0x1003F7B0 */
#define FW_FS_SEEK_END          2u          /* V: 0x1003F7B0 whence 0 begin, 1 cur (+92), 2 end (+68 = size) */
#define FW_FS_CREATE            0x00010000u /* I: open or create; 5 FS_Open sites, 4 of them followed by FS_Write */
#define FW_FS_DRIVE_V_REMOVABLE 0x10u       /* type mask 0x7C: 4 sys, 8 normal, 0x10 removable */
#define FW_FS_NO_ALT_DRIVE      0x1u

/* --- App-based screen memory (applib_mem_ap / ASM), ZIMAGE behind ALICE thunks ---
 * ZIMAGE addresses are real run-time addresses (IDB address - 0x3500).
 * The med ext pool (*0xF016F768) is NOT used: it is 0 while the file
 * manager runs (on-device log), it only exists while a media app holds it. */
#define FW_ASM_ALLOC            0x10338A10u /* V: void *(app_id, size, flags=0, 0, line) -> 0xF0355E60:
                                               app 0 = current app *(u16 *)0xF00D9D28; app must be a
                                               screen-tree node (0xF035E854) else 0; mutex held; size+32
                                               from ADM *FW_ASM_POOL (0xF0355D20); block+32 returned, 0 on
                                               failure. Stock video 0x1039A86C: (38122, 30720, 0, 0, 4565) */
#define FW_ASM_FREE             0x103387E8u /* V: void (app_id, ptr, 0, line) -> 0xF034F72C -> unlink +
                                               ADM free (0xF0385590); ptr must be live (no double free) */
#define FW_ASM_CUR_APP          0xF00D9D28u /* V: u16 current app id (app 0 resolves to it) */
#define FW_ASM_POOL             0xF00DABB8u /* V: u32 holding the ASM ADM pool control pointer */
#define FW_ASM_HDR              32u         /* V: per-block header; max alloc = max_free - 32 (0xF0391D34) */
#define FW_ADM_MAX_FREE         0x1005B131u /* V: u32 (pool) -> pool[2]; asserts unless pool[0] is the magic */
#define FW_ADM_MAGIC            0x20101027u /* V: pool[0] */

/* --- MMI framework (ALICE thunks into ZIMAGE) ---
 * The 0x103387xx..0x10338Axx thunks are ARM "LDR PC,[PC,#-4]" stubs (04 F0 1F E5):
 * call them at the EVEN address (ARM state). Setting the Thumb bit crashed the phone
 * (on-device log 2026-12-08: reboot inside FW_ASM_ALLOC). ASM_ALLOC/FREE above too. */
#define FW_GROUP_CREATE         0x10338970u /* I: (parent, gid, proc, user_data) -> gid, 0 on failure (V: 0xF0367F44) */
#define FW_GROUP_ENTER          0x10338978u /* I: (gid, flag=1) -> gid, 0 on failure; on failure it calls
                                               group_close(gid) itself (V: 0xF0364600, 0xF036464E) */
#define FW_GROUP_CLOSE          0x103389D8u /* I: (gid) */
#define FW_NODE_EXISTS          0x103389F8u /* I: (id) -> nonzero if group/screen exists */
#define FW_ACTIVE_GROUP         0x10338988u /* I: () -> id of the active group (ZIMAGE IDB 0xF0358E24 = real +0x3500) */
#define FW_SCRN_ENTER           0x10338A98u /* I: BOOL (parent, scrn, exit_fn, entry_fn, type) */
#define FW_SET_KEY_HANDLER      0x103766A1u /* V: (fn, key, type) -> 0x1035EC44 */
#define FW_GET_KEY_HANDLER      0x10377AA1u /* V: fn (key < 49, type < 4) from table 0xF0140428 + 16*key + 4*type */
#define FW_START_TIMER          0x1037CA01u /* I: (id, ms, cb) */
#define FW_STOP_TIMER           0x102F73F5u /* I: (id) */
#define FW_TIMER_EXISTS         0x1037A531u /* V: BOOL (id) */
#define FW_EVT_GROUP_DEINIT     15u         /* I: group proc event id; user_data at evt+4 */

/* --- GDI (ROM) --- */
#define FW_GDI_DRAW_SOLID_RECT  0x10035A05u /* I: (x1, y1, x2, y2, color) on the active layer */
#define FW_GDI_BLT_PREVIOUS     0x1003A381u /* V: (x1, y1, x2, y2) */
#define FW_GDI_COLOR_FN         0xF00E3AE4u /* I: u32 holding color fn(a, r, g, b) */
#define FW_GDI_ACT_LAYER        0xF00E3AE0u /* V: u32 holding the active gdi layer struct pointer */
#define FW_GDI_LAYER_W_OFF      4u          /* V: u16 width  (gdi_layer_clear 0x1003C7FC) */
#define FW_GDI_LAYER_H_OFF      6u          /* V: u16 height */
#define FW_GDI_LAYER_BPP_OFF    10u         /* V: u8 bits per pixel (16/24/32 switch) */
#define FW_GDI_LAYER_BUF_OFF    32u         /* V: frame buffer pointer (gdi_draw_point16 0x100501AC) */
#define FW_GDI_LAYER_CLIP_OFF   40u         /* V: s16 clip x1, y1, x2, y2 (0x10035CF4) */
#define FW_GDI_ACT_LCD          0xF0126D44u /* V: u32 holding the active lcd struct; blt_previous uses */
#define FW_GDI_LCD_BASE_OFF     4u          /*    +4 (base layer) when the blt layers +20..+32 are all 0 */
#define FW_GDI_LCD_BLT_OFF      20u

#endif /* FW_ACE_H */
