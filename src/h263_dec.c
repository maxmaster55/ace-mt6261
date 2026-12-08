/*
 * h263_dec.c - clean-room H.263 baseline decoder (see h263_dec.h).
 *
 * Written from ITU-T Rec. H.263 (02/98): picture/GOB/macroblock/block layers
 * (clause 5), VLC tables 7, 8, 13, 14 and 16, motion vector prediction
 * (6.1.1), half-pel prediction (6.1.2), dequantisation (6.2.1) and the IDCT
 * definition (6.2.2, implemented with a Loeffler-Ligtenberg-Moschytz style
 * factorisation in 13-bit fixed point).
 *
 * Built in ARM state on the phone (Makefile MOD_ARM_SRCS): the inner loops
 * need the barrel shifter and conditional execution.
 *
 * Frame layout: each plane has a border (16 luma / 8 chroma pixels) that is
 * filled with copies of the edge pixels after a picture is decoded, so
 * motion compensation never needs bounds checks; a vector pointing further
 * out is clamped to the border, which gives the same pixels.
 */
#include "h263_dec.h"
#include <string.h>

#define PAD_Y 16
#define PAD_C 8

/* -Os would otherwise call the per-bit/per-pixel helpers out of line. */
#define ALWAYS_INLINE inline __attribute__((always_inline))

/* VLC lookup entry: bits 0-3 code length (0 = invalid), upper bits value. */
#define VLC_LEN(e) ((e) & 15u)
#define VLC_VAL(e) ((e) >> 4)

/* TCOEF entry value: level (bits 0-3), run (4-9), last (10), escape (11). */
#define TC_ESC 0x800u

typedef struct { int16_t x, y; } mv_t;

struct h263_dec {
    uint16_t width, height;
    uint16_t mb_w, mb_h;
    uint16_t ystride, cstride;
    uint32_t ysize, csize;          /* bytes per plane incl. border */
    uint8_t *frame[2];              /* [0] current target, [1] reference (swapped per picture) */
    mv_t *mv;                       /* per 8x8 luma block, (2*mb_w) x (2*mb_h) */
    uint16_t tc_short[512];         /* TCOEF, codes not starting with 0000 (first 9 bits) */
    uint16_t tc_long[512];          /* TCOEF, codes starting with 0000 (next 9 bits) */
    uint16_t mcbpc_i[512];          /* 9-bit index */
    uint16_t mcbpc_p[512];          /* 9-bit index */
    uint16_t cbpy[64];              /* 6-bit index */
    uint16_t mvd_short[16];         /* MVD magnitude, codes not starting with 0000 */
    uint16_t mvd_long[256];         /* MVD magnitude, 0000 + next 8 bits */
    int16_t block[64];
};

/* ------------------------------------------------------------- bit reader */

typedef struct {
    const uint8_t *p, *end;
    uint32_t cache;     /* next bits, MSB first */
    int bits;           /* valid bits in cache; kept >= 25 */
    int over;           /* bits read past the end (fed as zeros) */
} bits_t;

static ALWAYS_INLINE void br_fill(bits_t *b) {
    while (b->bits <= 24) {
        uint32_t v = 0;
        if (b->p < b->end) v = *b->p++;
        else b->over += 8;
        b->cache |= v << (24 - b->bits);
        b->bits += 8;
    }
}

static void br_init(bits_t *b, const uint8_t *buf, uint32_t len) {
    b->p = buf;
    b->end = buf + len;
    b->cache = 0;
    b->bits = 0;
    b->over = 0;
    br_fill(b);
}

/* 1 <= n <= 25 */
static ALWAYS_INLINE uint32_t br_show(const bits_t *b, int n) { return b->cache >> (32 - n); }

static ALWAYS_INLINE void br_skip(bits_t *b, int n) {
    b->cache <<= n;
    b->bits -= n;
    br_fill(b);
}

static ALWAYS_INLINE uint32_t br_get(bits_t *b, int n) {
    uint32_t v = br_show(b, n);
    br_skip(b, n);
    return v;
}

static ALWAYS_INLINE uint32_t br_bit(bits_t *b) { return br_get(b, 1); }

/* Bits consumed past the buffer end: the picture is truncated. */
static ALWAYS_INLINE int br_overrun(const bits_t *b) { return b->over > 32; }

/* ------------------------------------------------------------- VLC tables */

/* Table 16 (TCOEF), codes without the trailing sign bit:
 * {code, length, last, run, level}. ESCAPE is 0000 011. */
static const struct { uint16_t code; uint8_t len, last, run, level; } TCOEF[] = {
    {0x2,2,0,0,1},{0xF,4,0,0,2},{0x15,6,0,0,3},{0x17,7,0,0,4},{0x1F,8,0,0,5},
    {0x25,9,0,0,6},{0x24,9,0,0,7},{0x21,10,0,0,8},{0x20,10,0,0,9},{0x7,11,0,0,10},
    {0x6,11,0,0,11},{0x20,11,0,0,12},{0x6,3,0,1,1},{0x14,6,0,1,2},{0x1E,8,0,1,3},
    {0xF,10,0,1,4},{0x21,11,0,1,5},{0x50,12,0,1,6},{0xE,4,0,2,1},{0x1D,8,0,2,2},
    {0xE,10,0,2,3},{0x51,12,0,2,4},{0xD,5,0,3,1},{0x23,9,0,3,2},{0xD,10,0,3,3},
    {0xC,5,0,4,1},{0x22,9,0,4,2},{0x52,12,0,4,3},{0xB,5,0,5,1},{0xC,10,0,5,2},
    {0x53,12,0,5,3},{0x13,6,0,6,1},{0xB,10,0,6,2},{0x54,12,0,6,3},{0x12,6,0,7,1},
    {0xA,10,0,7,2},{0x11,6,0,8,1},{0x9,10,0,8,2},{0x10,6,0,9,1},{0x8,10,0,9,2},
    {0x16,7,0,10,1},{0x55,12,0,10,2},{0x15,7,0,11,1},{0x14,7,0,12,1},{0x1C,8,0,13,1},
    {0x1B,8,0,14,1},{0x21,9,0,15,1},{0x20,9,0,16,1},{0x1F,9,0,17,1},{0x1E,9,0,18,1},
    {0x1D,9,0,19,1},{0x1C,9,0,20,1},{0x1B,9,0,21,1},{0x1A,9,0,22,1},{0x22,11,0,23,1},
    {0x23,11,0,24,1},{0x56,12,0,25,1},{0x57,12,0,26,1},
    {0x7,4,1,0,1},{0x19,9,1,0,2},{0x5,11,1,0,3},{0xF,6,1,1,1},{0x4,11,1,1,2},
    {0xE,6,1,2,1},{0xD,6,1,3,1},{0xC,6,1,4,1},{0x13,7,1,5,1},{0x12,7,1,6,1},
    {0x11,7,1,7,1},{0x10,7,1,8,1},{0x1A,8,1,9,1},{0x19,8,1,10,1},{0x18,8,1,11,1},
    {0x17,8,1,12,1},{0x16,8,1,13,1},{0x15,8,1,14,1},{0x14,8,1,15,1},{0x13,8,1,16,1},
    {0x18,9,1,17,1},{0x17,9,1,18,1},{0x16,9,1,19,1},{0x15,9,1,20,1},{0x14,9,1,21,1},
    {0x13,9,1,22,1},{0x12,9,1,23,1},{0x11,9,1,24,1},{0x7,10,1,25,1},{0x6,10,1,26,1},
    {0x5,10,1,27,1},{0x4,10,1,28,1},{0x24,11,1,29,1},{0x25,11,1,30,1},{0x26,11,1,31,1},
    {0x27,11,1,32,1},{0x58,12,1,33,1},{0x59,12,1,34,1},{0x5A,12,1,35,1},{0x5B,12,1,36,1},
    {0x5C,12,1,37,1},{0x5D,12,1,38,1},{0x5E,12,1,39,1},{0x5F,12,1,40,1},
};

/* Small tables: {code, length, value}. */
typedef struct { uint16_t code; uint8_t len, val; } vlc_t;

/* Table 7: MCBPC for I pictures; value = mb_type << 2 | cbpc, 0xFF = stuffing. */
static const vlc_t MCBPC_I[] = {
    {0x1,1,0x0C},{0x1,3,0x0D},{0x2,3,0x0E},{0x3,3,0x0F},
    {0x1,4,0x10},{0x1,6,0x11},{0x2,6,0x12},{0x3,6,0x13},{0x1,9,0xFF},
};
/* Table 8: MCBPC for P pictures (types 0..4; INTER4V+Q needs PLUSPTYPE). */
static const vlc_t MCBPC_P[] = {
    {0x1,1,0x00},{0x3,4,0x01},{0x2,4,0x02},{0x5,6,0x03},
    {0x3,3,0x04},{0x7,7,0x05},{0x6,7,0x06},{0x5,9,0x07},
    {0x2,3,0x08},{0x5,7,0x09},{0x4,7,0x0A},{0x5,8,0x0B},
    {0x3,5,0x0C},{0x4,8,0x0D},{0x3,8,0x0E},{0x3,7,0x0F},
    {0x4,6,0x10},{0x4,9,0x11},{0x3,9,0x12},{0x2,9,0x13},{0x1,9,0xFF},
};
/* Table 13: CBPY for intra macroblocks (inter: value ^ 15). */
static const vlc_t CBPY[] = {
    {0x3,4,0},{0x5,5,1},{0x4,5,2},{0x9,4,3},{0x3,5,4},{0x7,4,5},{0x2,6,6},{0xB,4,7},
    {0x2,5,8},{0x3,6,9},{0x5,4,10},{0xA,4,11},{0x4,4,12},{0x8,4,13},{0x6,4,14},{0x3,2,15},
};
/* Table 14: MVD magnitude in half-pel units, without the sign bit (present
 * for magnitudes > 0; 1 = negative). */
static const vlc_t MVD[] = {
    {0x1,1,0},{0x1,2,1},{0x1,3,2},{0x1,4,3},{0x3,6,4},{0x5,7,5},{0x4,7,6},{0x3,7,7},
    {0xB,9,8},{0xA,9,9},{0x9,9,10},{0x11,10,11},{0x10,10,12},{0xF,10,13},{0xE,10,14},
    {0xD,10,15},{0xC,10,16},{0xB,10,17},{0xA,10,18},{0x9,10,19},{0x8,10,20},{0x7,10,21},
    {0x6,10,22},{0x5,10,23},{0x4,10,24},{0x7,11,25},{0x6,11,26},{0x5,11,27},{0x4,11,28},
    {0x3,11,29},{0x2,11,30},{0x3,12,31},{0x2,12,32},
};

static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* Fill every slot of a `bits`-bit lookup table whose index starts with
 * `code` (`len` bits, len <= bits). */
static void vlc_put(uint16_t *tab, int bits, uint32_t code, int len, uint32_t entry) {
    uint32_t first = code << (bits - len), n = 1u << (bits - len);
    for (uint32_t i = 0; i < n; i++) tab[first + i] = (uint16_t)entry;
}

static void vlc_build(uint16_t *tab, int bits, const vlc_t *v, int n) {
    memset(tab, 0, sizeof(uint16_t) << bits);
    for (int i = 0; i < n; i++)
        vlc_put(tab, bits, v[i].code, v[i].len, (uint32_t)v[i].val << 4 | v[i].len);
}

static void tables_init(h263_dec_t *d) {
    memset(d->tc_short, 0, sizeof d->tc_short);
    memset(d->tc_long, 0, sizeof d->tc_long);
    for (unsigned i = 0; i < sizeof TCOEF / sizeof TCOEF[0]; i++) {
        uint32_t val = (uint32_t)TCOEF[i].last << 10 | (uint32_t)TCOEF[i].run << 4 | TCOEF[i].level;
        int len = TCOEF[i].len;
        if (len > 4 && (TCOEF[i].code >> (len - 4)) == 0)   /* 0000...: long table */
            vlc_put(d->tc_long, 9, TCOEF[i].code, len - 4, val << 4 | (uint32_t)len);
        else
            vlc_put(d->tc_short, 9, TCOEF[i].code, len, val << 4 | (uint32_t)len);
    }
    vlc_put(d->tc_long, 9, 0x3, 3, TC_ESC << 4 | 7u);            /* 0000 011 */
    vlc_build(d->mcbpc_i, 9, MCBPC_I, sizeof MCBPC_I / sizeof MCBPC_I[0]);
    vlc_build(d->mcbpc_p, 9, MCBPC_P, sizeof MCBPC_P / sizeof MCBPC_P[0]);
    vlc_build(d->cbpy, 6, CBPY, 16);
    memset(d->mvd_short, 0, sizeof d->mvd_short);
    memset(d->mvd_long, 0, sizeof d->mvd_long);
    for (unsigned i = 0; i < sizeof MVD / sizeof MVD[0]; i++) {
        uint32_t e = (uint32_t)MVD[i].val << 4 | MVD[i].len;
        if (MVD[i].len > 4) vlc_put(d->mvd_long, 8, MVD[i].code, MVD[i].len - 4, e);
        else vlc_put(d->mvd_short, 4, MVD[i].code, MVD[i].len, e);
    }
}

/* Decode a small-table VLC; returns the value or -1. */
static ALWAYS_INLINE int vlc_get(bits_t *b, const uint16_t *tab, int bits) {
    uint32_t e = tab[br_show(b, bits)];
    if (!VLC_LEN(e)) return -1;
    br_skip(b, (int)VLC_LEN(e));
    return (int)VLC_VAL(e);
}

/* MVD in half-pel units (-32..32), or 0x7FFF on an invalid code. */
static int mvd_get(const h263_dec_t *d, bits_t *b) {
    uint32_t e;
    if (br_show(b, 4)) {
        e = d->mvd_short[br_show(b, 4)];
    } else {
        e = d->mvd_long[br_show(b, 12) & 0xFF];
    }
    if (!VLC_LEN(e)) return 0x7FFF;
    br_skip(b, (int)VLC_LEN(e));
    int v = (int)VLC_VAL(e);
    if (v && br_bit(b)) v = -v;
    return v;
}

/* ------------------------------------------------------------------- IDCT */

/* Separable 8x8 inverse DCT (H.263 6.2.2), 13-bit constants, 2 extra bits
 * between the passes. The 1-D stage computes sqrt(2) x the textbook
 * transform; the two stages together give 2 x 4 x f, removed by the final
 * >> 3. Checked against ffmpeg's decoder output (tests/test_h263.c). */
#define CB 13                   /* constant fraction bits */
#define PB 2                    /* extra precision bits kept between passes */
#define C_0_298 2446            /* FIX(0.298631336) = 0.298631336 * 8192 */
#define C_0_390 3196            /* FIX(0.390180644) */
#define C_0_541 4433            /* FIX(0.541196100) */
#define C_0_765 6270            /* FIX(0.765366865) */
#define C_0_899 7373            /* FIX(0.899976223) */
#define C_1_175 9633            /* FIX(1.175875602) */
#define C_1_501 12299           /* FIX(1.501321110) */
#define C_1_847 15137           /* FIX(1.847759065) */
#define C_1_961 16069           /* FIX(1.961570560) */
#define C_2_053 16819           /* FIX(2.053119869) */
#define C_2_562 20995           /* FIX(2.562915447) */
#define C_3_072 25172           /* FIX(3.072711026) */

/* One 1-D transform of x0..x7; OUT(i, v) receives output i, with ROUND
 * added before the final >> SH. */
#define IDCT_1D(x0, x1, x2, x3, x4, x5, x6, x7, ROUND, SH, OUT)                     \
    do {                                                                           \
        int32_t z1_ = ((x2) + (x6)) * C_0_541;                                      \
        int32_t e2_ = z1_ - (x6) * C_1_847;                                         \
        int32_t e3_ = z1_ + (x2) * C_0_765;                                         \
        int32_t e0_ = ((x0) + (x4)) * (1 << CB) + (ROUND);                          \
        int32_t e1_ = ((x0) - (x4)) * (1 << CB) + (ROUND);                          \
        int32_t t10_ = e0_ + e3_, t13_ = e0_ - e3_, t11_ = e1_ + e2_, t12_ = e1_ - e2_; \
        int32_t a0_ = (x7), a1_ = (x5), a2_ = (x3), a3_ = (x1);                    \
        int32_t p1_ = a0_ + a3_, p2_ = a1_ + a2_, p3_ = a0_ + a2_, p4_ = a1_ + a3_; \
        int32_t p5_ = (p3_ + p4_) * C_1_175;                                        \
        a0_ *= C_0_298; a1_ *= C_2_053; a2_ *= C_3_072; a3_ *= C_1_501;             \
        p1_ *= -C_0_899; p2_ *= -C_2_562; p3_ *= -C_1_961; p4_ *= -C_0_390;         \
        p3_ += p5_; p4_ += p5_;                                                     \
        a0_ += p1_ + p3_; a1_ += p2_ + p4_; a2_ += p2_ + p3_; a3_ += p1_ + p4_;      \
        OUT(0, (t10_ + a3_) >> (SH)); OUT(7, (t10_ - a3_) >> (SH));                 \
        OUT(1, (t11_ + a2_) >> (SH)); OUT(6, (t11_ - a2_) >> (SH));                 \
        OUT(2, (t12_ + a1_) >> (SH)); OUT(5, (t12_ - a1_) >> (SH));                 \
        OUT(3, (t13_ + a0_) >> (SH)); OUT(4, (t13_ - a0_) >> (SH));                 \
    } while (0)

/* The same with x4..x7 = 0 (7 multiplies instead of 12; bit-exact with
 * IDCT_1D since only exact integer identities are used). */
#define IDCT_1D4(x0, x1, x2, x3, ROUND, SH, OUT)                                    \
    do {                                                                           \
        int32_t e0_ = (x0) * (1 << CB) + (ROUND);                                   \
        int32_t e2_ = (x2) * C_0_541, e3_ = (x2) * (C_0_541 + C_0_765);             \
        int32_t t10_ = e0_ + e3_, t13_ = e0_ - e3_, t11_ = e0_ + e2_, t12_ = e0_ - e2_; \
        int32_t p5_ = ((x1) + (x3)) * C_1_175;                                      \
        int32_t a0_ = p5_ - (x1) * C_0_899 - (x3) * C_1_961;                        \
        int32_t a1_ = p5_ - (x3) * C_2_562 - (x1) * C_0_390;                        \
        int32_t a2_ = p5_ + (x3) * (C_3_072 - C_2_562 - C_1_961);                   \
        int32_t a3_ = p5_ + (x1) * (C_1_501 - C_0_899 - C_0_390);                   \
        OUT(0, (t10_ + a3_) >> (SH)); OUT(7, (t10_ - a3_) >> (SH));                 \
        OUT(1, (t11_ + a2_) >> (SH)); OUT(6, (t11_ - a2_) >> (SH));                 \
        OUT(2, (t12_ + a1_) >> (SH)); OUT(5, (t12_ - a1_) >> (SH));                 \
        OUT(3, (t13_ + a0_) >> (SH)); OUT(4, (t13_ - a0_) >> (SH));                 \
    } while (0)

#define ROW_ROUND (1 << (CB - PB - 1))
#define ROW_SH    (CB - PB)
#define COL_ROUND (1 << (CB + PB + 3 - 1))
#define COL_SH    (CB + PB + 3)

/* 0..255; branch-free on ARM (cmp, mvnhi, andhi). >> of a negative value
 * is arithmetic in GCC. */
static ALWAYS_INLINE uint32_t clip_u8(int32_t v) {
    if ((uint32_t)v > 255u) v = ~v >> 31 & 255;
    return (uint32_t)v;
}

/* blk: dequantised coefficients in natural order (cleared on return).
 * rows: bit r set if row r may have a non-zero coefficient. add: add to
 * dst (inter residual) instead of storing (intra); a constant in the two
 * callers below, so each gets its own loop without per-pixel tests.
 * Shortcuts: DC only; rows with AC only in columns 0-3; only rows 0-3
 * coded (4-point column transform); only row 0 coded (constant columns). */
static ALWAYS_INLINE void idct_core(int16_t *blk, uint32_t rows, uint8_t *dst, int stride, const int add) {
    int32_t ws[64];
    int r, c;
#define PIX(p, v) ((p) = (uint8_t)clip_u8(add ? (p) + (v) : (v)))

    if (rows == 1u && !(blk[1] | blk[2] | blk[3] | blk[4] | blk[5] | blk[6] | blk[7])) {
        int32_t dc = (blk[0] + 4) >> 3;          /* same rounding as the full path */
        blk[0] = 0;
        if (!add) {                              /* flat block: word stores (dst 4-aligned) */
            uint32_t w = clip_u8(dc) * 0x01010101u;
            for (r = 0; r < 8; r++, dst += stride) ((uint32_t *)dst)[0] = ((uint32_t *)dst)[1] = w;
            return;
        }
        for (r = 0; r < 8; r++, dst += stride)
            for (c = 0; c < 8; c++) PIX(dst[c], dc);
        return;
    }

    const int nrows = rows > 15u ? 8 : 4;        /* rows the column pass reads */
    for (r = 0; r < nrows; r++) {
        int16_t *in = blk + 8 * r;
        int32_t *o = ws + 8 * r;
        if (!(rows & (1u << r))) {
            o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = o[6] = o[7] = 0;
            continue;
        }
#define ROW_OUT(i, v) (o[i] = (v))
        if (in[4] | in[5] | in[6] | in[7]) {
            IDCT_1D((int32_t)in[0], (int32_t)in[1], (int32_t)in[2], (int32_t)in[3],
                    (int32_t)in[4], (int32_t)in[5], (int32_t)in[6], (int32_t)in[7],
                    ROW_ROUND, ROW_SH, ROW_OUT);
            in[4] = in[5] = in[6] = in[7] = 0;
        } else if (in[1] | in[2] | in[3]) {
            IDCT_1D4((int32_t)in[0], (int32_t)in[1], (int32_t)in[2], (int32_t)in[3],
                     ROW_ROUND, ROW_SH, ROW_OUT);
        } else {
            int32_t v = (int32_t)in[0] * (1 << PB);
            o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = o[6] = o[7] = v;
        }
#undef ROW_OUT
        in[0] = in[1] = in[2] = in[3] = 0;
    }

    for (c = 0; c < 8; c++) {
        const int32_t *x = ws + c;
        uint8_t *d = dst + c;
#define COL_OUT(i, v) PIX(d[(i) * stride], (v))
        if (rows == 1u) {
            int32_t v = (x[0] + (1 << (PB + 2))) >> (PB + 3);
            for (r = 0; r < 8; r++, d += stride) PIX(*d, v);
        } else if (nrows == 4) {
            IDCT_1D4(x[0], x[8], x[16], x[24], COL_ROUND, COL_SH, COL_OUT);
        } else {
            IDCT_1D(x[0], x[8], x[16], x[24], x[32], x[40], x[48], x[56], COL_ROUND, COL_SH, COL_OUT);
        }
#undef COL_OUT
    }
#undef PIX
}

__attribute__((noinline)) static void idct_put(int16_t *blk, uint32_t rows, uint8_t *dst, int stride) {
    idct_core(blk, rows, dst, stride, 0);
}

__attribute__((noinline)) static void idct_add(int16_t *blk, uint32_t rows, uint8_t *dst, int stride) {
    idct_core(blk, rows, dst, stride, 1);
}

/* ------------------------------------------------------ motion compensation */

/* Predict a bs x bs block (bs = 16 or 8) at half-pel position (hx, hy) of a
 * w x h plane into dst. Positions entirely outside the plane are clamped
 * into the border, which holds the same edge pixels. */
static void mc_block(uint8_t *dst, const uint8_t *ref, int stride, int hx, int hy,
                     int bs, int w, int h) {
    int ix = hx >> 1, iy = hy >> 1, r, c;
    if (ix < -bs) ix = -bs;
    else if (ix > w - 1) ix = w - 1;
    if (iy < -bs) iy = -bs;
    else if (iy > h - 1) iy = h - 1;
    const uint8_t *s = ref + iy * stride + ix;

    switch ((hx & 1) | (hy & 1) << 1) {
    case 0:
        for (r = 0; r < bs; r++, s += stride, dst += stride) {
            if (((uintptr_t)s & 3u) == 0) {
                for (c = 0; c < bs; c += 4) *(uint32_t *)(dst + c) = *(const uint32_t *)(s + c);
            } else {
                for (c = 0; c < bs; c++) dst[c] = s[c];
            }
        }
        break;
    case 1:
        for (r = 0; r < bs; r++, s += stride, dst += stride)
            for (c = 0; c < bs; c++) dst[c] = (uint8_t)((s[c] + s[c + 1] + 1) >> 1);
        break;
    case 2:
        for (r = 0; r < bs; r++, s += stride, dst += stride)
            for (c = 0; c < bs; c++) dst[c] = (uint8_t)((s[c] + s[c + stride] + 1) >> 1);
        break;
    default:
        for (r = 0; r < bs; r++, s += stride, dst += stride)
            for (c = 0; c < bs; c++)
                dst[c] = (uint8_t)((s[c] + s[c + 1] + s[c + stride] + s[c + stride + 1] + 2) >> 2);
        break;
    }
}

/* Copy a bs x bs block at the same place (not-coded macroblock). Both
 * frames share one layout and blocks are 4-byte aligned. */
static void copy_block(uint8_t *dst, const uint8_t *src, int stride, int bs) {
    for (int r = 0; r < bs; r++, src += stride, dst += stride) {
        uint32_t *d = (uint32_t *)dst;
        const uint32_t *s = (const uint32_t *)src;
        d[0] = s[0]; d[1] = s[1];
        if (bs == 16) { d[2] = s[2]; d[3] = s[3]; }
    }
}

/* Replicate the edge pixels of a w x h plane into its pad-pixel border. */
static void extend_edges(uint8_t *plane, int stride, int w, int h, int pad) {
    uint8_t *row = plane;
    for (int y = 0; y < h; y++, row += stride) {
        memset(row - pad, row[0], (size_t)pad);
        memset(row + w, row[w - 1], (size_t)pad);
    }
    const uint8_t *top = plane - pad, *bot = plane + (h - 1) * stride - pad;
    for (int y = 1; y <= pad; y++) {
        memcpy((uint8_t *)top - y * stride, top, (size_t)(w + 2 * pad));
        memcpy((uint8_t *)bot + y * stride, bot, (size_t)(w + 2 * pad));
    }
}

/* -------------------------------------------------------------- the decoder */

static int format_size(uint32_t fmt, uint16_t *w, uint16_t *h) {
    switch (fmt) {
    case 1: *w = 128; *h = 96; return 0;     /* sub-QCIF */
    case 2: *w = 176; *h = 144; return 0;    /* QCIF */
    case 3: *w = 352; *h = 288; return 0;    /* CIF */
    default: return -1;                      /* 4CIF/16CIF: too large; 7: PLUSPTYPE */
    }
}

typedef struct {
    h263_pic_info_t info;
    uint8_t quant;
    uint8_t cpm;
} pic_hdr_t;

static int parse_header(bits_t *b, pic_hdr_t *ph) {
    /* PSC: 0000 0000 0000 0000 1 00000 (byte aligned at the sample start) */
    if (br_get(b, 22) != 0x20) return H263_ERR_SYNTAX;
    br_skip(b, 8);                               /* TR */
    if (br_get(b, 2) != 2) return H263_ERR_SYNTAX;  /* PTYPE bits 1-2: "10" */
    br_skip(b, 3);                               /* split screen, document camera, freeze release */
    uint32_t fmt = br_get(b, 3);
    if (fmt == 7) return H263_ERR_UNSUPPORTED;   /* PLUSPTYPE (H.263 version 2) */
    if (fmt == 0 || fmt == 6) return H263_ERR_SYNTAX;
    if (format_size(fmt, &ph->info.width, &ph->info.height) != 0) return H263_ERR_UNSUPPORTED;
    ph->info.intra = br_bit(b) == 0;
    if (br_get(b, 4) != 0) return H263_ERR_UNSUPPORTED;   /* UMV, SAC, AP, PB */
    ph->quant = (uint8_t)br_get(b, 5);
    if (ph->quant == 0) return H263_ERR_SYNTAX;
    ph->cpm = (uint8_t)br_bit(b);
    if (ph->cpm) br_skip(b, 2);                  /* PSBI */
    while (br_bit(b)) {                          /* PEI + PSPARE */
        br_skip(b, 8);
        if (br_overrun(b)) return H263_ERR_SYNTAX;
    }
    return H263_OK;
}

int h263_peek(const uint8_t *buf, uint32_t len, h263_pic_info_t *info) {
    bits_t b;
    pic_hdr_t ph;
    if (!buf || len < 5) return H263_ERR_SYNTAX;
    br_init(&b, buf, len);
    int rc = parse_header(&b, &ph);
    if (rc == H263_OK && info) *info = ph.info;
    return rc;
}

uint32_t h263_dec_mem_size(uint16_t w, uint16_t h) {
    uint16_t fw, fh;
    int ok = 0;
    for (uint32_t f = 1; f <= 3; f++)
        if (format_size(f, &fw, &fh) == 0 && fw == w && fh == h) ok = 1;
    if (!ok) return 0;
    uint32_t ys = (uint32_t)(w + 2 * PAD_Y) * (h + 2 * PAD_Y);
    uint32_t cs = (uint32_t)(w / 2 + 2 * PAD_C) * (h / 2 + 2 * PAD_C);
    uint32_t mvs = (uint32_t)(w / 8) * (h / 8) * sizeof(mv_t);
    return ((uint32_t)sizeof(h263_dec_t) + 3u) / 4u * 4u + 2u * (ys + 2u * cs) + mvs;
}

/* Plane origins (top-left visible pixel) of frame i. */
static inline uint8_t *plane_y(const h263_dec_t *d, int i) {
    return d->frame[i] + PAD_Y * d->ystride + PAD_Y;
}
static inline uint8_t *plane_u(const h263_dec_t *d, int i) {
    return d->frame[i] + d->ysize + PAD_C * d->cstride + PAD_C;
}
static inline uint8_t *plane_v(const h263_dec_t *d, int i) {
    return d->frame[i] + d->ysize + d->csize + PAD_C * d->cstride + PAD_C;
}

h263_dec_t *h263_dec_init(void *mem, uint32_t mem_size, uint16_t w, uint16_t h) {
    uint32_t need = h263_dec_mem_size(w, h);
    if (!mem || ((uintptr_t)mem & 3u) || need == 0 || mem_size < need) return NULL;
    h263_dec_t *d = (h263_dec_t *)mem;
    memset(d, 0, sizeof *d);
    d->width = w;
    d->height = h;
    d->mb_w = (uint16_t)(w / 16);
    d->mb_h = (uint16_t)(h / 16);
    d->ystride = (uint16_t)(w + 2 * PAD_Y);
    d->cstride = (uint16_t)(w / 2 + 2 * PAD_C);
    d->ysize = (uint32_t)d->ystride * (h + 2 * PAD_Y);
    d->csize = (uint32_t)d->cstride * (h / 2 + 2 * PAD_C);
    uint8_t *p = (uint8_t *)mem + ((uint32_t)sizeof(h263_dec_t) + 3u) / 4u * 4u;
    d->frame[0] = p;
    d->frame[1] = p + d->ysize + 2u * d->csize;
    d->mv = (mv_t *)(p + 2u * (d->ysize + 2u * d->csize));
    memset(p, 128, 2u * (d->ysize + 2u * d->csize));
    tables_init(d);
    return d;
}

void h263_dec_frame(const h263_dec_t *d, ace_yuv_frame_t *out) {
    /* after a decode the frames are swapped: [1] holds the newest picture */
    out->y = plane_y(d, 1);
    out->u = plane_u(d, 1);
    out->v = plane_v(d, 1);
    out->y_stride = d->ystride;
    out->c_stride = d->cstride;
    out->width = d->width;
    out->height = d->height;
    /* every H.263 source format (sub-QCIF..16CIF) has 12:11 pixels (H.263 3.1, source format),
     * so a CIF picture is shown 4:3 */
    out->par_num = 12;
    out->par_den = 11;
}

/* Per-picture decoding state. */
typedef struct {
    h263_dec_t *d;
    bits_t b;
    uint8_t *cy, *cu, *cv;          /* current picture planes */
    const uint8_t *ry, *ru, *rv;    /* reference planes */
    int quant;
    int intra_pic;
    int cpm;                        /* GOB headers carry GSBI */
    int slice_mb;                   /* first macroblock of the current GOB with a header */
} pic_t;

/* Median of three. */
static inline int mid3(int a, int b, int c) {
    if (a > b) { int t = a; a = b; b = t; }
    return c < a ? a : (c > b ? b : c);
}

/* MV predictor (6.1.1) for the macroblock at (mbx, mby): candidates left,
 * above and above-right; outside the picture or above a GOB header counts
 * as unavailable. One unavailable -> 0, two -> the third, three -> 0. */
static void predict_mv(const pic_t *pc, int mbx, int mby, int *px, int *py) {
    const h263_dec_t *d = pc->d;
    const int bw = 2 * d->mb_w;
    const int bx = 2 * mbx, by = 2 * mby;
    const int cand[3][2] = { { bx - 1, by }, { bx, by - 1 }, { bx + 2, by - 1 } };
    mv_t v[3];
    int valid[3], nvalid = 0;
    for (int i = 0; i < 3; i++) {
        int cx = cand[i][0], cy = cand[i][1];
        valid[i] = cx >= 0 && cy >= 0 && cx < bw &&
                   (cy >> 1) * d->mb_w + (cx >> 1) >= pc->slice_mb;
        if (valid[i]) { v[i] = d->mv[cy * bw + cx]; nvalid++; }
        else { v[i].x = 0; v[i].y = 0; }
    }
    if (nvalid == 1) {
        for (int i = 0; i < 3; i++)
            if (valid[i]) { *px = v[i].x; *py = v[i].y; return; }
    }
    *px = mid3(v[0].x, v[1].x, v[2].x);
    *py = mid3(v[0].y, v[1].y, v[2].y);
}

static void set_mb_mv(h263_dec_t *d, int mbx, int mby, int x, int y) {
    const int bw = 2 * d->mb_w;
    mv_t *m = d->mv + 2 * mby * bw + 2 * mbx;
    m[0].x = m[1].x = m[bw].x = m[bw + 1].x = (int16_t)x;
    m[0].y = m[1].y = m[bw].y = m[bw + 1].y = (int16_t)y;
}

static void copy_mb(pic_t *pc, int mbx, int mby) {
    const h263_dec_t *d = pc->d;
    int yo = mby * 16 * d->ystride + mbx * 16, co = mby * 8 * d->cstride + mbx * 8;
    copy_block(pc->cy + yo, pc->ry + yo, d->ystride, 16);
    copy_block(pc->cu + co, pc->ru + co, d->cstride, 8);
    copy_block(pc->cv + co, pc->rv + co, d->cstride, 8);
}

/* Parse one block's coefficients into d->block (natural order, dequantised).
 * Returns the row mask, or -1 on a bitstream error. */
static int read_block(pic_t *pc, int intra, int coded) {
    h263_dec_t *d = pc->d;
    bits_t *b = &pc->b;
    int16_t *blk = d->block;
    uint32_t rows = 0;
    int i = 0;

    if (intra) {
        uint32_t dc = br_get(b, 8);
        if (dc == 0 || dc == 128) return -1;
        blk[0] = (int16_t)(dc == 255 ? 1024 : dc * 8);
        rows = 1;
        i = 1;
    }
    if (!coded) return (int)rows;

    const int q2 = 2 * pc->quant, qadd = (pc->quant & 1) ? pc->quant : pc->quant - 1;
    for (;;) {
        uint32_t e, last, run;
        int level, neg;
        if (br_show(b, 4)) {
            e = d->tc_short[br_show(b, 9)];
        } else {
            e = d->tc_long[br_show(b, 13) & 0x1FF];
        }
        if (!VLC_LEN(e)) return -1;
        br_skip(b, (int)VLC_LEN(e));
        e = VLC_VAL(e);
        if (e & TC_ESC) {
            uint32_t v = br_get(b, 15);             /* LAST(1) RUN(6) LEVEL(8) */
            last = v >> 14;
            run = (v >> 8) & 63u;
            level = (int8_t)(v & 0xFFu);
            if (level == 0 || level == -128) return -1;
            neg = level < 0;
            if (neg) level = -level;
        } else {
            last = (e >> 10) & 1u;
            run = (e >> 4) & 63u;
            level = (int)(e & 15u);
            neg = (int)br_bit(b);
        }
        i += (int)run;
        if (i > 63) return -1;
        int v = q2 * level + qadd;
        if (v > 2047) v = neg ? 2048 : 2047;
        int pos = ZIGZAG[i];
        blk[pos] = (int16_t)(neg ? -v : v);
        rows |= 1u << (pos >> 3);
        if (last) break;
        if (++i > 63) return -1;
    }
    return (int)rows;
}

/* Decode the 6 blocks of a macroblock. For inter macroblocks the prediction
 * is already in place and residuals are added. */
static int decode_blocks(pic_t *pc, int mbx, int mby, int intra, int cbp) {
    const h263_dec_t *d = pc->d;
    const int ys = d->ystride, cs = d->cstride;
    uint8_t *y = pc->cy + mby * 16 * ys + mbx * 16;
    uint8_t *dst[6] = { y, y + 8, y + 8 * ys, y + 8 * ys + 8,
                        pc->cu + mby * 8 * cs + mbx * 8, pc->cv + mby * 8 * cs + mbx * 8 };
    for (int k = 0; k < 6; k++) {
        int coded = (cbp >> (5 - k)) & 1;
        if (!intra && !coded) continue;
        int rows = read_block(pc, intra, coded);
        if (rows < 0) {
            memset(pc->d->block, 0, sizeof pc->d->block);
            return -1;
        }
        if (intra) idct_put(pc->d->block, (uint32_t)rows, dst[k], k < 4 ? ys : cs);
        else idct_add(pc->d->block, (uint32_t)rows, dst[k], k < 4 ? ys : cs);
    }
    return 0;
}

static int decode_mb(pic_t *pc, int mbx, int mby) {
    h263_dec_t *d = pc->d;
    bits_t *b = &pc->b;
    int mcbpc;

    for (;;) {
        if (!pc->intra_pic && br_bit(b)) {        /* COD = 1: not coded */
            copy_mb(pc, mbx, mby);
            set_mb_mv(d, mbx, mby, 0, 0);
            return 0;
        }
        mcbpc = vlc_get(b, pc->intra_pic ? d->mcbpc_i : d->mcbpc_p, 9);
        if (mcbpc < 0) return -1;
        if (mcbpc != 0xFF) break;                  /* stuffing: read again */
        if (br_overrun(b)) return -1;
    }
    int type = mcbpc >> 2;
    if (type == 2) return -1;                      /* INTER4V needs Annex F */
    int intra = type >= 3;
    int cbpy = vlc_get(b, d->cbpy, 6);
    if (cbpy < 0) return -1;
    if (!intra) cbpy ^= 15;
    if (type == 1 || type == 4) {
        static const int8_t DQ[4] = { -1, -2, 1, 2 };
        int q = pc->quant + DQ[br_get(b, 2)];
        pc->quant = q < 1 ? 1 : (q > 31 ? 31 : q);
    }
    if (intra) {
        set_mb_mv(d, mbx, mby, 0, 0);
    } else {
        int px, py;
        predict_mv(pc, mbx, mby, &px, &py);
        int dx = mvd_get(d, b), dy;
        if (dx == 0x7FFF || (dy = mvd_get(d, b)) == 0x7FFF) return -1;
        int mx = px + dx, my = py + dy;
        if (mx < -32) mx += 64; else if (mx > 31) mx -= 64;
        if (my < -32) my += 64; else if (my > 31) my -= 64;
        set_mb_mv(d, mbx, mby, mx, my);

        const int ys = d->ystride, cs = d->cstride;
        mc_block(pc->cy + mby * 16 * ys + mbx * 16, pc->ry, ys,
                 mbx * 32 + mx, mby * 32 + my, 16, d->width, d->height);
        /* chroma: luma vector / 2, quarter positions rounded to half (6.1.1) */
        int cx = (mx >> 1) | (mx & 1), cy = (my >> 1) | (my & 1);
        int co = mby * 8 * cs + mbx * 8;
        mc_block(pc->cu + co, pc->ru, cs, mbx * 16 + cx, mby * 16 + cy, 8, d->width / 2, d->height / 2);
        mc_block(pc->cv + co, pc->rv, cs, mbx * 16 + cx, mby * 16 + cy, 8, d->width / 2, d->height / 2);
    }
    return decode_blocks(pc, mbx, mby, intra, cbpy << 2 | (mcbpc & 3));
}

/* At a GOB boundary: GBSC (after optional zero stuffing) + GN, GSBI, GFID,
 * GQUANT. Returns the GOB number, -1 if there is no header, -2 at a picture
 * start or end of sequence. */
static int read_gob_header(pic_t *pc) {
    bits_t *b = &pc->b;
    if (br_show(b, 16) != 0) return -1;            /* MB data never has 16 zeros */
    int n = 0;
    while (br_bit(b) == 0)
        if (++n > 32 || br_overrun(b)) return -2;
    int gn = (int)br_get(b, 5);
    if (gn == 0 || gn == 31) return -2;            /* next PSC / EOS */
    if (pc->cpm) br_skip(b, 2);      /* GSBI */
    br_skip(b, 2);                                 /* GFID */
    int q = (int)br_get(b, 5);
    if (q) pc->quant = q;
    return gn;
}

int h263_dec_decode(h263_dec_t *d, const uint8_t *buf, uint32_t len) {
    pic_t pc;
    pic_hdr_t ph;
    if (!d || !buf) return H263_ERR_SYNTAX;
    br_init(&pc.b, buf, len);
    int rc = parse_header(&pc.b, &ph);
    if (rc != H263_OK) return rc;
    if (ph.info.width != d->width || ph.info.height != d->height) return H263_ERR_SIZE;

    pc.d = d;
    pc.quant = ph.quant;
    pc.intra_pic = ph.info.intra;
    pc.cpm = ph.cpm;
    pc.slice_mb = 0;
    pc.cy = plane_y(d, 0); pc.cu = plane_u(d, 0); pc.cv = plane_v(d, 0);
    pc.ry = plane_y(d, 1); pc.ru = plane_u(d, 1); pc.rv = plane_v(d, 1);

    rc = H263_OK;
    int mby = 0, mbx = 0;
    for (; mby < d->mb_h; mby++) {
        mbx = 0;
        if (mby > 0) {
            int gn = read_gob_header(&pc);   /* one GOB = one MB row up to CIF */
            if (gn == -2 || gn >= d->mb_h || (gn >= 0 && gn < mby)) { rc = H263_ERR_DATA; break; }
            if (gn >= 0) {
                for (; mby < gn; mby++)      /* lost GOBs: keep the old picture there */
                    for (mbx = 0; mbx < d->mb_w; mbx++) {
                        copy_mb(&pc, mbx, mby);
                        set_mb_mv(d, mbx, mby, 0, 0);
                    }
                pc.slice_mb = mby * d->mb_w;
            }
        }
        for (mbx = 0; mbx < d->mb_w; mbx++) {
            if (decode_mb(&pc, mbx, mby) != 0 || br_overrun(&pc.b)) { rc = H263_ERR_DATA; break; }
        }
        if (rc != H263_OK) break;
    }
    if (rc != H263_OK) {                     /* conceal the rest from the reference */
        for (; mby < d->mb_h; mby++, mbx = 0)
            for (; mbx < d->mb_w; mbx++) {
                copy_mb(&pc, mbx, mby);
                set_mb_mv(d, mbx, mby, 0, 0);
            }
    }

    extend_edges(pc.cy, d->ystride, d->width, d->height, PAD_Y);
    extend_edges(pc.cu, d->cstride, d->width / 2, d->height / 2, PAD_C);
    extend_edges(pc.cv, d->cstride, d->width / 2, d->height / 2, PAD_C);
    uint8_t *t = d->frame[0];
    d->frame[0] = d->frame[1];
    d->frame[1] = t;
    return rc;
}
