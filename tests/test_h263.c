/* test_h263.c - host tests for the H.263 path: decoder vs ffmpeg (PSNR),
 * 3GP/AVI codec dispatch, vid_seq ordering/seek, robustness against corrupt
 * data, and the fused YUV -> RGB565 zoom/rotate blit. Run by `make test`
 * after tests/gen_h263_ref.py unpacked the reference decodes. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/player_core.h"
#include "../src/h263_dec.h"
#include "../src/vid_seq.h"

#define DATA "tests/data/"
#define FIX  "tests/fixtures/"
#define MIN_PSNR 30.0

/* ------------------------------------------------------------- file io */

typedef struct { FILE *fp; uint64_t sz; } file_ctx_t;

static int f_read(void *c, void *buf, uint32_t len) { return (int)fread(buf, 1, len, ((file_ctx_t *)c)->fp); }
static int f_seek(void *c, uint64_t off) { return fseeko(((file_ctx_t *)c)->fp, (off_t)off, SEEK_SET); }
static uint64_t f_size(void *c) { return ((file_ctx_t *)c)->sz; }

static ace_io_t open_io(const char *path, file_ctx_t *c) {
    c->fp = fopen(path, "rb");
    if (!c->fp) { fprintf(stderr, "missing %s\n", path); exit(1); }
    fseeko(c->fp, 0, SEEK_END);
    c->sz = (uint64_t)ftello(c->fp);
    fseeko(c->fp, 0, SEEK_SET);
    ace_io_t io = { c, f_read, f_seek, f_size };
    return io;
}

static uint8_t *load(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "missing %s (run tests/gen_h263_ref.py)\n", path); exit(1); }
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*len);
    assert(b && fread(b, 1, *len, f) == *len);
    fclose(f);
    return b;
}

/* Player on a 3GP/MP4/AVI file with full in-RAM index tables. */
static void open_player(ace_player_t *p, file_ctx_t *fc, const char *path) {
    static uint32_t sizes[4096];
    static uint64_t chunks[4096];
    static mp4_stsc_entry_t stsc[256];
    static mp4_stts_entry_t stts[256];
    static avi_frame_t vf[4096], af[4096];
    ace_player_init(p);
    p->mp4.video.sample_sizes = sizes;  p->mp4.video.max_samples = 4096;
    p->mp4.video.chunk_offsets = chunks; p->mp4.video.max_chunks = 4096;
    p->mp4.video.stsc = stsc;           p->mp4.video.max_stsc = 256;
    p->mp4.video.stts = stts;           p->mp4.video.max_stts = 256;
    p->avi.video_frames = vf;           p->avi.max_video_frames = 4096;
    p->avi.audio_chunks = af;           p->avi.max_audio_chunks = 4096;
    assert(ace_player_open(p, open_io(path, fc)) == 0);
}

/* ------------------------------------------------------------- helpers */

static double psnr_frame(const ace_yuv_frame_t *f, const uint8_t *ref) {
    double se = 0;
    size_t n = 0;
    const int w = f->width, h = f->height;
    for (int y = 0; y < h; y++, n += (size_t)w)
        for (int x = 0; x < w; x++) { int d = f->y[y * f->y_stride + x] - ref[n + (size_t)x]; se += d * d; }
    for (int pl = 0; pl < 2; pl++) {
        const uint8_t *c = pl ? f->v : f->u;
        for (int y = 0; y < h / 2; y++, n += (size_t)w / 2)
            for (int x = 0; x < w / 2; x++) { int d = c[y * f->c_stride + x] - ref[n + (size_t)x]; se += d * d; }
    }
    return se == 0 ? 99.0 : 10.0 * log10(255.0 * 255.0 * (double)n / se);
}

typedef struct {
    ace_player_t p;
    file_ctx_t fc;
    h263_dec_t *dec;
    void *mem;
    uint8_t buf[256 * 1024];
    int decodes[64];
    int ndecodes;
} clip_t;

static void clip_open(clip_t *c, const char *path) {
    memset(c, 0, sizeof *c);
    open_player(&c->p, &c->fc, path);
    assert(ace_player_codec(&c->p) == ACE_VCODEC_H263);
    assert(!ace_player_is_mjpeg(&c->p));
    int n = ace_player_read_frame_at(&c->p, 0, c->buf, sizeof c->buf, NULL);
    h263_pic_info_t info;
    assert(n > 0 && h263_peek(c->buf, (uint32_t)n, &info) == H263_OK && info.intra);
    uint32_t sz = h263_dec_mem_size(info.width, info.height);
    assert(sz > 0);
    c->mem = malloc(sz);
    c->dec = h263_dec_init(c->mem, sz, info.width, info.height);
    assert(c->dec);
}

static void clip_close(clip_t *c) {
    free(c->mem);
    fclose(c->fc.fp);
}

/* vid_seq ops on a real clip (same as main_ace_os.c) */
static int op_is_key(void *ctx, uint32_t i) {
    clip_t *c = ctx;
    uint8_t hdr[16];
    h263_pic_info_t info;
    int n = ace_player_peek_frame(&c->p, i, hdr, sizeof hdr);
    if (n <= 0) return -1;
    return h263_peek(hdr, (uint32_t)n, &info) == H263_OK && info.intra;
}

static int op_decode(void *ctx, uint32_t i) {
    clip_t *c = ctx;
    int n = ace_player_read_frame_at(&c->p, i, c->buf, sizeof c->buf, NULL);
    if (n <= 0) return -1;
    if (c->ndecodes < 64) c->decodes[c->ndecodes++] = (int)i;
    int rc = h263_dec_decode(c->dec, c->buf, (uint32_t)n);
    return rc == H263_OK || rc == H263_ERR_DATA ? 0 : -1;
}

/* ---------------------------------------------------------------- tests */

/* Decode every frame in order and compare with ffmpeg's decode. */
static double decode_vs_ffmpeg(const char *clip_path, const char *ref_path, int expect_w, int expect_h,
                               uint8_t **planes_out) {
    clip_t *c = malloc(sizeof *c);
    clip_open(c, clip_path);
    size_t rlen;
    uint8_t *ref = load(ref_path, &rlen);
    const size_t fs = (size_t)expect_w * expect_h * 3 / 2;
    if (rlen != fs * c->p.frame_count) fprintf(stderr, "%s: %u frames, ref %zu\n", clip_path, c->p.frame_count, rlen / fs);
    assert(rlen == fs * c->p.frame_count);
    double minp = 99;
    for (uint32_t i = 0; i < c->p.frame_count; i++) {
        int n = ace_player_read_frame_at(&c->p, i, c->buf, sizeof c->buf, NULL);
        assert(n > 0);
        assert(h263_dec_decode(c->dec, c->buf, (uint32_t)n) == H263_OK);
        ace_yuv_frame_t f;
        h263_dec_frame(c->dec, &f);
        assert(f.width == expect_w && f.height == expect_h);
        double p = psnr_frame(&f, ref + fs * i);
        if (p < minp) minp = p;
        if (planes_out && i == c->p.frame_count - 1) {   /* last picture, packed */
            uint8_t *o = malloc(fs), *q = o;
            for (int y = 0; y < f.height; y++, q += f.width) memcpy(q, f.y + y * f.y_stride, f.width);
            for (int y = 0; y < f.height / 2; y++, q += f.width / 2) memcpy(q, f.u + y * f.c_stride, f.width / 2);
            for (int y = 0; y < f.height / 2; y++, q += f.width / 2) memcpy(q, f.v + y * f.c_stride, f.width / 2);
            *planes_out = o;
        }
    }
    free(ref);
    clip_close(c);
    free(c);
    assert(minp > MIN_PSNR);
    return minp;
}

static void test_decode_vs_ffmpeg(void) {
    double a = decode_vs_ffmpeg(DATA "h263_cif_sample13.3gp", FIX "h263_cif_sample13.yuv", 352, 288, NULL);
    uint8_t *last3gp = NULL, *lastavi = NULL;
    double b = decode_vs_ffmpeg(DATA "h263_qcif_pan.3gp", FIX "h263_qcif_pan.yuv", 176, 144, &last3gp);
    /* the AVI holds the same bitstream (fourcc H263): same pictures */
    double c = decode_vs_ffmpeg(DATA "h263_qcif_pan.avi", FIX "h263_qcif_pan.yuv", 176, 144, &lastavi);
    assert(memcmp(last3gp, lastavi, 176 * 144 * 3 / 2) == 0);
    free(last3gp);
    free(lastavi);
    printf("[PASS] H.263 vs ffmpeg: sample CIF 13 frames min PSNR %.1f dB, QCIF pan 3GP %.1f dB, AVI %.1f dB\n",
           a, b, c);
}

/* vid_seq with the real sample (I at 0 and 12): order, catch-up, seeks. */
static void test_vid_seq_sample(void) {
    clip_t *c = malloc(sizeof *c);
    clip_open(c, DATA "h263_cif_sample13.3gp");
    size_t rlen;
    uint8_t *ref = load(FIX "h263_cif_sample13.yuv", &rlen);
    const size_t fs = 352 * 288 * 3 / 2;
    ace_vseq_ops_t ops = { c, op_is_key, op_decode };
    ace_vseq_t s;
    ace_yuv_frame_t f;
    ace_vseq_init(&s, &ops);

    assert(ace_vseq_step(&s, 0) == 0 && c->ndecodes == 1);
    assert(ace_vseq_step(&s, 3) == 3 && c->ndecodes == 4);          /* 1, 2, 3 */
    /* 8 ahead, no keyframe in 4..11: catch up 4 per call */
    assert(ace_vseq_step(&s, 11) == 7 && ace_vseq_step(&s, 11) == 11 && c->ndecodes == 12);
    h263_dec_frame(c->dec, &f);
    assert(psnr_frame(&f, ref + 11 * fs) > MIN_PSNR);
    /* seek back to 5: restart at the keyframe 0, decoding in order */
    c->ndecodes = 0;
    assert(ace_vseq_step(&s, 5) == 3 && ace_vseq_step(&s, 5) == 5);
    assert(c->ndecodes == 6 && c->decodes[0] == 0 && c->decodes[5] == 5);
    h263_dec_frame(c->dec, &f);
    assert(psnr_frame(&f, ref + 5 * fs) > MIN_PSNR);
    /* jump ahead past the next keyframe: decode only 12 */
    c->ndecodes = 0;
    assert(ace_vseq_step(&s, 12) == 12 && c->ndecodes == 1 && c->decodes[0] == 12);
    h263_dec_frame(c->dec, &f);
    assert(psnr_frame(&f, ref + 12 * fs) > MIN_PSNR);
    free(ref);
    clip_close(c);
    free(c);
    printf("[PASS] vid_seq on the sample: in-order catch-up, seek back via keyframe, jump to keyframe\n");
}

/* vid_seq with fake ops: keyframe every 10, long GOP lag, no-key cache. */
static int fk_keys = 10, fk_peeks, fk_last;
static int fk_is_key(void *c, uint32_t i) { (void)c; fk_peeks++; return i % (uint32_t)fk_keys == 0; }
static int fk_decode(void *c, uint32_t i) { (void)c; fk_last = (int)i; return 0; }

static void test_vid_seq_fake(void) {
    ace_vseq_ops_t ops = { NULL, fk_is_key, fk_decode };
    ace_vseq_t s;
    ace_vseq_init(&s, &ops);
    assert(ace_vseq_step(&s, ACE_VSEQ_NONE) == ACE_VSEQ_NONE);
    /* resume in the middle: scan back to 20, decode 20..23 */
    assert(ace_vseq_step(&s, 25) == 23 && fk_peeks == 6);
    assert(ace_vseq_step(&s, 25) == 25);
    /* far ahead with keyframe 40 in between: jump there */
    fk_peeks = 0;
    assert(ace_vseq_step(&s, 43) == 43 && fk_peeks == 4);         /* 43, 42, 41, 40 */
    /* long GOP (keys only every 1000): falling behind keeps decoding in order
     * and remembers the frames already known not to be keys */
    fk_keys = 1000;
    ace_vseq_init(&s, &ops);
    assert(ace_vseq_step(&s, 0) == 0);
    fk_peeks = 0;
    assert(ace_vseq_step(&s, 30) == 4 && fk_peeks == 30);          /* 30..1 checked once */
    fk_peeks = 0;
    assert(ace_vseq_step(&s, 32) == 8 && fk_peeks == 2);           /* only 31, 32 are new */
    /* backward: back to keyframe 0, in order */
    assert(ace_vseq_step(&s, 2) == 2 && fk_last == 2);
    /* no keyframe within ACE_VSEQ_KEY_SCAN: decode the target on top */
    ace_vseq_init(&s, &ops);
    fk_peeks = 0;
    assert(ace_vseq_step(&s, 1500) == 1500 && fk_last == 1500 && fk_peeks == (int)ACE_VSEQ_KEY_SCAN + 1);
    fk_peeks = 0;
    assert(ace_vseq_step(&s, 1400) == 1400 && fk_last == 1400 && fk_peeks == 100);
    printf("[PASS] vid_seq: resume via keyframe, jump to keyframe, lag in long GOPs, no-key cache\n");
}

/* Header parsing and corrupt data never crash or overrun. */
typedef struct { uint8_t b[16]; int n; } bw_t;
static void bw_put(bw_t *w, uint32_t v, int bits) {
    while (bits--) {
        if (v >> bits & 1u) w->b[w->n >> 3] |= (uint8_t)(0x80u >> (w->n & 7));
        w->n++;
    }
}

static void test_h263_robust(void) {
    /* PSC, TR, PTYPE "10" + 3 flags + format + type + 4 option bits, PQUANT, CPM, PEI */
    static const struct { uint32_t fmt, opts; int rc; uint16_t w; } hdr[] = {
        { 2, 0, H263_OK, 176 }, { 1, 0, H263_OK, 128 }, { 3, 0, H263_OK, 352 },
        { 4, 0, H263_ERR_UNSUPPORTED, 0 }, { 7, 0, H263_ERR_UNSUPPORTED, 0 },
        { 2, 8, H263_ERR_UNSUPPORTED, 0 }, { 2, 2, H263_ERR_UNSUPPORTED, 0 }, { 0, 0, H263_ERR_SYNTAX, 0 },
    };
    for (unsigned i = 0; i < sizeof hdr / sizeof hdr[0]; i++) {
        bw_t w = { { 0 }, 0 };
        h263_pic_info_t info = { 0, 0, 0 };
        bw_put(&w, 0x20, 22); bw_put(&w, 7, 8); bw_put(&w, 2, 2); bw_put(&w, 0, 3);
        bw_put(&w, hdr[i].fmt, 3); bw_put(&w, 1, 1); bw_put(&w, hdr[i].opts, 4);
        bw_put(&w, 10, 5); bw_put(&w, 0, 2);
        assert(h263_peek(w.b, sizeof w.b, &info) == hdr[i].rc);
        if (hdr[i].rc == H263_OK) assert(info.width == hdr[i].w && !info.intra);
    }
    assert(h263_peek((const uint8_t *)"\0\0\0\0\0\0", 6, NULL) == H263_ERR_SYNTAX);
    assert(h263_dec_mem_size(320, 240) == 0 && h263_dec_mem_size(704, 576) == 0);

    /* truncations and bit flips of real pictures: errors, no crash, picture kept */
    clip_t *c = malloc(sizeof *c);
    clip_open(c, DATA "h263_qcif_pan.3gp");
    static uint8_t tmp[64 * 1024];
    uint32_t rng = 12345;
    int errors = 0;
    for (int round = 0; round < 300; round++) {
        uint32_t i = (uint32_t)round % c->p.frame_count;
        int n = ace_player_read_frame_at(&c->p, i, c->buf, sizeof c->buf, NULL);
        assert(n > 0 && n <= (int)sizeof tmp);
        memcpy(tmp, c->buf, (size_t)n);
        rng = rng * 1103515245u + 12345u;
        uint32_t len = (uint32_t)n;
        if (round % 3 == 0) len = 1 + (rng >> 8) % (uint32_t)n;           /* truncate */
        else for (int k = 0; k < 1 + round % 7; k++) {                     /* flip bits after the PSC */
            rng = rng * 1103515245u + 12345u;
            uint32_t bit = 32 + (rng >> 4) % (uint32_t)(n * 8 - 32);
            tmp[bit >> 3] ^= (uint8_t)(0x80u >> (bit & 7));
        }
        int rc = h263_dec_decode(c->dec, tmp, len);
        assert(rc <= 0 && rc >= H263_ERR_DATA);
        errors += rc != H263_OK;
    }
    assert(errors > 100);
    clip_close(c);
    free(c);
    printf("[PASS] H.263 header options/sizes refused, 300 corrupt/truncated pictures survived (%d errors)\n",
           errors);
}

/* Fused YUV blit == decode-to-RGB565 then RGB blit, for every view. */
static uint16_t ref_rgb565(int y, int u, int v) {
    double c = 1.164 * (y - 16), r = c + 1.596 * (v - 128), g = c - 0.391 * (u - 128) - 0.813 * (v - 128),
           b = c + 2.018 * (u - 128);
    int R = (int)lround(r < 0 ? 0 : r > 255 ? 255 : r), G = (int)lround(g < 0 ? 0 : g > 255 ? 255 : g),
        B = (int)lround(b < 0 ? 0 : b > 255 ? 255 : b);
    return (uint16_t)((R >> 3) << 11 | (G >> 2) << 5 | B >> 3);
}

static int close565(uint16_t a, uint16_t b) {
    int dr = abs((a >> 11) - (b >> 11)), dg = abs(((a >> 5) & 63) - ((b >> 5) & 63)), db = abs((a & 31) - (b & 31));
    return dr <= 1 && dg <= 1 && db <= 1;
}

static void test_yuv_blit(void) {
    enum { W = 176, H = 144, PAD = 8 };
    static uint8_t yb[(W + 2 * PAD) * H], ub[(W / 2 + PAD) * H / 2], vb[(W / 2 + PAD) * H / 2];
    static uint16_t rgb[W * H], fa[ACE_LCD_W * ACE_LCD_H], fb[ACE_LCD_W * ACE_LCD_H];
    ace_yuv_frame_t f = { yb + PAD, ub, vb, W + 2 * PAD, W / 2 + PAD, W, H, 1, 1 };  /* square, as the RGB path */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) yb[y * f.y_stride + PAD + x] = (uint8_t)(16 + (x * 7 + y * 3) % 220);
    for (int y = 0; y < H / 2; y++)
        for (int x = 0; x < W / 2; x++) {
            ub[y * f.c_stride + x] = (uint8_t)(16 + (x * 11) % 225);
            vb[y * f.c_stride + x] = (uint8_t)(16 + (y * 13 + x) % 225);
        }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            rgb[y * W + x] = ref_rgb565(f.y[y * f.y_stride + x], f.u[(y / 2) * f.c_stride + x / 2],
                                        f.v[(y / 2) * f.c_stride + x / 2]);
    static const ace_view_t views[] = {
        { ACE_ZOOM_1X, 0, 0, 0 }, { ACE_ZOOM_1X, 0, 0, 1 }, { ACE_ZOOM_2X, 30, -20, 0 },
        { ACE_ZOOM_3X, -50, 40, 1 }, { ACE_ZOOM_1_5X, 7, 3, 0 },
    };
    for (unsigned i = 0; i < sizeof views / sizeof views[0]; i++) {
        ace_view_t v = views[i];
        ace_view_clamp(&v, W, H);
        ace_zoom_blit_rgb565(rgb, W, H, fa, &v);
        ace_zoom_blit_yuv420(&f, fb, &v);
        for (int k = 0; k < ACE_LCD_W * ACE_LCD_H; k++) {
            if (!close565(fa[k], fb[k])) {
                fprintf(stderr, "view %u px %d: rgb %04x yuv %04x\n", i, k, fa[k], fb[k]);
                assert(0);
            }
        }
    }
    /* limits: white, black, saturated colours */
    static const struct { uint8_t y, u, v; uint16_t rgb; } lim[] = {
        { 235, 128, 128, 0xFFFF }, { 16, 128, 128, 0x0000 }, { 255, 255, 255, 0 }, { 0, 0, 0, 0 },
        { 81, 90, 240, 0 }, { 145, 54, 34, 0 }, { 41, 240, 110, 0 },
    };
    for (unsigned i = 0; i < sizeof lim / sizeof lim[0]; i++) {
        memset(yb, lim[i].y, sizeof yb);
        memset(ub, lim[i].u, sizeof ub);
        memset(vb, lim[i].v, sizeof vb);
        ace_view_t v = { ACE_ZOOM_1X, 0, 0, 0 };
        ace_zoom_blit_yuv420(&f, fb, &v);
        uint16_t px = fb[160 * ACE_LCD_W + 120];
        assert(lim[i].rgb || i < 2 ? px == lim[i].rgb : close565(px, ref_rgb565(lim[i].y, lim[i].u, lim[i].v)));
    }
    printf("[PASS] YUV420 -> RGB565 fused blit matches convert-then-blit (1x..3x, pan, landscape), limits\n");
}

/* Render the sample's first picture through the player (PPM preview). */
static void test_render_preview(void) {
    clip_t *c = malloc(sizeof *c);
    clip_open(c, DATA "h263_cif_sample13.3gp");
    int n = ace_player_read_frame_at(&c->p, 0, c->buf, sizeof c->buf, NULL);
    assert(h263_dec_decode(c->dec, c->buf, (uint32_t)n) == H263_OK);
    ace_yuv_frame_t f;
    h263_dec_frame(c->dec, &f);
    static uint16_t fb[ACE_LCD_W * ACE_LCD_H];
    c->p.src_w = f.width;
    c->p.src_h = f.height;
    c->p.view.rotate_90 = 1;
    /* 12:11 pixels: CIF is 4:3 and fills the 320x240 landscape screen; with
     * square pixels it is 293 wide, leaving black bars at screen rows 0..12
     * and 307..319 (no OSD here, it would cover them) */
    assert(f.par_num == 12 && f.par_den == 11);
    c->p.show_osd = 0;
    ace_yuv_frame_t sq = f;
    sq.par_num = sq.par_den = 0;
    ace_player_render_yuv(&c->p, &sq, fb);
    int lit_sq = 0, lit = 0;
    for (int i = 0; i < 13 * ACE_LCD_W; i++) lit_sq |= fb[i] | fb[ACE_LCD_W * ACE_LCD_H - 1 - i];
    ace_player_render_yuv(&c->p, &f, fb);
    for (int x = 0; x < ACE_LCD_W; x++) lit += fb[x] != 0 && fb[ACE_LCD_W * (ACE_LCD_H - 1) + x] != 0;
    assert(lit_sq == 0 && lit > ACE_LCD_W / 2);
    c->p.show_osd = 1;
    ace_player_render_yuv(&c->p, &f, fb);
    FILE *o = fopen(FIX "preview_h263_landscape.ppm", "wb");
    assert(o);
    fprintf(o, "P6\n%d %d\n255\n", ACE_LCD_W, ACE_LCD_H);
    for (int i = 0; i < ACE_LCD_W * ACE_LCD_H; i++) {
        uint8_t px[3] = { (uint8_t)((fb[i] >> 11) * 255 / 31), (uint8_t)(((fb[i] >> 5) & 63) * 255 / 63),
                          (uint8_t)((fb[i] & 31) * 255 / 31) };
        fwrite(px, 1, 3, o);
    }
    fclose(o);
    clip_close(c);
    free(c);
    printf("[PASS] H.263 picture rendered through ace_player_render_yuv (%s)\n", FIX "preview_h263_landscape.ppm");
}

int main(void) {
    test_decode_vs_ffmpeg();
    test_vid_seq_sample();
    test_vid_seq_fake();
    test_h263_robust();
    test_yuv_blit();
    test_render_preview();
    printf("ALL H.263 TESTS PASSED!\n");
    return 0;
}
