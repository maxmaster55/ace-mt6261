#include <stdint.h>
#include "mt6261_hw.h"
#include "player_core.h"

/* Place framebuffer in external PSRAM (0x00000000 / 0x10000000 after EMI remap) or BSS */
static uint16_t g_test_frame[64 * 64];
static uint16_t g_lcd_fb[ACE_LCD_W * ACE_LCD_H];

/* Minimal freestanding memset/memcpy so zero libc runtime is needed on MT6261D */
void *memset(void *dst, int c, unsigned int n) {
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = (uint8_t)c;
    return dst;
}

void *memcpy(void *dst, const void *src, unsigned int n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

int memcmp(const void *a, const void *b, unsigned int n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++; pb++;
    }
    return 0;
}

/* Bare-metal RAM entry point for MT6261D (loaded into SRAM/PSRAM via BROM SEND_DA + JUMP_DA).
 * Draws a live animated zoom/pan test pattern with OSD onto GC9305 LCD without touching flash. */
void _start(void) __attribute__((section(".text.entry"), naked, target("arm")));
void ace_main(void);

void _start(void) {
    __asm__ volatile (
        "ldr sp, =0x7000A000\n"
        "ldr r0, =ace_main\n"
        "bx r0\n"
    );
}

void ace_main(void) {
    mt6261_wdt_disable();
    MT6261_EMI_REMAP = 2U; /* Map 4 MB PSRAM to 0x10000000..0x10400000 for framebuffers */
    mt6261_lcd_init();

    /* Generate a crisp RGB565 checkerboard + color gradient test frame */
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            uint16_t r = (uint16_t)((x >> 1) & 0x1F);
            uint16_t g = (uint16_t)(y & 0x3F);
            uint16_t b = (uint16_t)(((x ^ y) >> 1) & 0x1F);
            g_test_frame[y * 64 + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }

    ace_player_t player;
    ace_player_init(&player);
    player.src_w = 64;
    player.src_h = 64;
    player.duration_ms = 60000;

    static const char DEMO_SRT[] =
        "1\n00:00:00,000 --> 00:01:00,000\nACEPLAYER MT6261 ZOOM OK\n\n";
    srt_parse(&player.srt, DEMO_SRT, (uint32_t)(sizeof(DEMO_SRT) - 1));

    while (1) {
        ace_key_t k = mt6261_kp_poll_key();
        if (k != ACE_KEY_NONE) {
            ace_player_handle_key(&player, k);
        }
        ace_player_render(&player, g_test_frame, g_lcd_fb);
        mt6261_lcd_blit_rgb565(g_lcd_fb);
        player.pts_ms = (player.pts_ms + 100U) % player.duration_ms;
        mt6261_delay_cycles(50000);
    }
}
