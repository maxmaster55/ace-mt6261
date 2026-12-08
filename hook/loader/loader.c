/*
 * loader.c - stage-1 hook for the Ace MT6261D file manager "Play" option.
 *
 * Executes in place from NOR at 0x1008F800 (2 KB that used to be black pixel
 * rows 314-318 of the raw boot logo). It is reached through the file
 * manager's option table at 0x10100A44, whose entry for menu 0x8577 is
 * re-pointed to {0x2E5 (video "Play"), ace_loader_exec, 0}.
 *
 * No writable data: all state lives in the heap block (ace_ctx + image),
 * plus a launch record on run_ace()'s stack while the player's entry runs.
 * Every failure path ends in run_stock(), which repeats exactly what
 * 0x103162D0 does for a menu id without a table entry.
 *
 * Built with -DACE_LDR_LOG this is loader_diag.bin: same behaviour, plus one
 * log line per step (see ldr_log below).
 */
#include <stddef.h>
#include "ace_abi.h"
#include "fw_ace.h"

#define ACE_MAX_FILE        (1024u * 1024u)
#define ACE_CTX_SIZE        ((sizeof(ace_ctx) + 7u) & ~7u)
#define CLOSE_DELAY_MS      10u
#define CLOSE_RETRY_MS      200u

_Static_assert(offsetof(ace_player_hdr, checksum) / 4u + ACE_PLAYER_HDR_OFF / 4u == ACE_SUM_WORD,
               "ACE_SUM_WORD must index hdr.checksum");

/* run_ace() results; nonzero means "run the stock player". Logged as "stock". */
enum {
    ACE_OK = 0,
    ACE_ERR_NO_PATH = 1,
    ACE_ERR_OPEN,           /* no aceplayer.bin on any candidate drive */
    ACE_ERR_HEADER,         /* size query, header read or header check failed */
    ACE_ERR_POOL,           /* ASM pool missing/corrupt or max-free too small */
    ACE_ERR_ALLOC,
    ACE_ERR_READ,
    ACE_ERR_RELOC,
    ACE_ERR_CHECKSUM,
    ACE_ERR_PLAYER = 0x100  /* | the player's own nonzero return (no UI started) */
};

/* Lives on run_ace()'s stack for the duration of the player's entry call;
 * ctx->ldr_private points at it only during that call. It records what
 * happened to the group, so run_ace() never has to guess whether ctx is
 * still owned by someone else. */
typedef struct ldr_launch {
    uint8_t grouped;        /* group created with ctx as user data */
    uint8_t deinit;         /* the group was de-initialised during the entry call */
} ldr_launch;

typedef int  (*fs_open_fn)(const uint16_t *, uint32_t);
typedef int  (*fs_close_fn)(int);
typedef int  (*fs_read_fn)(int, void *, uint32_t, uint32_t *);
typedef int  (*fs_size_fn)(int, uint32_t *);
typedef int  (*fs_drive_fn)(uint32_t, uint32_t, uint32_t);
typedef void *(*asm_alloc_fn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef void (*asm_free_fn)(uint32_t, void *, uint32_t, uint32_t);
typedef uint32_t (*adm_max_fn)(void *);
typedef void (*fmgr_exec_fn)(int, const uint16_t *, void *);
typedef int  (*id_query_fn)(uint32_t);
typedef void (*id_fn)(uint32_t);
typedef uint32_t (*group_create_fn)(uint32_t, uint32_t, int (*)(void *), void *);
typedef uint32_t (*group_enter_fn)(uint32_t, uint32_t);
typedef void (*timer_start_fn)(uint32_t, uint32_t, ace_void_fn);
typedef uint32_t (*color_fn)(uint32_t, uint32_t, uint32_t, uint32_t);

typedef struct mmi_evt {
    uint16_t evt_id;
    uint16_t size;
    void *user_data;
} mmi_evt;

/* --------------------------------------------------------- diagnostic log */

/* With ACE_LDR_LOG every step appends one line to <drive>:\acelog.txt
 * (include/ace_log.h); <drive> is the video's drive. The normal build logs
 * nothing. */
#ifdef ACE_LDR_LOG
#include "ace_log.h"
/* Register-only wrapper: most lines carry no text, and a 5th argument costs
 * a stack store at every call site (the diag build is tight on 2 KB). */
static void __attribute__((noinline)) ldr_log(uint32_t drv, const char *tag, uint32_t a, uint32_t b)
{
    ace_log(drv, tag, NULL, a, b);
}
#define LDR_LOG(drv, tag, a, b)          ldr_log((uint32_t)(drv), (tag), (uint32_t)(a), (uint32_t)(b))
#define LDR_LOG_TEXT(drv, tag, text, a, b) ACE_LOG(drv, tag, text, a, b)
#else
#define LDR_LOG(drv, tag, a, b)          ((void)0)
#define LDR_LOG_TEXT(drv, tag, text, a, b) ((void)0)
#endif

/* ------------------------------------------------------------------ memory */

/* Blocks come from the app-based screen memory (ASM) that stock apps use for
 * their big buffers, charged to the current app (app id 0). It is MMI-side
 * and guarded by its own mutex, so no IRQ masking (which would be wrong
 * around a mutex). The med ext pool is not usable: it does not exist while
 * the file manager is in front. */
static uint32_t *asm_pool(void)
{
    uint32_t *pool = (uint32_t *)(uintptr_t)FW_U32(FW_ASM_POOL);
    if (pool == NULL || pool[0] != FW_ADM_MAGIC)
        return NULL;
    return pool;
}

static void ldr_mem_free(void *p)
{
    if (p != NULL)
        FW_FN(asm_free_fn, FW_ASM_FREE)(0, p, 0, 0);
}

static void *ldr_mem_alloc(uint32_t size)
{
    if (size == 0 || asm_pool() == NULL)
        return NULL;
    void *p = FW_FN(asm_alloc_fn, FW_ASM_ALLOC)(0, size, 0, 0, 0);
    if (((uintptr_t)p & 3u) != 0) {     /* never expected; refuse rather than misalign code */
        ldr_mem_free(p);
        p = NULL;
    }
    return p;
}

static uint32_t ldr_mem_max_free(void)
{
    uint32_t *pool = asm_pool();
    uint32_t max = pool ? FW_FN(adm_max_fn, FW_ADM_MAX_FREE)(pool) : 0;
    return max > FW_ASM_HDR ? max - FW_ASM_HDR : 0;
}

/* ---------------------------------------------------------- UI lifetime */

static void stop_ace_timers(void)
{
    id_fn stop = FW_FN(id_fn, FW_STOP_TIMER);
    stop(ACE_TIMER_CLOSE);
    stop(ACE_TIMER_PLAYER0);
    stop(ACE_TIMER_PLAYER1);
}

static void free_ctx(ace_ctx *ctx)
{
    ctx->magic = 0;
    ldr_mem_free(ctx);
}

/* Group proc, in flash so it can free the block that holds the player.
 * DEINIT: the player's on_deinit (if it lies inside the block), then the
 * ACE timers, then the block - unless the player's entry call is still on
 * the stack (ctx->ldr_private set): run_ace() frees it when the entry
 * returns, so no code ever runs from a freed block. */
static int ldr_group_proc(void *evt_ptr)
{
    mmi_evt *evt = evt_ptr;
    if (evt->evt_id == FW_EVT_GROUP_DEINIT) {
        ace_ctx *ctx = evt->user_data;
        int live = ctx != NULL && ctx->magic == ACE_CTX_MAGIC;
        if (live) {
            ace_void_fn fn = ctx->on_deinit;
            ctx->on_deinit = NULL;
            if ((uintptr_t)fn - (uintptr_t)ctx->image < ctx->block_size - ACE_CTX_SIZE)
                fn();
        }
        stop_ace_timers();
        if (live) {
            ldr_launch *rec = ctx->ldr_private;
            if (rec != NULL)
                rec->deinit = 1;
            else
                free_ctx(ctx);
        }
    }
    return 0;
}

/* Deferred close: group_close() from a timer, retried (bounded) while the
 * group still exists, e.g. when the framework was mid-transition. The
 * DEINIT stops ACE_TIMER_CLOSE, so a retry never outlives the group. No
 * writable state, so the attempt number is which callback the timer runs. */
#define CLOSE_TRIES 4u
static const ace_void_fn k_close_chain[CLOSE_TRIES];

static void ldr_close_step(uint32_t n)
{
    FW_FN(id_fn, FW_GROUP_CLOSE)(ACE_GROUP_ID);
    if (n + 1u < CLOSE_TRIES && FW_FN(id_query_fn, FW_NODE_EXISTS)(ACE_GROUP_ID))
        FW_FN(timer_start_fn, FW_START_TIMER)(ACE_TIMER_CLOSE, CLOSE_RETRY_MS, k_close_chain[n + 1u]);
}

static void ldr_close_cb0(void) { ldr_close_step(0); }
static void ldr_close_cb1(void) { ldr_close_step(1); }
static void ldr_close_cb2(void) { ldr_close_step(2); }
static void ldr_close_cb3(void) { ldr_close_step(3); }
static const ace_void_fn k_close_chain[CLOSE_TRIES] = {
    ldr_close_cb0, ldr_close_cb1, ldr_close_cb2, ldr_close_cb3,
};

static void ldr_request_exit(void)
{
    FW_FN(id_fn, FW_STOP_TIMER)(ACE_TIMER_CLOSE);
    FW_FN(timer_start_fn, FW_START_TIMER)(ACE_TIMER_CLOSE, CLOSE_DELAY_MS, ldr_close_cb0);
}

/* One bit per ACE id already in use: 0 group, 1 screen, 2..4 timers. */
static uint32_t ids_in_use(void)
{
    _Static_assert(ACE_SCREEN_ID == ACE_GROUP_ID + 1 && ACE_TIMER_PLAYER0 == ACE_TIMER_CLOSE + 1 &&
                   ACE_TIMER_PLAYER1 == ACE_TIMER_CLOSE + 2, "ACE ids must be consecutive");
    uint32_t busy = 0;
    for (uint32_t i = 0; i < 2; i++)
        busy |= FW_FN(id_query_fn, FW_NODE_EXISTS)(ACE_GROUP_ID + i) ? 1u << i : 0u;
    for (uint32_t i = 0; i < 3; i++)
        busy |= FW_FN(id_query_fn, FW_TIMER_EXISTS)(ACE_TIMER_CLOSE + i) ? 4u << i : 0u;
    return busy;
}

/* group_create/group_enter return the gid, 0 on failure (ZIMAGE 0xF0367F44 /
 * 0xF0364600). A failed enter closes the group itself (0xF036464E ->
 * group_close), so from a successful create on, only the group's DEINIT may
 * release ctx: rec->grouped tells run_ace() so. (ctx itself stays valid
 * until the entry call returns, see ldr_group_proc.) */
static int ldr_ui_begin(ace_ctx *ctx)
{
    if (ctx == NULL || ctx->magic != ACE_CTX_MAGIC || (ctx->flags & ACE_CTX_UI_ACTIVE) ||
        ctx->ldr_private == NULL)
        return -1;
    ldr_launch *rec = ctx->ldr_private;
    uint32_t busy = ids_in_use();
    uint32_t gid = 0;
    if (busy == 0 &&
        FW_FN(group_create_fn, FW_GROUP_CREATE)(ACE_GRP_ID_ROOT, ACE_GROUP_ID, ldr_group_proc, ctx) != 0) {
        rec->grouped = 1;
        gid = FW_FN(group_enter_fn, FW_GROUP_ENTER)(ACE_GROUP_ID, 1);
    }
    /* a: ids in use (bit 0 group, 1 screen, 2..4 timers) | group created << 8,
     * b: group_enter result (the gid; 0 = not entered) */
    LDR_LOG(ctx->drive, "ui", busy | ((uint32_t)rec->grouped << 8), gid);
    if (gid == 0)
        return -1;
    ctx->flags |= ACE_CTX_UI_ACTIVE;
    return 0;
}

static uint32_t ldr_color_argb(uint32_t a, uint32_t r, uint32_t g, uint32_t b)
{
    color_fn fn = (color_fn)(uintptr_t)FW_U32(FW_GDI_COLOR_FN);
    if (fn != NULL)
        return fn(a, r, g, b);
    return ((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3);     /* RGB565 */
}

static const ace_api k_api = {
    .abi_version      = ACE_ABI_VERSION,
    .fs_open          = (void *)FW_FS_OPEN,
    .fs_close         = (void *)FW_FS_CLOSE,
    .fs_read          = (void *)FW_FS_READ,
    .fs_get_file_size = (void *)FW_FS_GET_FILE_SIZE,
    .mem_alloc        = ldr_mem_alloc,
    .mem_free         = ldr_mem_free,
    .mem_max_free     = ldr_mem_max_free,
    .ui_begin         = ldr_ui_begin,
    .request_exit     = ldr_request_exit,
    .scrn_enter       = (void *)FW_SCRN_ENTER,
    .set_key_handler  = (void *)FW_SET_KEY_HANDLER,
    .start_timer      = (void *)FW_START_TIMER,
    .stop_timer       = (void *)FW_STOP_TIMER,
    .draw_solid_rect  = (void *)FW_GDI_DRAW_SOLID_RECT,
    .blt_previous     = (void *)FW_GDI_BLT_PREVIOUS,
    .color_argb       = ldr_color_argb,
    .group_id         = ACE_GROUP_ID,
    .screen_id        = ACE_SCREEN_ID,
    .timer_id         = { ACE_TIMER_PLAYER0, ACE_TIMER_PLAYER1 },
};

/* ------------------------------------------------------------- loading */

static void copy_bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    while (n--)
        *d++ = *s++;
}

static void zero_bytes(void *dst, uint32_t n)
{
    uint8_t *d = dst;
    while (n--)
        *d++ = 0;
}

static int read_exact(int h, void *buf, uint32_t len)
{
    uint32_t got = 0;
    return FW_FN(fs_read_fn, FW_FS_READ)(h, buf, len, &got) == 0 && got == len;
}

/* Opens <drive>:\aceplayer.bin. Candidates, first hit wins: the drive of
 * the video being played (so the player sits on the same volume), the card
 * letter from FS_GetDrive(V_REMOVABLE, 1, NO_ALT) - the query the file
 * manager makes in 0x103BB36C - and 'E' (the letter the file manager maps
 * to the card name in 0x10316DC4). */
static int open_player(const uint16_t *path, uint16_t *drive_out)
{
    static const uint16_t k_name[] = u"E:\\aceplayer.bin";
    uint16_t name[sizeof(k_name) / sizeof(k_name[0])];
    int letters[3];

    letters[0] = path[0] & ~0x20;
    letters[1] = FW_FN(fs_drive_fn, FW_FS_GET_DRIVE)(FW_FS_DRIVE_V_REMOVABLE, 1, FW_FS_NO_ALT_DRIVE);
    letters[2] = 'E';
    copy_bytes(name, k_name, sizeof(name));
    for (unsigned i = 0; i < 3; i++) {
        int c = letters[i];
        int dup = 0;
        for (unsigned j = 0; j < i; j++)
            dup |= c == letters[j];
        if (c < 'A' || c > 'Z' || dup)
            continue;
        name[0] = (uint16_t)c;
        int h = FW_FN(fs_open_fn, FW_FS_OPEN)(name, FW_FS_READ_ONLY);
        LDR_LOG_TEXT(path[0], "open", name, h, ((uint32_t)letters[1] << 8) | i);   /* b: GetDrive, try */
        if (h >= 0) {
            *drive_out = (uint16_t)c;
            return h;
        }
    }
    return -1;
}

static int header_ok(const ace_player_hdr *h, uint32_t file_size)
{
    return h->magic == ACE_PLAYER_MAGIC && h->abi_version == ACE_ABI_VERSION &&
           h->image_size >= ACE_PLAYER_HDR_END &&
           h->image_size <= ACE_MAX_FILE && (h->image_size & 3u) == 0 &&
           h->bss_size <= ACE_MAX_FILE &&
           h->reloc_off == h->image_size && h->reloc_count <= ACE_MAX_FILE / 4u &&
           file_size == h->reloc_off + 4u * h->reloc_count;
}

/* The ace_abi.h checksum of the file as loaded. Clears the image's copy of
 * hdr.checksum (only the stack copy is used from here on). */
static uint32_t image_checksum(uint32_t *w, uint32_t words)
{
    uint32_t c = ACE_SUM_SEED;
    w[ACE_SUM_WORD] = 0;
    for (uint32_t i = 0; i < words; i++)
        c = (c ^ w[i]) * ACE_SUM_PRIME;
    return c;
}

/* h is the validated stack copy of the header: nothing in the image (not
 * even a relocation aimed at the image's own header) can change the count
 * or bounds while relocating. */
static int relocate(uint8_t *image, const ace_player_hdr *h)
{
    const uint32_t *rel = (const uint32_t *)(image + h->reloc_off);
    for (uint32_t i = 0; i < h->reloc_count; i++) {
        uint32_t off = rel[i];
        if ((off & 3u) != 0 || off < ACE_PLAYER_HDR_END || off > h->image_size - 4u)
            return 0;
        *(uint32_t *)(image + off) += (uint32_t)(uintptr_t)image;
    }
    return 1;
}

/* Loads, relocates and runs aceplayer.bin. Returns ACE_OK if ACE handled the
 * request, an ACE_ERR_* code if the stock player must run. */
static int run_ace(int menu_id, const uint16_t *path)
{
    union {
        uint8_t raw[ACE_PLAYER_HDR_END];
        uint32_t align;
    } head;
    const ace_player_hdr *hdr = (const ace_player_hdr *)(head.raw + ACE_PLAYER_HDR_OFF);
    ldr_launch rec = { 0, 0 };
    uint16_t drive = 0;
    uint32_t file_size = 0;
    ace_ctx *ctx = NULL;
    int rc = ACE_ERR_HEADER;

    if (path == NULL)
        return ACE_ERR_NO_PATH;
    int h = open_player(path, &drive);
    if (h < 0)
        return ACE_ERR_OPEN;
    if (FW_FN(fs_size_fn, FW_FS_GET_FILE_SIZE)(h, &file_size) != 0 ||
        file_size < sizeof(head.raw) || file_size > ACE_MAX_FILE ||
        !read_exact(h, head.raw, sizeof(head.raw)) || !header_ok(hdr, file_size)) {
        LDR_LOG(drive, "bad_hdr", file_size, hdr->magic);
        goto out_close;
    }

    uint32_t span = hdr->image_size + hdr->bss_size;
    if (span < file_size)
        span = file_size;
    uint32_t need = ACE_CTX_SIZE + ((span + 7u) & ~7u);
    uint32_t max_free = ldr_mem_max_free();
    /* a: max alloc (0 = missing pool or bad magic), b: bytes needed */
    LDR_LOG(drive, "pool", max_free, need);
    rc = ACE_ERR_POOL;
    if (max_free < need)
        goto out_close;
    ctx = ldr_mem_alloc(need);
    rc = ACE_ERR_ALLOC;
    if (ctx == NULL)
        goto out_close;

    zero_bytes(ctx, ACE_CTX_SIZE);
    ctx->magic = ACE_CTX_MAGIC;
    ctx->api = &k_api;
    ctx->image = (uint8_t *)ctx + ACE_CTX_SIZE;
    ctx->file_size = file_size;
    ctx->block_size = need;
    ctx->pool_max_free = max_free;
    ctx->menu_id = (uint16_t)menu_id;
    ctx->drive = drive;
    for (uint32_t i = 0; i < ACE_PATH_MAX && path[i] != 0; i++)
        ctx->path[i] = path[i];

    copy_bytes(ctx->image, head.raw, sizeof(head.raw));
    rc = ACE_ERR_READ;
    if (!read_exact(h, ctx->image + sizeof(head.raw), file_size - sizeof(head.raw)))
        goto out_close;
    FW_FN(fs_close_fn, FW_FS_CLOSE)(h);
    h = -1;

    rc = ACE_ERR_CHECKSUM;
    if (image_checksum((uint32_t *)ctx->image, file_size / 4u) != hdr->checksum)
        goto out_free;
    rc = ACE_ERR_RELOC;
    if (!relocate(ctx->image, hdr))
        goto out_free;
    zero_bytes(ctx->image + hdr->image_size, span - hdr->image_size);

    ace_player_entry entry = (ace_player_entry)(uintptr_t)((uintptr_t)ctx->image | 1u);
    LDR_LOG(drive, "call", entry, ctx);
    ctx->ldr_private = &rec;
    int prc = entry(ctx->path, &k_api, ctx);
    /* ctx is still live here: a DEINIT during the call only set rec.deinit */
    ctx->ldr_private = NULL;
    /* a: player rc, b: ctx flags (bit 0 UI active) | de-initialised during the call << 8 */
    LDR_LOG(drive, "ret", prc, ctx->flags | ((uint32_t)rec.deinit << 8));
    /* Once ui_begin succeeded the player owns the UI: its return is ignored. */
    rc = (ctx->flags & ACE_CTX_UI_ACTIVE) || prc == 0 ? ACE_OK : ACE_ERR_PLAYER | (prc & 0xFF);
    if (rec.grouped && !rec.deinit)
        return rc;      /* the group's DEINIT frees ctx (also after a failed enter) */
    stop_ace_timers();  /* the player may have armed them; they would call into freed memory */
    goto out_free;

out_close:
    if (h >= 0)
        FW_FN(fs_close_fn, FW_FS_CLOSE)(h);
out_free:
    if (ctx != NULL)
        free_ctx(ctx);
    return rc;
}

/* Same steps as 0x103162D0 for a menu id with no table entry (0x10316326..
 * 0x10316342): the global handler 0x102F1A80 then runs the option's
 * highlight handler and its LSK function, i.e. the stock video player. */
static void run_stock(int menu_id, const uint16_t *path, void *info)
{
    fmgr_exec_fn global = (fmgr_exec_fn)(uintptr_t)FW_U32(FW_FMGR_GLOBAL_EXEC);
    if (global == NULL)
        return;
    FW_U32(FW_FMGR_CUR_PATH) = (uint32_t)(uintptr_t)path;
    FW_U32(FW_FMGR_CUR_INFO) = (uint32_t)(uintptr_t)info;
    global(menu_id, path, info);
    FW_U32(FW_FMGR_CUR_INFO) = 0;
    FW_U32(FW_FMGR_CUR_PATH) = 0;
}

/* Table exec_fn: called by 0x103162D0 as exec(menu_id, path_ucs2, &info24).
 * path is a 520-byte buffer the caller frees after we return. */
__attribute__((section(".text.entry"), used))
void ace_loader_exec(int menu_id, const uint16_t *path, void *info)
{
#ifdef ACE_LDR_LOG
    uint32_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    /* a: menu id << 16 | current app id, b: SP on entry */
    LDR_LOG_TEXT(path ? path[0] : 'C', "entry", path,
            ((uint32_t)menu_id << 16) | *(volatile uint16_t *)FW_ASM_CUR_APP, sp);
#endif
    int rc = run_ace(menu_id, path);
    if (rc != ACE_OK) {
        LDR_LOG(path ? path[0] : 'C', "stock", rc, info);
        run_stock(menu_id, path, info);
    }
}
