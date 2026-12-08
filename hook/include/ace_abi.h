/*
 * ace_abi.h - contract between the flash-resident loader and aceplayer.bin.
 *
 * Shared by hook/loader (position-dependent, XIP at 0x1008F800) and every
 * player image (linked at 0, relocated by the loader at load time).
 * Bump ACE_ABI_VERSION on any incompatible change to the structs below.
 */
#ifndef ACE_ABI_H
#define ACE_ABI_H

#include <stdint.h>

/* 2: ace_player_hdr.checksum, ace_ctx.on_deinit / ldr_private. A loader
 * refuses (stock player) any image whose header version differs. New
 * optional features are added at the END of ace_ctx / ace_api within a
 * version, so a player that ignores them keeps working. */
#define ACE_ABI_VERSION     2u

/* aceplayer.bin file header, at file/image offset 4 (offset 0 holds a
 * 2-byte Thumb branch over the header, so the entry point is offset 0). */
#define ACE_PLAYER_MAGIC    0x50454341u     /* "ACEP" */
#define ACE_PLAYER_HDR_OFF  4u

typedef struct ace_player_hdr {
    uint32_t magic;         /* ACE_PLAYER_MAGIC */
    uint32_t abi_version;   /* ACE_ABI_VERSION */
    uint32_t image_size;    /* bytes of text+rodata+data; image starts at file offset 0 */
    uint32_t bss_size;      /* zero-filled bytes after the image */
    uint32_t reloc_off;     /* file offset of the relocation table (== image_size) */
    uint32_t reloc_count;   /* number of u32 entries: image offsets of words that get += load address;
                               every offset is 4-aligned, >= ACE_PLAYER_HDR_END, <= image_size - 4 */
    uint32_t checksum;      /* ace_checksum() of the whole file with this field read as 0 */
} ace_player_hdr;

#define ACE_PLAYER_HDR_END  (ACE_PLAYER_HDR_OFF + sizeof(ace_player_hdr))  /* 32: no reloc below */

/* Checksum: FNV-1a over the file's little-endian u32 words (the file is a
 * whole number of words), with the checksum word itself taken as 0. */
#define ACE_SUM_SEED        0x811C9DC5u
#define ACE_SUM_PRIME       0x01000193u
#define ACE_SUM_WORD        ((ACE_PLAYER_HDR_OFF + 24u) / 4u)  /* word index of hdr.checksum */

/* Fixed MMI ids. None of these values appears as a literal anywhere in the
 * ROM, ZIMAGE or the 21 DCM overlays (scanned); the loader still checks at
 * run time that the group/screen/timers do not exist before using them. */
#define ACE_GROUP_ID        0x8578u
#define ACE_SCREEN_ID       0x8579u     /* for the player's single screen */
#define ACE_TIMER_CLOSE     0x8578u     /* loader-internal deferred close */
#define ACE_TIMER_PLAYER0   0x8579u     /* free for the player */
#define ACE_TIMER_PLAYER1   0x857Au     /* free for the player */

/* MAUI constants (inferred from call sites, see README "Evidence"). */
#define ACE_GRP_ID_ROOT     5u
#define ACE_KEY_EVENT_DOWN  0u
#define ACE_KEY_EVENT_UP    1u
#define ACE_KEY_LONG_PRESS  2u
#define ACE_KEY_REPEAT      3u
#define ACE_MAX_KEYS        49u         /* key handler table is 0x31 x 4 slots */
#define ACE_LCD_W           240
#define ACE_LCD_H           320

#define ACE_PATH_MAX        260u        /* UCS-2 chars, excluding the terminator */

/* Per-launch context. Lives at the start of the single heap block that also
 * holds the relocated player image; freed by the loader when the player's
 * MMI group is de-initialised (or right after the entry call returns if the
 * player never started UI, or if the group was de-initialised during the
 * entry call). The player must not free it. */
#define ACE_CTX_MAGIC       0x31454341u /* "ACE1" */
#define ACE_CTX_UI_ACTIVE   0x1u

struct ace_api;

typedef struct ace_ctx {
    uint32_t magic;             /* ACE_CTX_MAGIC while the block is live */
    uint32_t flags;             /* ACE_CTX_UI_ACTIVE once ui_begin() succeeded */
    const struct ace_api *api;
    uint8_t *image;             /* load address of the player (offset 0) */
    uint32_t file_size;         /* bytes read from aceplayer.bin */
    uint32_t block_size;        /* bytes allocated (ctx + image + bss) */
    uint32_t pool_max_free;     /* med pool max-alloc value seen before allocating */
    uint16_t menu_id;           /* menu id that invoked the loader (0x2E5) */
    uint16_t drive;             /* drive letter aceplayer.bin was opened from */
    uint16_t path[ACE_PATH_MAX + 1];    /* copy of the selected file's UCS-2 path */
    uint16_t pad;
    /* --- ABI 2 --- */
    void (*on_deinit)(void);    /* optional, set by the player (loader zeroes it); see below */
    void *ldr_private;          /* loader-private: never read or write it */
} ace_ctx;

/* on_deinit: the player's last chance to release what it owns. The loader's
 * group proc calls it once, on the MMI task, when ACE_GROUP_ID is
 * de-initialised (request_exit, END key, history wipe, a failed group entry):
 * after the screen's exit function, BEFORE the loader stops the ACE timers
 * and frees ctx + image. Use it to close files and free mem_alloc() blocks.
 * It must not call ui_begin/request_exit or touch ctx after returning, and
 * it must lie inside the loaded image (the loader ignores it otherwise). It
 * is not called if the player returns from its entry without a group (the
 * player cleans up itself before returning then). Leave it 0 to opt out. */

typedef void (*ace_void_fn)(void);

/* Services exported to the player. Raw firmware entry points are marked
 * [fw]; loader-implemented helpers are marked [ldr]. */
typedef struct ace_api {
    uint32_t abi_version;

    /* [fw] file system (UCS-2 paths) */
    int  (*fs_open)(const uint16_t *path, uint32_t flags);     /* >=0 handle, <0 error; 0x100 = read-only */
    int  (*fs_close)(int handle);
    int  (*fs_read)(int handle, void *buf, uint32_t len, uint32_t *read); /* 0 = ok */
    int  (*fs_get_file_size)(int handle, uint32_t *size);      /* 0 = ok */

    /* [ldr] memory from app-based screen memory (ASM), charged to the current app */
    void    *(*mem_alloc)(uint32_t size);
    void     (*mem_free)(void *p);
    uint32_t (*mem_max_free)(void);

    /* [ldr] UI lifetime: creates+enters ACE_GROUP_ID with ctx as user data.
     * Returns 0 on success; from then on the player owns the UI and the
     * loader ignores the entry's return value. Only valid during the entry
     * call, once, before scrn_enter(). Nonzero on failure (bad call, an
     * ACE id in use, group create or enter failed; after a failed enter the
     * firmware closes the group itself and on_deinit may run). On failure
     * the player should clean up and return nonzero (stock player). */
    int  (*ui_begin)(ace_ctx *ctx);
    /* [ldr] Closes the player's group from a 10 ms timer (never from inside
     * the caller), which de-inits the group and frees ctx+image. Safe to call
     * more than once. Return from the current handler after calling it. */
    void (*request_exit)(void);

    /* [fw] MMI screen / keys / timers */
    int  (*scrn_enter)(uint32_t parent_gid, uint32_t scrn_id, ace_void_fn exit_fn,
                       ace_void_fn entry_fn, uint32_t scrn_type);  /* nonzero = enter and draw */
    void (*set_key_handler)(ace_void_fn fn, uint32_t key, uint32_t event_type);
    void (*start_timer)(uint32_t timer_id, uint32_t ms, ace_void_fn cb);
    void (*stop_timer)(uint32_t timer_id);

    /* [fw]/[ldr] GDI on the active layer */
    void     (*draw_solid_rect)(int x1, int y1, int x2, int y2, uint32_t color);
    int      (*blt_previous)(int x1, int y1, int x2, int y2);
    uint32_t (*color_argb)(uint32_t a, uint32_t r, uint32_t g, uint32_t b);   /* [ldr] */

    uint16_t group_id;          /* ACE_GROUP_ID */
    uint16_t screen_id;         /* ACE_SCREEN_ID */
    uint16_t timer_id[2];       /* ACE_TIMER_PLAYER0/1 */
} ace_api;

/* Player entry (image offset 0, Thumb). Without a successful ui_begin():
 * return 0 if the player finished, any other value makes the loader release
 * everything and run the stock video player instead. After a successful
 * ui_begin() the return value is ignored: the group owns the player. */
typedef int (*ace_player_entry)(const uint16_t *path, const ace_api *api, ace_ctx *ctx);

#endif /* ACE_ABI_H */
