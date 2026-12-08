#ifndef ACE_ZOOM_BLIT_H
#define ACE_ZOOM_BLIT_H

#include <stdint.h>

#define ACE_LCD_W 240
#define ACE_LCD_H 320

/* Fixed-point zoom presets (Q8: 256 = 1.0x) */
#define ACE_ZOOM_1X   256
#define ACE_ZOOM_1_5X 384
#define ACE_ZOOM_2X   512
#define ACE_ZOOM_3X   768
#define ACE_ZOOM_4X   1024

typedef struct {
    uint16_t zoom_q8;     /* 256=1.0x, 384=1.5x, 512=2.0x, 768=3.0x, 1024=4.0x */
    int16_t pan_x;        /* center offset in source pixels */
    int16_t pan_y;
    uint8_t rotate_90;    /* 0 = portrait 240x320, 1 = landscape 320x240 rotated onto 240x320 */
} ace_view_t;

typedef struct {
    uint32_t pts_ms;
    uint32_t duration_ms;
    uint16_t zoom_q8;
    uint8_t speed_q4;     /* 8=0.5x, 16=1.0x, 24=1.5x, 32=2.0x */
    uint8_t volume;       /* 0..100 */
    uint8_t paused;
    uint8_t landscape;
    uint8_t ab_state;     /* 0=off, 1=A set, 2=A-B looping */
    const char *subtitle; /* NULL if none */
} ace_osd_t;

/* A decoded YUV 4:2:0 picture (BT.601 limited range, chroma at half
 * resolution in both directions). Planes point at the top-left visible pixel.
 * par_num:par_den is the source pixel aspect (width:height of one pixel; H.263
 * pictures are 12:11), 0:0 or 1:1 for square pixels. */
typedef struct {
    const uint8_t *y, *u, *v;
    uint16_t y_stride;
    uint16_t c_stride;
    uint16_t width;
    uint16_t height;
    uint8_t par_num;
    uint8_t par_den;
} ace_yuv_frame_t;

/* Clamp pan_x/pan_y so the zoomed crop never leaves source frame bounds. */
void ace_view_clamp(ace_view_t *v, uint16_t src_w, uint16_t src_h);

/* Zoom, pan, aspect-fit, and optionally rotate 90° RGB565 source -> 240x320 RGB565 LCD framebuffer. */
void ace_zoom_blit_rgb565(const uint16_t *src, uint16_t src_w, uint16_t src_h,
                          uint16_t *dst_fb, const ace_view_t *view);

/* Same view transform for a YUV 4:2:0 source, converted to RGB565 on the fly
 * (only the pixels that reach the screen are converted). The fit honours the
 * frame's pixel aspect (src->par_num:par_den); the RGB565 path (MJPEG) is
 * always square. */
void ace_zoom_blit_yuv420(const ace_yuv_frame_t *src, uint16_t *dst_fb, const ace_view_t *view);

/* Where a w x h source with pixel aspect par_num:par_den (0 = square) lands on
 * the screen for this view: the fitted size and origin on the virtual (rotated
 * when view->rotate_90) screen. Exposed for tests. */
void ace_blit_fit(const ace_view_t *view, uint16_t src_w, uint16_t src_h,
                  uint8_t par_num, uint8_t par_den, int *out_w, int *out_h, int *ox, int *oy);

/* OSD clock text "MM:SS/MM:SS", or "H:MM:SS/H:MM:SS" when the clip (or the
 * position) is 100 minutes or longer. out holds at least ACE_OSD_TIME_CAP. */
#define ACE_OSD_TIME_CAP 24
void ace_osd_time_text(char *out, uint32_t pts_ms, uint32_t duration_ms);

/* Draw OSD (progress bar, timestamp, zoom badge, speed, volume, A-B loop, subtitle) onto 240x320 fb. */
void ace_draw_osd(uint16_t *fb, const ace_osd_t *osd);

/* Draw a crisp 5x7 ASCII string onto 240x320 RGB565 fb. */
void ace_draw_text(uint16_t *fb, int x, int y, const char *text, uint16_t fg, uint16_t bg);

#endif
