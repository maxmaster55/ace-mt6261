/*
 * diag_player.c - diagnostic aceplayer.bin (build/aceplayer_diag.bin).
 *
 * Copy it to the card as aceplayer.bin. It shows nothing useful on its own;
 * what matters is the log it appends to <video drive>:\acelog.txt
 * (format: include/ace_log.h, one line per step, tags "p_*",
 * so it interleaves with a loader_diag log). Lines, in order:
 *
 *   p_main   api ctx               player reached
 *   p_ctx    file_size pool_max_free
 *   p_ui     ui_begin-rc active-group  ACE group created/entered?
 *   p_tmr    timer-exists 0            1 s tick timer accepted?
 *   p_scrn   scrn_enter-rc active-group  (again from the framework if deferred)
 *   p_layer  layer buf                 *(0xF00E3AE0) and its frame buffer
 *   p_lwh    w<<16|h bpp
 *   p_clip   x1<<16|y1 x2<<16|y2
 *   p_lcd    act_lcd base-layer        *(0xF0126D44), +4
 *   p_lcdb   +20 +24                   blt_previous' layer list (+28/+32 in p_lcdc)
 *   p_color  color(255,255,0,0) fn     colour fn result (0 => black drawing)
 *   p_rect   0 0                       GDI rect drawn (top half red)
 *   p_px     wrote 0                   direct buffer write (bottom half green)
 *   p_blt    blt_previous-rc 0
 *   p_keys   LSK-up-readback ok  UP-down-readback ok
 *   p_tick   n LSK-up-still-ours<<1|UP-down-still-ours  active-group
 *            (tick 1 also re-dumps the layer and re-blts)
 *   p_kdn / p_kup  tick 0              a key handler ran
 *   p_sexit  tick 0                    screen exit fn ran
 *   p_exit   tick reason               leaving (1 key, 2 timeout)
 *
 * It returns 0 ("took over") as soon as ui_begin succeeds, even if the
 * screen entry was deferred by the framework, and leaves after 10 ticks
 * whether or not keys work. The LCD driver ioctl 0x1004DEC8 is NOT called:
 * it takes a driver-private config struct (a3, fields up to +198) the
 * player cannot build safely; p_lcd* show what blt_previous will use.
 */
#include "ace_abi.h"
#include "ace_log.h"

#define TICK_MS     1000u
#define TICKS_MAX   10u
#define EXIT_KEY    1u
#define EXIT_TIME   2u

typedef void *(*key_get_fn)(uint32_t key, uint32_t type);
typedef int (*active_group_fn)(void);

static const ace_api *g_api;
static uint32_t g_drv;
static uint32_t g_ticks;
static int g_exiting;

#define L(tag, a, b) ACE_LOG(g_drv, tag, NULL, a, b)

static void on_key_dn(void);
static void on_key_up(void);

static uint32_t active_group(void)
{
    return (uint32_t)FW_FN(active_group_fn, FW_ACTIVE_GROUP)();
}

static uint32_t keys_still_ours(void)
{
    key_get_fn get = FW_FN(key_get_fn, FW_GET_KEY_HANDLER);
    return (get(10, ACE_KEY_EVENT_UP) == (void *)on_key_up ? 2u : 0u) |
           (get(13, ACE_KEY_EVENT_DOWN) == (void *)on_key_dn ? 1u : 0u);
}

static void leave(uint32_t why)
{
    if (g_exiting)
        return;
    g_exiting = 1;
    L("p_exit", g_ticks, why);
    g_api->stop_timer(g_api->timer_id[0]);
    g_api->request_exit();
}

static void on_key_dn(void)
{
    L("p_kdn", g_ticks, 0);
}

static void on_key_up(void)
{
    L("p_kup", g_ticks, 0);
    leave(EXIT_KEY);
}

/* Logs the active layer / LCD state, draws through GDI and directly into
 * the layer buffer, then blts. */
static void draw_and_dump(void)
{
    const uint8_t *layer = (const uint8_t *)(uintptr_t)FW_U32(FW_GDI_ACT_LAYER);
    uint16_t *buf = NULL;
    uint32_t w = 0, h = 0, bpp = 0;

    if (layer != NULL) {
        buf = *(uint16_t *const *)(layer + FW_GDI_LAYER_BUF_OFF);
        w = *(const uint16_t *)(layer + FW_GDI_LAYER_W_OFF);
        h = *(const uint16_t *)(layer + FW_GDI_LAYER_H_OFF);
        bpp = layer[FW_GDI_LAYER_BPP_OFF];
        const uint16_t *clip = (const uint16_t *)(layer + FW_GDI_LAYER_CLIP_OFF);
        L("p_layer", layer, buf);
        L("p_lwh", (w << 16) | h, bpp);
        L("p_clip", ((uint32_t)clip[0] << 16) | clip[1], ((uint32_t)clip[2] << 16) | clip[3]);
    } else {
        L("p_layer", 0, 0);
    }
    const uint8_t *lcd = (const uint8_t *)(uintptr_t)FW_U32(FW_GDI_ACT_LCD);
    L("p_lcd", lcd, lcd ? *(const uint32_t *)(lcd + FW_GDI_LCD_BASE_OFF) : 0);
    if (lcd != NULL) {
        const uint32_t *blt = (const uint32_t *)(lcd + FW_GDI_LCD_BLT_OFF);
        L("p_lcdb", blt[0], blt[1]);
        L("p_lcdc", blt[2], blt[3]);
    }
    uint32_t red = g_api->color_argb(255, 255, 0, 0);
    L("p_color", red, FW_U32(FW_GDI_COLOR_FN));

    g_api->draw_solid_rect(0, 0, ACE_LCD_W - 1, ACE_LCD_H / 2 - 1, red);
    L("p_rect", 0, 0);

    uint32_t wrote = 0;
    if (buf != NULL && bpp == 16 && w == ACE_LCD_W && h >= ACE_LCD_H) {
        for (uint32_t y = ACE_LCD_H / 2; y < ACE_LCD_H; y++)
            for (uint32_t x = 0; x < ACE_LCD_W; x++)
                buf[y * w + x] = 0x07E0;            /* RGB565 green */
        wrote = 1;
    }
    L("p_px", wrote, 0);
    L("p_blt", g_api->blt_previous(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1), 0);
}

static void on_tick(void)
{
    g_ticks++;
    L("p_tick", g_ticks, (keys_still_ours() << 16) | (active_group() & 0xFFFFu));
    if (g_ticks == 1)
        draw_and_dump();        /* did something draw over the first frame? */
    if (g_ticks >= TICKS_MAX)
        leave(EXIT_TIME);
    else if (!g_exiting)
        g_api->start_timer(g_api->timer_id[0], TICK_MS, on_tick);
}

static void screen_exit(void)
{
    L("p_sexit", g_ticks, 0);
}

static void screen_entry(void)
{
    const ace_api *api = g_api;
    int rc = api->scrn_enter(api->group_id, api->screen_id, screen_exit, screen_entry, 0);
    L("p_scrn", rc, active_group());
    if (!rc)            /* deferred: the framework calls screen_entry again */
        return;
    draw_and_dump();
    for (uint32_t key = 0; key < ACE_MAX_KEYS; key++) {
        api->set_key_handler(on_key_dn, key, ACE_KEY_EVENT_DOWN);
        api->set_key_handler(on_key_up, key, ACE_KEY_EVENT_UP);
    }
    L("p_keys", keys_still_ours(), 0);
}

int ace_main(const uint16_t *path, const ace_api *api, ace_ctx *ctx)
{
    g_drv = path[0];
    if (api->abi_version != ACE_ABI_VERSION)
        return 1;
    g_api = api;
    L("p_main", api, ctx);
    L("p_ctx", ctx->file_size, ctx->pool_max_free);
    int rc = api->ui_begin(ctx);
    L("p_ui", rc, active_group());
    if (rc != 0)
        return 1;
    api->start_timer(api->timer_id[0], TICK_MS, on_tick);
    L("p_tmr", FW_FN(int (*)(uint32_t), FW_TIMER_EXISTS)(api->timer_id[0]), 0);
    screen_entry();
    return 0;
}
