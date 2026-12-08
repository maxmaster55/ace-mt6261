#include "mt6261_hw.h"

void mt6261_wdt_disable(void) {
    MT6261_WDT_MODE = 0x2200U;
}

void mt6261_delay_cycles(uint32_t n) {
    volatile uint32_t c = n;
    while (c--) {
        __asm__ volatile ("nop");
    }
}

void mt6261_lcd_cmd(uint8_t cmd) {
    MT6261_LCD_SIF_CON &= ~0x7U;
    MT6261_LCD_SCMD0 = cmd;
    mt6261_delay_cycles(20);
}

void mt6261_lcd_data(uint8_t data) {
    MT6261_LCD_SIF_CON &= ~0x7U;
    MT6261_LCD_SDAT0 = data;
    mt6261_delay_cycles(20);
}

static void delay_ms(uint32_t ms) {
    /* ~260 MHz ARM7EJ-S rough loop */
    mt6261_delay_cycles(ms * 30000U);
}

/* LCD backlight = PMU current sinks ISINK1/ISINK2, dimmed by PWM3 (stock path:
 * sub_10034FD0 case 0 -> PWM3 level + PMU cmd 7000 for ISINK ids 1 and 2).
 * Verified on hardware over BROM on 2026-12-07 (screen lit). 8 mA per sink; the
 * stock firmware runs 40 mA (step 4 + double bit 0x100). */
#define PWM3_CON        (*(volatile uint16_t *)0xA0740018U)
#define PWM3_COUNT      (*(volatile uint16_t *)0xA074001CU)
#define PWM3_THRESH     (*(volatile uint16_t *)0xA0740020U)
#define PWM_CLK_ON      (*(volatile uint16_t *)0xA0730010U)
#define PMU_ISINK1_CON0 (*(volatile uint16_t *)0xA0700C10U)
#define PMU_ISINK1_CON1 (*(volatile uint16_t *)0xA0700C14U)
#define PMU_ISINK2_CON0 (*(volatile uint16_t *)0xA0700C20U)
#define ISINK_STEP_MASK 0x0170U /* [6:4] step, bit8 double */
#define ISINK_STEP_8MA  0x0040U
#define ISINK_EN        0x0001U

void mt6261_backlight_on(void) {
    PWM3_CON = 0x0003U;    /* 13 MHz / 8 */
    PWM3_COUNT = 0x0050U;  /* 20 kHz */
    PWM3_THRESH = 0x0051U; /* 100 % duty */
    PWM_CLK_ON = 0x0001U;
    PMU_ISINK1_CON0 = (uint16_t)((PMU_ISINK1_CON0 & ~ISINK_STEP_MASK) | ISINK_STEP_8MA);
    PMU_ISINK2_CON0 = (uint16_t)((PMU_ISINK2_CON0 & ~ISINK_STEP_MASK) | ISINK_STEP_8MA);
    PMU_ISINK1_CON1 |= 0x0002U; /* stock sets this when PWM3 runs from 13 MHz */
    PMU_ISINK1_CON0 |= ISINK_EN;
    PMU_ISINK2_CON0 |= ISINK_EN;
}

void mt6261_lcd_init(void) {
    /* Configure exact Ace MT6261D GPIO pinmux, direction & output (from ROM 0x10011070 / 0x100d1af0 / 0x100d1ac8) */
    static const uint32_t gpio_mode[7] = {
        0x00000000U, 0x11111100U, 0x11111111U, 0x11111101U,
        0x11111111U, 0x11111111U, 0x00221111U
    };
    for (int i = 0; i < 7; i++) {
        *(volatile uint32_t *)(0xA0020C00U + (uint32_t)i * 16U) = gpio_mode[i];
    }
    *(volatile uint32_t *)0xA0020000U = 0xAFC0080EU;
    *(volatile uint32_t *)0xA0020010U = 0x0003EEC0U;
    *(volatile uint32_t *)0xA0020300U = 0x0001F400U;
    *(volatile uint32_t *)0xA0020310U = 0x0020013FU;

    /* Un-gate peripheral clocks (SLCD/LCD/G2D) and set LCD serial clock mux (from ROM sub_10023E48) */
    *(volatile uint32_t *)0xA0010320U = 0xFFFFFFFFU; /* PDN_CLR0 */
    *(volatile uint32_t *)0xA0010324U = 0xFFFFFFFFU; /* PDN_CLR1 */
    *(volatile uint32_t *)0xA001011CU = (*(volatile uint32_t *)0xA001011CU & 0xFFFFFF8FU) | 0x50U;

    mt6261_backlight_on();

    /* Configure LCD serial interface (from ROM sub_10023E48 & sub_1002C174) */
    MT6261_LCD_SIF_CON &= ~0x01000007U;
    MT6261_LCD_SIF_CS &= ~0x1U;
    *(volatile uint32_t *)0xA0450018U = ((*(volatile uint32_t *)0xA0450018U | 0x10U) & ~0x7U) | 0x2U;

    /* Hardware reset pulse + exact GC9305 init table from Ace ROM sub_1002C174 */
    MT6261_LCD_RSTB = 1;
    delay_ms(1);
    MT6261_LCD_RSTB = 0;
    delay_ms(10);
    MT6261_LCD_RSTB = 1;
    delay_ms(120);

    mt6261_lcd_cmd(0xFE);
    mt6261_lcd_cmd(0xEF);
    mt6261_lcd_cmd(0x3A); mt6261_lcd_data(0x05);
    mt6261_lcd_cmd(0x36); mt6261_lcd_data(0x48);
    mt6261_lcd_cmd(0xA4); mt6261_lcd_data(0x44); mt6261_lcd_data(0x44);
    mt6261_lcd_cmd(0xA5); mt6261_lcd_data(0x42); mt6261_lcd_data(0x42);
    mt6261_lcd_cmd(0xAA); mt6261_lcd_data(0x88); mt6261_lcd_data(0x88);
    mt6261_lcd_cmd(0xE8); mt6261_lcd_data(0x21); mt6261_lcd_data(0x0B);
    mt6261_lcd_cmd(0xE3); mt6261_lcd_data(0x01); mt6261_lcd_data(0x18);
    mt6261_lcd_cmd(0xAC); mt6261_lcd_data(0x00);
    mt6261_lcd_cmd(0xAF); mt6261_lcd_data(0x67);
    mt6261_lcd_cmd(0xA6); mt6261_lcd_data(0x29); mt6261_lcd_data(0x29);
    mt6261_lcd_cmd(0xA7); mt6261_lcd_data(0x27); mt6261_lcd_data(0x27);
    mt6261_lcd_cmd(0xA8); mt6261_lcd_data(0x17); mt6261_lcd_data(0x17);
    mt6261_lcd_cmd(0xA9); mt6261_lcd_data(0x26); mt6261_lcd_data(0x26);

    static const uint8_t f0[] = {0x02, 0x02, 0x00, 0x03, 0x06, 0x08};
    static const uint8_t f1[] = {0x01, 0x01, 0x00, 0x12, 0x21, 0x14};
    static const uint8_t f2[] = {0x0A, 0x08, 0x27, 0x05, 0x04, 0x38};
    static const uint8_t f3[] = {0x13, 0x09, 0x4F, 0x02, 0x02, 0x5E};
    static const uint8_t f4[] = {0x08, 0x10, 0x0E, 0x0F, 0x3A, 0x0F};
    static const uint8_t f5[] = {0x06, 0x11, 0x13, 0x30, 0x3A, 0x0F};
    const uint8_t *gammas[6] = {f0, f1, f2, f3, f4, f5};
    for (int g = 0; g < 6; g++) {
        mt6261_lcd_cmd((uint8_t)(0xF0 + g));
        for (int i = 0; i < 6; i++) mt6261_lcd_data(gammas[g][i]);
    }

    mt6261_lcd_cmd(0xE9); mt6261_lcd_data(0x08);
    mt6261_lcd_cmd(0x35);
    mt6261_lcd_cmd(0x44); mt6261_lcd_data(0x00); mt6261_lcd_data(0x0A);
    mt6261_lcd_cmd(0x11); /* SLPOUT */
    delay_ms(120);
    mt6261_lcd_cmd(0x29); /* DISPON */
    delay_ms(120);
}

void mt6261_lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    /* Exact GC9305 sequence verified from sub_1002BF30 in Ace ROM */
    mt6261_lcd_cmd(0x2A); /* CASET */
    mt6261_lcd_data((uint8_t)(x0 >> 8));
    mt6261_lcd_data((uint8_t)(x0 & 0xFF));
    mt6261_lcd_data((uint8_t)(x1 >> 8));
    mt6261_lcd_data((uint8_t)(x1 & 0xFF));

    mt6261_lcd_cmd(0x2B); /* RASET */
    mt6261_lcd_data((uint8_t)(y0 >> 8));
    mt6261_lcd_data((uint8_t)(y0 & 0xFF));
    mt6261_lcd_data((uint8_t)(y1 >> 8));
    mt6261_lcd_data((uint8_t)(y1 & 0xFF));

    mt6261_lcd_cmd(0x29); /* DISPON */
    mt6261_lcd_cmd(0x2C); /* RAMWR */
}

void mt6261_lcd_blit_rgb565(const uint16_t *fb) {
    mt6261_lcd_set_window(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1);
    for (uint32_t i = 0; i < (uint32_t)(ACE_LCD_W * ACE_LCD_H); i++) {
        uint16_t px = fb[i];
        mt6261_lcd_data((uint8_t)(px >> 8));
        mt6261_lcd_data((uint8_t)(px & 0xFF));
    }
}

uint32_t mt6261_kp_raw_bitmap(void) {
    /* Active-low keypad matrix registers on MT6261; invert so 1 = pressed */
    uint32_t lo = (uint32_t)(~MT6261_KP_MEM1 & 0xFFFFU);
    uint32_t hi = (uint32_t)(~MT6261_KP_MEM2 & 0xFFFFU);
    return lo | (hi << 16);
}

ace_key_t mt6261_kp_poll_key(void) {
    uint32_t bits = mt6261_kp_raw_bitmap();
    if (bits == 0) return ACE_KEY_NONE;
    /* Default MT6261D keypad matrix mapping (refinable per-board) */
    if (bits & (1U << 0))  return ACE_KEY_OK;
    if (bits & (1U << 1))  return ACE_KEY_UP;
    if (bits & (1U << 2))  return ACE_KEY_DOWN;
    if (bits & (1U << 3))  return ACE_KEY_LEFT;
    if (bits & (1U << 4))  return ACE_KEY_RIGHT;
    if (bits & (1U << 10)) return ACE_KEY_STAR;
    if (bits & (1U << 11)) return ACE_KEY_HASH;
    if (bits & (1U << 12)) return ACE_KEY_0;
    return ACE_KEY_NONE;
}
