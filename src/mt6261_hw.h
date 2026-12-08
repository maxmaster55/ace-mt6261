#ifndef ACE_MT6261_HW_H
#define ACE_MT6261_HW_H

#include <stdint.h>
#include "player_core.h"

/* Verified MT6261D MMIO addresses (from Ace ROM IDA Pro 9.5 decompilation) */
#define MT6261_WDT_MODE         (*(volatile uint16_t *)0xA0030000U)
#define MT6261_EMI_REMAP        (*(volatile uint32_t *)0xA0510000U)

/* Serial LCD Controller (GC9305 240x320, from sub_10023E48 & sub_1002BF30) */
#define MT6261_LCD_START        (*(volatile uint16_t *)0xA045000CU)
#define MT6261_LCD_RSTB         (*(volatile uint16_t *)0xA0450010U)
#define MT6261_LCD_SIF_CON      (*(volatile uint32_t *)0xA0450028U)
#define MT6261_LCD_SIF_CS       (*(volatile uint32_t *)0xA045002CU)
#define MT6261_LCD_SCMD0        (*(volatile uint8_t  *)0xA0450F80U)
#define MT6261_LCD_SDAT0        (*(volatile uint8_t  *)0xA0450F90U)

/* MT6261 Keypad Controller (0xA00D0000) */
#define MT6261_KP_STA           (*(volatile uint16_t *)0xA00D0000U)
#define MT6261_KP_MEM1          (*(volatile uint16_t *)0xA00D0004U)
#define MT6261_KP_MEM2          (*(volatile uint16_t *)0xA00D0008U)
#define MT6261_KP_MEM3          (*(volatile uint16_t *)0xA00D000CU)
#define MT6261_KP_MEM4          (*(volatile uint16_t *)0xA00D0010U)

/* MT6261 UART0 (USB/Serial debug) */
#define MT6261_UART1_BASE       0xA0080000U

/* Verified Ace ROM/ALICE firmware API addresses (Thumb bit=1) */
#define ACE_ROM_GC9305_ID_CHECK 0x10023E49U
#define ACE_ROM_GC9305_BLKWRITE 0x1002BF31U
#define ACE_ROM_GC9305_INIT     0x1002C175U
#define ACE_ROM_HWJPG_QUERY_MEM 0x103F0875U
#define ACE_ROM_HWJPG_SET_MEM   0x103F0A49U
#define ACE_ROM_HWJPG_SET_RGB   0x103F0ACDU
#define ACE_ROM_HWJPG_GET_SIZE  0x103F0835U

void mt6261_wdt_disable(void);
void mt6261_delay_cycles(uint32_t n);
void mt6261_lcd_cmd(uint8_t cmd);
void mt6261_lcd_data(uint8_t data);
void mt6261_backlight_on(void);
void mt6261_lcd_init(void);
void mt6261_lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void mt6261_lcd_blit_rgb565(const uint16_t *fb);
uint32_t mt6261_kp_raw_bitmap(void);
ace_key_t mt6261_kp_poll_key(void);

#endif
