#include "zoom_blit.h"
#include <string.h>

/* Compact 5x7 bitmap font for ASCII 32..95 (uppercase + digits + symbols; lowercase folds to upper). */
static const uint8_t FONT5X7[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* '!' */
    {0x00,0x07,0x00,0x07,0x00}, /* '"' */
    {0x14,0x7F,0x14,0x7F,0x14}, /* '#' */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* '$' */
    {0x23,0x13,0x08,0x64,0x62}, /* '%' */
    {0x36,0x49,0x55,0x22,0x50}, /* '&' */
    {0x00,0x05,0x03,0x00,0x00}, /* ''' */
    {0x00,0x1C,0x22,0x41,0x00}, /* '(' */
    {0x00,0x41,0x22,0x1C,0x00}, /* ')' */
    {0x14,0x08,0x3E,0x08,0x14}, /* '*' */
    {0x08,0x08,0x3E,0x08,0x08}, /* '+' */
    {0x00,0x50,0x30,0x00,0x00}, /* ',' */
    {0x08,0x08,0x08,0x08,0x08}, /* '-' */
    {0x00,0x60,0x60,0x00,0x00}, /* '.' */
    {0x20,0x10,0x08,0x04,0x02}, /* '/' */
    {0x3E,0x51,0x49,0x45,0x3E}, /* '0' */
    {0x00,0x42,0x7F,0x40,0x00}, /* '1' */
    {0x42,0x61,0x51,0x49,0x46}, /* '2' */
    {0x21,0x41,0x45,0x4B,0x31}, /* '3' */
    {0x18,0x14,0x12,0x7F,0x10}, /* '4' */
    {0x27,0x45,0x45,0x45,0x39}, /* '5' */
    {0x3C,0x4A,0x49,0x49,0x30}, /* '6' */
    {0x01,0x71,0x09,0x05,0x03}, /* '7' */
    {0x36,0x49,0x49,0x49,0x36}, /* '8' */
    {0x06,0x49,0x49,0x29,0x1E}, /* '9' */
    {0x00,0x36,0x36,0x00,0x00}, /* ':' */
    {0x00,0x56,0x36,0x00,0x00}, /* ';' */
    {0x08,0x14,0x22,0x41,0x00}, /* '<' */
    {0x14,0x14,0x14,0x14,0x14}, /* '=' */
    {0x00,0x41,0x22,0x14,0x08}, /* '>' */
    {0x02,0x01,0x51,0x09,0x06}, /* '?' */
    {0x32,0x49,0x79,0x41,0x3E}, /* '@' */
    {0x7E,0x11,0x11,0x11,0x7E}, /* 'A' */
    {0x7F,0x49,0x49,0x49,0x36}, /* 'B' */
    {0x3E,0x41,0x41,0x41,0x22}, /* 'C' */
    {0x7F,0x41,0x41,0x22,0x1C}, /* 'D' */
    {0x7F,0x49,0x49,0x49,0x41}, /* 'E' */
    {0x7F,0x09,0x09,0x09,0x01}, /* 'F' */
    {0x3E,0x41,0x49,0x49,0x7A}, /* 'G' */
    {0x7F,0x08,0x08,0x08,0x7F}, /* 'H' */
    {0x00,0x41,0x7F,0x41,0x00}, /* 'I' */
    {0x20,0x40,0x41,0x3F,0x01}, /* 'J' */
    {0x7F,0x08,0x14,0x22,0x41}, /* 'K' */
    {0x7F,0x40,0x40,0x40,0x40}, /* 'L' */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* 'M' */
    {0x7F,0x04,0x08,0x10,0x7F}, /* 'N' */
    {0x3E,0x41,0x41,0x41,0x3E}, /* 'O' */
    {0x7F,0x09,0x09,0x09,0x06}, /* 'P' */
    {0x3E,0x41,0x51,0x21,0x5E}, /* 'Q' */
    {0x7F,0x09,0x19,0x29,0x46}, /* 'R' */
    {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
    {0x01,0x01,0x7F,0x01,0x01}, /* 'T' */
    {0x3F,0x40,0x40,0x40,0x3F}, /* 'U' */
    {0x1F,0x20,0x40,0x20,0x1F}, /* 'V' */
    {0x3F,0x40,0x38,0x40,0x3F}, /* 'W' */
    {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
    {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
    {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
    {0x00,0x7F,0x41,0x41,0x00}, /* '[' */
    {0x02,0x04,0x08,0x10,0x20}, /* '\' */
    {0x00,0x41,0x41,0x7F,0x00}, /* ']' */
    {0x04,0x02,0x01,0x02,0x04}, /* '^' */
    {0x40,0x40,0x40,0x40,0x40}, /* '_' */
};

static inline void compute_crop(const ace_view_t *v, uint16_t src_w, uint16_t src_h,
                                int *crop_x, int *crop_y, int *crop_w, int *crop_h) {
    uint16_t z = v->zoom_q8 < ACE_ZOOM_1X ? ACE_ZOOM_1X : v->zoom_q8;
    int cw = (int)(((uint32_t)src_w * 256U) / z);
    int ch = (int)(((uint32_t)src_h * 256U) / z);
    if (cw < 16) cw = 16;
    if (ch < 16) ch = 16;
    if (cw > src_w) cw = src_w;
    if (ch > src_h) ch = src_h;

    int max_px = (src_w - cw) / 2;
    int max_py = (src_h - ch) / 2;
    int px = v->pan_x;
    int py = v->pan_y;
    if (px < -max_px) px = -max_px;
    if (px > max_px)  px = max_px;
    if (py < -max_py) py = -max_py;
    if (py > max_py)  py = max_py;

    *crop_w = cw;
    *crop_h = ch;
    *crop_x = (src_w - cw) / 2 + px;
    *crop_y = (src_h - ch) / 2 + py;
}

void ace_view_clamp(ace_view_t *v, uint16_t src_w, uint16_t src_h) {
    if (v->zoom_q8 < ACE_ZOOM_1X) v->zoom_q8 = ACE_ZOOM_1X;
    if (v->zoom_q8 > ACE_ZOOM_4X) v->zoom_q8 = ACE_ZOOM_4X;
    int cw = (int)(((uint32_t)src_w * 256U) / v->zoom_q8);
    int ch = (int)(((uint32_t)src_h * 256U) / v->zoom_q8);
    int max_px = (src_w - cw) / 2;
    int max_py = (src_h - ch) / 2;
    if (max_px < 0) max_px = 0;
    if (max_py < 0) max_py = 0;
    if (v->pan_x < -max_px) v->pan_x = (int16_t)-max_px;
    if (v->pan_x > max_px)  v->pan_x = (int16_t)max_px;
    if (v->pan_y < -max_py) v->pan_y = (int16_t)-max_py;
    if (v->pan_y > max_py)  v->pan_y = (int16_t)max_py;
}

/* Where the cropped source lands on the 240x320 screen: letterboxed,
 * aspect-preserving fit into the virtual (possibly rotated) screen. */
typedef struct {
    int cx, cy;             /* crop origin in source pixels */
    uint32_t step_x, step_y;/* source pixels per output pixel, 16.16 */
    int out_w, out_h;       /* fitted size in virtual screen pixels */
    int ox, oy;             /* its origin on the virtual screen */
} blit_geom_t;

/* par_num:par_den: source pixel aspect (0 = square). The crop is shown as
 * (cw * par_num) x (ch * par_den); the steps below follow from the fitted
 * size, so a non-square pixel only changes the fit. */
static void blit_geom(const ace_view_t *view, uint16_t src_w, uint16_t src_h,
                      uint8_t par_num, uint8_t par_den, blit_geom_t *g) {
    int cw, ch;
    compute_crop(view, src_w, src_h, &g->cx, &g->cy, &cw, &ch);
    if (par_num == 0 || par_den == 0) par_num = par_den = 1;
    uint32_t dw = (uint32_t)cw * par_num, dh = (uint32_t)ch * par_den;   /* displayed shape */

    /* Virtual destination dimensions before rotation */
    int vw = view->rotate_90 ? ACE_LCD_H : ACE_LCD_W;
    int vh = view->rotate_90 ? ACE_LCD_W : ACE_LCD_H;

    g->out_w = vw;
    g->out_h = (int)(((uint64_t)vw * dh) / dw);
    if (g->out_h > vh) {
        g->out_h = vh;
        g->out_w = (int)(((uint64_t)vh * dw) / dh);
    }
    /* extreme aspect ratios round to 0: keep one line (steps divide by these) */
    if (g->out_w < 1) g->out_w = 1;
    if (g->out_h < 1) g->out_h = 1;
    g->ox = (vw - g->out_w) / 2;
    g->oy = (vh - g->out_h) / 2;
    g->step_x = ((uint32_t)cw << 16) / (uint32_t)g->out_w;
    g->step_y = ((uint32_t)ch << 16) / (uint32_t)g->out_h;
}

void ace_blit_fit(const ace_view_t *view, uint16_t src_w, uint16_t src_h,
                  uint8_t par_num, uint8_t par_den, int *out_w, int *out_h, int *ox, int *oy) {
    blit_geom_t g;
    blit_geom(view, src_w, src_h, par_num, par_den, &g);
    *out_w = g.out_w;
    *out_h = g.out_h;
    *ox = g.ox;
    *oy = g.oy;
}

/* First screen pixel of virtual output row dy, and the pointer step between
 * consecutive pixels of that row. 90° clockwise rotation maps virtual
 * (vx, vy) to physical (ACE_LCD_W - 1 - vy, vx): a virtual row is a column. */
static inline uint16_t *row_start(uint16_t *fb, const ace_view_t *view, const blit_geom_t *g,
                                  int dy, int *step) {
    if (!view->rotate_90) {
        *step = 1;
        return fb + (g->oy + dy) * ACE_LCD_W + g->ox;
    }
    *step = ACE_LCD_W;
    return fb + g->ox * ACE_LCD_W + (ACE_LCD_W - 1 - (g->oy + dy));
}

void ace_zoom_blit_rgb565(const uint16_t *src, uint16_t src_w, uint16_t src_h,
                          uint16_t *dst_fb, const ace_view_t *view) {
    if (!src || !dst_fb || src_w == 0 || src_h == 0) return;
    blit_geom_t g;
    blit_geom(view, src_w, src_h, 1, 1, &g);

    /* Clear letterbox bars to black */
    memset(dst_fb, 0, ACE_LCD_W * ACE_LCD_H * sizeof(uint16_t));

    uint32_t sy_fp = (uint32_t)g.cy << 16;
    for (int dy = 0; dy < g.out_h; dy++, sy_fp += g.step_y) {
        const uint16_t *srow = src + (sy_fp >> 16) * src_w;
        int step;
        uint16_t *d = row_start(dst_fb, view, &g, dy, &step);
        uint32_t sx_fp = (uint32_t)g.cx << 16;
        for (int dx = 0; dx < g.out_w; dx++, sx_fp += g.step_x, d += step)
            *d = srow[sx_fp >> 16];
    }
}

/* BT.601 limited-range YCbCr -> RGB565, table driven (built on first use).
 * With 1.164 factored out, every component is clamp(1.164 * (Y - 16 + c)):
 *   R: c = 1.371 (V-128)   G: c = -0.336 (U-128) - 0.698 (V-128)
 *   B: c = 1.734 (U-128)
 * so a pixel is one chroma term per component (rounded to whole Y steps,
 * < 1 LSB of RGB888 error) and a lookup in one clamping table indexed by
 * Y + c. */
#define YUV_CLAMP_OFF 232   /* Y + c spans [-222, 475] */
static struct {
    uint8_t ready;
    int32_t cr[256], cgv[256];      /* by V */
    int32_t cgu[256], cb[256];      /* by U */
    uint8_t clamp[YUV_CLAMP_OFF * 2 + 256];   /* clamp(1.164 (i - 16)) */
} g_yuv;

/* round(k * x / 1024) for the Q10 coefficients below */
static int32_t q10(int32_t k, int32_t x) {
    int32_t v = k * x;
    return v >= 0 ? (v + 512) >> 10 : -((-v + 512) >> 10);
}

static void yuv_tables_init(void) {
    for (int i = 0; i < 256; i++) {
        g_yuv.cr[i] = q10(1404, i - 128);   /* 1.596 / 1.164 */
        g_yuv.cgv[i] = q10(-715, i - 128);  /* 0.813 / 1.164 */
        g_yuv.cgu[i] = q10(-344, i - 128);  /* 0.391 / 1.164 */
        g_yuv.cb[i] = q10(1775, i - 128);   /* 2.018 / 1.164 */
    }
    for (int i = 0; i < YUV_CLAMP_OFF * 2 + 256; i++) {
        int32_t v = q10(1192, i - YUV_CLAMP_OFF - 16);   /* 1.164 */
        g_yuv.clamp[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
    g_yuv.ready = 1;
}

/* One output row: n pixels from source x (16.16) stepping dx, written
 * every `step` pixels (a constant in each caller: 1 portrait, ACE_LCD_W
 * landscape), kept to ~13 live values so the ARM loop needs no spills. */
static inline __attribute__((always_inline)) void yuv_row(uint16_t *d, const int step, const uint8_t *yr,
                                                         const uint8_t *ur, const uint8_t *vr,
                                                         uint32_t sx, uint32_t dx, int n) {
    const uint8_t *cl = g_yuv.clamp + YUV_CLAMP_OFF;
    for (uint16_t *end = d + n * step; d != end; d += step, sx += dx) {
        int32_t y = yr[sx >> 16];
        const int32_t *cv = g_yuv.cr + vr[sx >> 17];
        const int32_t *cu = g_yuv.cgu + ur[sx >> 17];
        uint32_t r = cl[y + cv[0]], g = cl[y + cu[0] + cv[256]], b = cl[y + cu[256]];
        *d = (uint16_t)((r & 0xF8u) << 8 | (g & 0xFCu) << 3 | b >> 3);
    }
}

__attribute__((noinline)) static void yuv_row_portrait(uint16_t *d, const uint8_t *yr, const uint8_t *ur, const uint8_t *vr,
                             uint32_t sx, uint32_t dx, int n) {
    yuv_row(d, 1, yr, ur, vr, sx, dx, n);
}

__attribute__((noinline)) static void yuv_row_landscape(uint16_t *d, const uint8_t *yr, const uint8_t *ur, const uint8_t *vr,
                              uint32_t sx, uint32_t dx, int n) {
    yuv_row(d, ACE_LCD_W, yr, ur, vr, sx, dx, n);
}

void ace_zoom_blit_yuv420(const ace_yuv_frame_t *f, uint16_t *dst_fb, const ace_view_t *view) {
    if (!f || !f->y || !dst_fb || f->width == 0 || f->height == 0) return;
    if (!g_yuv.ready) yuv_tables_init();
    blit_geom_t g;
    blit_geom(view, f->width, f->height, f->par_num, f->par_den, &g);

    memset(dst_fb, 0, ACE_LCD_W * ACE_LCD_H * sizeof(uint16_t));

    uint32_t sy_fp = (uint32_t)g.cy << 16;
    for (int dy = 0; dy < g.out_h; dy++, sy_fp += g.step_y) {
        uint32_t sy = sy_fp >> 16;
        const uint8_t *yr = f->y + sy * f->y_stride;
        const uint8_t *ur = f->u + (sy >> 1) * f->c_stride;
        const uint8_t *vr = f->v + (sy >> 1) * f->c_stride;
        int step;
        uint16_t *d = row_start(dst_fb, view, &g, dy, &step);
        if (step == 1) yuv_row_portrait(d, yr, ur, vr, (uint32_t)g.cx << 16, g.step_x, g.out_w);
        else yuv_row_landscape(d, yr, ur, vr, (uint32_t)g.cx << 16, g.step_x, g.out_w);
    }
}

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > ACE_LCD_W) w = ACE_LCD_W - x;
    if (y + h > ACE_LCD_H) h = ACE_LCD_H - y;
    for (int j = 0; j < h; j++) {
        uint16_t *row = fb + (y + j) * ACE_LCD_W + x;
        for (int i = 0; i < w; i++) row[i] = color;
    }
}

void ace_draw_text(uint16_t *fb, int x, int y, const char *text, uint16_t fg, uint16_t bg) {
    if (!fb || !text) return;
    int cx = x;
    for (; *text && cx + 6 <= ACE_LCD_W; text++, cx += 6) {
        char c = *text;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c < 32 || c > 95) c = '?';
        const uint8_t *glyph = FONT5X7[c - 32];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; row++) {
                int py = y + row;
                int px = cx + col;
                if (px >= 0 && px < ACE_LCD_W && py >= 0 && py < ACE_LCD_H) {
                    fb[py * ACE_LCD_W + px] = (bits & (1U << row)) ? fg : bg;
                }
            }
        }
    }
}

/* [H:]MM:SS of ms at out; returns the end (not terminated). */
static char *fmt_time(char *out, uint32_t ms, int hours) {
    uint32_t s = ms / 1000U, m = s / 60U;
    s %= 60U;
    if (hours) {
        uint32_t h = m / 60U, div = 1;
        m %= 60U;
        while (div * 10U <= h) div *= 10U;     /* h < 1194: at most 4 digits */
        for (; div; div /= 10U) *out++ = (char)('0' + (h / div) % 10U);
        *out++ = ':';
    } else if (m > 99) {
        m = 99;
    }
    *out++ = (char)('0' + (m / 10));
    *out++ = (char)('0' + (m % 10));
    *out++ = ':';
    *out++ = (char)('0' + (s / 10));
    *out++ = (char)('0' + (s % 10));
    return out;
}

#define OSD_HOURS_MS (100u * 60u * 1000u)

void ace_osd_time_text(char *out, uint32_t pts_ms, uint32_t duration_ms) {
    int hours = duration_ms >= OSD_HOURS_MS || pts_ms >= OSD_HOURS_MS;
    out = fmt_time(out, pts_ms, hours);
    *out++ = '/';
    out = fmt_time(out, duration_ms, hours);
    *out = '\0';
}

void ace_draw_osd(uint16_t *fb, const ace_osd_t *osd) {
    if (!fb || !osd) return;
    const uint16_t C_BG     = 0x10A2; /* dark slate */
    const uint16_t C_TEXT   = 0xFFFF; /* white */
    const uint16_t C_GOLD   = 0xFEA0; /* accent gold */
    const uint16_t C_TRACK  = 0x4208; /* gray */

    /* Top status bar: zoom, speed, landscape, A-B, volume */
    fill_rect(fb, 0, 0, ACE_LCD_W, 14, C_BG);
    char top[40];
    uint32_t z10 = (osd->zoom_q8 * 10U + 128U) / 256U;
    uint32_t s10 = (osd->speed_q4 * 10U + 8U) / 16U;
    top[0] = 'Z'; top[1] = ':';
    top[2] = (char)('0' + (z10 / 10)); top[3] = '.'; top[4] = (char)('0' + (z10 % 10)); top[5] = 'X';
    top[6] = ' ';
    top[7] = 'S'; top[8] = ':';
    top[9] = (char)('0' + (s10 / 10)); top[10] = '.'; top[11] = (char)('0' + (s10 % 10)); top[12] = 'X';
    top[13] = ' ';
    top[14] = osd->landscape ? 'L' : 'P';
    top[15] = ' ';
    top[16] = osd->ab_state == 2 ? 'A' : (osd->ab_state == 1 ? 'A' : ' ');
    top[17] = osd->ab_state == 2 ? 'B' : (osd->ab_state == 1 ? '-' : ' ');
    top[18] = ' ';
    top[19] = 'V'; top[20] = ':';
    top[21] = (char)('0' + (osd->volume / 100));
    top[22] = (char)('0' + ((osd->volume / 10) % 10));
    top[23] = (char)('0' + (osd->volume % 10));
    top[24] = '\0';
    ace_draw_text(fb, 4, 3, top, C_GOLD, C_BG);

    /* Subtitle bar above progress bar */
    if (osd->subtitle && osd->subtitle[0]) {
        fill_rect(fb, 0, ACE_LCD_H - 42, ACE_LCD_W, 14, C_BG);
        ace_draw_text(fb, 6, ACE_LCD_H - 39, osd->subtitle, C_TEXT, C_BG);
    }

    /* Bottom progress bar + MM:SS / MM:SS + play/pause indicator */
    fill_rect(fb, 0, ACE_LCD_H - 24, ACE_LCD_W, 24, C_BG);
    fill_rect(fb, 8, ACE_LCD_H - 19, ACE_LCD_W - 16, 4, C_TRACK);
    if (osd->duration_ms > 0) {
        int filled = (int)(((uint64_t)(ACE_LCD_W - 16) * osd->pts_ms) / osd->duration_ms);
        if (filled > ACE_LCD_W - 16) filled = ACE_LCD_W - 16;
        fill_rect(fb, 8, ACE_LCD_H - 19, filled, 4, C_GOLD);
    }

    char line[8 + ACE_OSD_TIME_CAP];
    const char *st = osd->paused ? "PAUSE " : "PLAY  ";
    int idx = 0;
    for (int i = 0; st[i]; i++) line[idx++] = st[i];
    ace_osd_time_text(line + idx, osd->pts_ms, osd->duration_ms);
    ace_draw_text(fb, 8, ACE_LCD_H - 11, line, C_TEXT, C_BG);
}
