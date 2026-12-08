/*
 * test_player.c - stage-1 aceplayer.bin: proves the load/relocate/UI/exit
 * path without touching any media code.
 *
 * Enters one MMI screen inside the loader-created group, paints a fixed
 * pattern plus diagnostics (file size, med pool max-free, load address,
 * drive letter), then leaves on any key release or after 10 s. Leaving goes
 * through api->request_exit(), so the group is closed from a timer and the
 * loader frees this image after the screen's exit function has run.
 *
 * Screen layout (240x320):
 *   y   0..39  colour bars red / green / blue / white
 *   y  56..105 "ACE"
 *   y 130..    four hex rows, each tagged by a coloured square:
 *              yellow  = aceplayer.bin size
 *              cyan    = med pool max-free before the allocation
 *              magenta = load address of this image
 *              green   = drive letter (ASCII hex, 45 = 'E')
 *   y 300..309 grey bar
 */
#include "ace_abi.h"

#define TIMEOUT_MS  10000u
#define SCRN_TYPE   0u      /* EntryNewScreen-style (45 firmware call sites) */

static const ace_api *g_api;
static ace_ctx *g_ctx;
static int g_exiting;

/* 3x5 hex glyphs, row 0 in bits 14..12, bit 2 of each row = left column. */
static const uint16_t k_hex_font[16] = {
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111,
    075757, 075717, 025755, 065656, 074447, 065556, 074747, 074744,
};

static uint32_t rgb(uint32_t r, uint32_t g, uint32_t b)
{
    return g_api->color_argb(255, r, g, b);
}

static void fill(int x1, int y1, int x2, int y2, uint32_t color)
{
    g_api->draw_solid_rect(x1, y1, x2, y2, color);
}

static void draw_glyph(int x, int y, unsigned digit, int scale, uint32_t color)
{
    uint16_t bits = k_hex_font[digit & 15u];
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 3; col++) {
            if (bits & (1u << (14 - 3 * row - col)))
                fill(x + col * scale, y + row * scale,
                     x + (col + 1) * scale - 1, y + (row + 1) * scale - 1, color);
        }
    }
}

static void draw_hex_row(int y, uint32_t tag, uint32_t value, int digits)
{
    const int scale = 5;
    const uint32_t white = rgb(255, 255, 255);
    fill(8, y + 5, 22, y + 19, tag);
    for (int i = 0; i < digits; i++) {
        unsigned d = (value >> (4 * (digits - 1 - i))) & 15u;
        draw_glyph(40 + i * 4 * scale, y, d, scale, white);
    }
}

static void draw_screen(void)
{
    const ace_ctx *ctx = g_ctx;
    const uint32_t white = rgb(255, 255, 255);

    fill(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1, rgb(0, 0, 96));
    fill(0, 0, 59, 39, rgb(255, 0, 0));
    fill(60, 0, 119, 39, rgb(0, 255, 0));
    fill(120, 0, 179, 39, rgb(0, 0, 255));
    fill(180, 0, 239, 39, white);

    draw_glyph(60, 56, 0xA, 10, white);
    draw_glyph(105, 56, 0xC, 10, white);
    draw_glyph(150, 56, 0xE, 10, white);

    draw_hex_row(130, rgb(255, 255, 0), ctx->file_size, 8);
    draw_hex_row(165, rgb(0, 255, 255), ctx->pool_max_free, 8);
    draw_hex_row(200, rgb(255, 0, 255), (uint32_t)(uintptr_t)ctx->image, 8);
    draw_hex_row(235, rgb(0, 255, 0), ctx->drive, 2);

    fill(0, 300, ACE_LCD_W - 1, 309, rgb(128, 128, 128));
    g_api->blt_previous(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1);
}

static void leave(void)
{
    if (g_exiting)
        return;
    g_exiting = 1;
    g_api->stop_timer(g_api->timer_id[0]);
    g_api->request_exit();
}

static void on_key_up(void)
{
    leave();
}

static void on_timeout(void)
{
    leave();
}

/* Screen exit function: runs whenever the screen is left (closed or covered
 * by e.g. an incoming call). Only stops what would call back into us. */
static void screen_exit(void)
{
    g_api->stop_timer(g_api->timer_id[0]);
}

/* Screen entry function: first entry and every return from history.
 * scrn_enter returns 0 when the framework defers the entry (it is mid
 * transition, e.g. inside the option menu's key handler; ZIMAGE 0xF037EFA4):
 * it then calls this function again itself, so just return. */
static void screen_entry(void)
{
    const ace_api *api = g_api;

    if (!api->scrn_enter(api->group_id, api->screen_id, screen_exit, screen_entry, SCRN_TYPE))
        return;
    draw_screen();
    for (uint32_t key = 0; key < ACE_MAX_KEYS; key++)
        api->set_key_handler(on_key_up, key, ACE_KEY_EVENT_UP);
    if (!g_exiting)     /* screen_exit stopped it if we were covered */
        api->start_timer(api->timer_id[0], TIMEOUT_MS, on_timeout);
}

int ace_main(const uint16_t *path, const ace_api *api, ace_ctx *ctx)
{
    (void)path;
    if (api->abi_version != ACE_ABI_VERSION)
        return 1;
    g_api = api;
    g_ctx = ctx;
    if (api->ui_begin(ctx) != 0)
        return 1;
    /* From here the group owns ctx: take over even if the screen entry was
     * deferred. The timeout closes the group whether or not it ever shows. */
    api->start_timer(api->timer_id[0], TIMEOUT_MS, on_timeout);
    screen_entry();
    return 0;
}
