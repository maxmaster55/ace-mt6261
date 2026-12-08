#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/player_core.h"
#include "../src/ace_jpeg.h"
#include "../src/ace_path.h"
#include "../src/ace_resume.h"
#include "../src/av_sync.h"
#include <stddef.h>

typedef struct {
    FILE *fp;
    uint64_t sz;
} file_ctx_t;

static int f_read(void *ctx, void *buf, uint32_t len) {
    file_ctx_t *c = (file_ctx_t *)ctx;
    return (int)fread(buf, 1, len, c->fp);
}

static int f_seek(void *ctx, uint64_t off) {
    file_ctx_t *c = (file_ctx_t *)ctx;
    return fseeko(c->fp, (off_t)off, SEEK_SET);
}

static uint64_t f_size(void *ctx) {
    return ((file_ctx_t *)ctx)->sz;
}

static ace_io_t open_file_io(const char *path, file_ctx_t *ctx) {
    ctx->fp = fopen(path, "rb");
    assert(ctx->fp != NULL);
    fseeko(ctx->fp, 0, SEEK_END);
    ctx->sz = (uint64_t)ftello(ctx->fp);
    fseeko(ctx->fp, 0, SEEK_SET);
    ace_io_t io = { ctx, f_read, f_seek, f_size };
    return io;
}

static void write_ppm(const char *path, const uint16_t *fb) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fprintf(f, "P6\n%d %d\n255\n", ACE_LCD_W, ACE_LCD_H);
    for (int i = 0; i < ACE_LCD_W * ACE_LCD_H; i++) {
        uint16_t p = fb[i];
        uint8_t rgb[3] = {
            (uint8_t)(((p >> 11) & 0x1F) * 255 / 31),
            (uint8_t)(((p >> 5)  & 0x3F) * 255 / 63),
            (uint8_t)(( p        & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void wire_player_buffers(ace_player_t *p) {
    static uint32_t v_sizes[1024];
    static uint64_t v_chunks[1024];
    static mp4_stsc_entry_t v_stsc[64];
    static mp4_stts_entry_t v_stts[64];
    static avi_frame_t avi_v[1024];
    static avi_frame_t avi_a[1024];

    p->mp4.video.sample_sizes = v_sizes;  p->mp4.video.max_samples = 1024;
    p->mp4.video.chunk_offsets = v_chunks; p->mp4.video.max_chunks = 1024;
    p->mp4.video.stsc = v_stsc;           p->mp4.video.max_stsc = 64;
    p->mp4.video.stts = v_stts;           p->mp4.video.max_stts = 64;
    p->avi.video_frames = avi_v;          p->avi.max_video_frames = 1024;
    p->avi.audio_chunks = avi_a;          p->avi.max_audio_chunks = 1024;
}

static void test_mp4(void) {
    file_ctx_t ctx;
    ace_io_t io = open_file_io("tests/fixtures/sample.mp4", &ctx);
    ace_player_t p;
    ace_player_init(&p);
    wire_player_buffers(&p);

    assert(ace_player_open(&p, io) == 0);
    assert(p.fmt == ACE_FMT_MP4);
    assert(p.src_w == 320 && p.src_h == 240);
    assert(p.frame_count == 5);
    assert(p.duration_ms == 250);

    uint8_t buf[512];
    ace_sample_loc_t meta;
    for (int i = 0; i < 5; i++) {
        ace_player_seek_to(&p, (uint32_t)i * 50u);
        assert(ace_player_advance(&p, 0) == 1);
        int n = ace_player_read_frame(&p, buf, sizeof(buf), &meta);
        assert(n > 0);
        char expected[32];
        snprintf(expected, sizeof(expected), "FRAME%02d_JPEG_DATA_", i);
        assert(memcmp(buf, expected, strlen(expected)) == 0);
        assert(meta.pts_ms == (uint32_t)(i * 50));
        assert(ace_player_advance(&p, 0) == 0); /* same frame stays on screen */
    }
    assert(!ace_player_is_mjpeg(&p) || p.mp4.video.codec_fourcc == 0x6D6A7061u);

    assert(mp4_seek_ms(&p.mp4.video, 125) == 2);
    assert(mp4_seek_ms(&p.mp4.video, 240) == 4);
    fclose(ctx.fp);
    printf("[PASS] MP4 demux + frame read + seek (320x240, 5 frames)\n");
}

/* ffmpeg's MP4 muxer tags MJPEG as 'mp4v' with esds objectTypeIndication 0x6C
 * (tests/data/ffmpeg_mjpeg_mp4v.mp4: ffmpeg -f lavfi testsrc 64x48 x3 -c:v mjpeg).
 * The device refused such clips until resolve_mp4v() read the esds. */
static void test_mp4_ffmpeg_mp4v_tag(void) {
    file_ctx_t ctx;
    ace_io_t io = open_file_io("tests/data/ffmpeg_mjpeg_mp4v.mp4", &ctx);
    ace_player_t p;
    ace_player_init(&p);
    wire_player_buffers(&p);
    assert(ace_player_open(&p, io) == 0);
    assert(ace_player_is_mjpeg(&p));
    assert(p.frame_count == 3);
    assert(p.mp4.video.width == 64 && p.mp4.video.height == 48);
    fclose(ctx.fp);
    printf("[PASS] ffmpeg 'mp4v'+esds(0x6C) MJPEG is recognised\n");
}

static void test_avi(void) {
    file_ctx_t ctx;
    ace_io_t io = open_file_io("tests/fixtures/sample.avi", &ctx);
    ace_player_t p;
    ace_player_init(&p);
    wire_player_buffers(&p);

    assert(ace_player_open(&p, io) == 0);
    assert(p.fmt == ACE_FMT_AVI);
    assert(p.src_w == 240 && p.src_h == 320);
    assert(p.frame_count == 4);
    assert(p.duration_ms == 160);

    uint8_t buf[512];
    ace_sample_loc_t meta;
    assert(ace_player_advance(&p, 0) == 1);
    int n = ace_player_read_frame(&p, buf, sizeof(buf), &meta);
    assert(n > 0 && memcmp(buf, "AVI_FRAME_00_", 13) == 0);
    assert(!ace_player_is_mjpeg(&p)); /* no strl in this fixture */
    assert(avi_seek_ms(&p.avi, 80) == 2);
    fclose(ctx.fp);
    printf("[PASS] AVI demux + frame read + seek (240x320, 4 frames)\n");
}

static void test_srt_zoom_pan_rotate(void) {
    FILE *sf = fopen("tests/fixtures/sample.srt", "rb");
    assert(sf != NULL);
    char sbuf[512];
    size_t slen = fread(sbuf, 1, sizeof(sbuf) - 1, sf);
    sbuf[slen] = '\0';
    fclose(sf);

    ace_player_t p;
    ace_player_init(&p);
    p.src_w = 320;
    p.src_h = 240;
    p.duration_ms = 6000;
    assert(srt_parse(&p.srt, sbuf, (uint32_t)slen) == 2);
    assert(strcmp(srt_find_active(&p.srt, 1000), "Hello Ace MT6261!") == 0);
    assert(srt_find_active(&p.srt, 2800) == NULL);
    assert(strcmp(srt_find_active(&p.srt, 4000), "Zoom + MP4 working") == 0);

    /* Create a 320x240 RGB565 quadrant test pattern:
     * TL=Red, TR=Green, BL=Blue, BR=White */
    static uint16_t src[320 * 240];
    static uint16_t fb[ACE_LCD_W * ACE_LCD_H];
    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < 320; x++) {
            if (x < 160 && y < 120) src[y * 320 + x] = 0xF800;      /* Red */
            else if (x >= 160 && y < 120) src[y * 320 + x] = 0x07E0; /* Green */
            else if (x < 160 && y >= 120) src[y * 320 + x] = 0x001F; /* Blue */
            else src[y * 320 + x] = 0xFFFF;                          /* White */
        }
    }

    /* 1x portrait */
    p.pts_ms = 1000;
    ace_player_render(&p, src, fb);
    write_ppm("tests/fixtures/preview_1x.ppm", fb);

    /* Cycle zoom: 1x -> 1.5x -> 2x, then pan right+down into White quadrant */
    ace_player_handle_key(&p, ACE_KEY_HASH);
    assert(p.view.zoom_q8 == ACE_ZOOM_1_5X);
    ace_player_handle_key(&p, ACE_KEY_HASH);
    assert(p.view.zoom_q8 == ACE_ZOOM_2X);
    for (int i = 0; i < 6; i++) {
        ace_player_handle_key(&p, ACE_KEY_RIGHT);
        ace_player_handle_key(&p, ACE_KEY_DOWN);
    }
    /* Pan must be clamped to max_px = (320 - 160)/2 = 80, max_py = (240 - 120)/2 = 60 */
    assert(p.view.pan_x == 80 && p.view.pan_y == 60);
    p.pts_ms = 4000;
    ace_player_render(&p, src, fb);
    /* Center pixel of framebuffer MUST be White (0xFFFF) since we panned to BR quadrant! */
    assert(fb[(ACE_LCD_H / 2) * ACE_LCD_W + (ACE_LCD_W / 2)] == 0xFFFF);
    write_ppm("tests/fixtures/preview_2x_pan.ppm", fb);

    /* Toggle 90° Landscape + Speed + A-B loop */
    ace_player_handle_key(&p, ACE_KEY_STAR);
    assert(p.view.rotate_90 == 1);
    ace_player_handle_key(&p, ACE_KEY_1);
    assert(p.speed_q4 == 24); /* 1.5x */
    ace_player_handle_key(&p, ACE_KEY_2);
    assert(p.ab_state == 1);
    ace_player_render(&p, src, fb);
    write_ppm("tests/fixtures/preview_2x_landscape.ppm", fb);

    /* Reset zoom */
    ace_player_handle_key(&p, ACE_KEY_0);
    assert(p.view.zoom_q8 == ACE_ZOOM_1X && p.view.pan_x == 0 && p.view.pan_y == 0);
    printf("[PASS] SRT + Zoom (1x..4x) + Pan Clamping + 90deg Landscape + OSD\n");
}


/* Lazy (file-backed) stsz/stco must return the same samples as the array mode,
 * across the 64-entry cache window and multi-sample chunks, for stco and co64. */
static void test_mp4_lazy_index(void) {
    const char *files[] = { "tests/fixtures/long.mp4", "tests/fixtures/long_co64.mp4" };
    for (int f = 0; f < 2; f++) {
        file_ctx_t ctx;
        ace_io_t io = open_file_io(files[f], &ctx);
        static mp4_demux_t d;
        static mp4_stsc_entry_t stsc[8];
        static mp4_stts_entry_t stts[8];
        mp4_init(&d, io);
        d.video.stsc = stsc; d.video.max_stsc = 8;
        d.video.stts = stts; d.video.max_stts = 8;
        assert(mp4_open(&d) == 0);
        assert(d.video.sample_count == 200 && d.video.chunk_count == 67);
        assert(d.video.sample_sizes == NULL && d.video.chunk_offsets == NULL);
        uint8_t buf[64];
        /* forward, then backwards (forces cache refills), then random */
        for (int pass = 0; pass < 3; pass++) {
            for (int k = 0; k < 200; k++) {
                int i = pass == 0 ? k : pass == 1 ? 199 - k : (k * 73) % 200;
                ace_sample_loc_t m;
                int n = mp4_read_sample(&d, &d.video, (uint32_t)i, buf, sizeof(buf), &m);
                char want[16];
                snprintf(want, sizeof(want), "LONG%04d", i);
                assert(n == (int)(8 + (i % 7) * 3));
                assert(memcmp(buf, want, 8) == 0);
                assert(m.pts_ms == (uint32_t)i * 50u);
            }
        }
        /* undersized destination: -2 with meta telling the needed size */
        ace_sample_loc_t m;
        assert(mp4_read_sample(&d, &d.video, 6, buf, 4, &m) == -2 && m.size == 8 + 6 * 3);
        fclose(ctx.fp);
    }
    printf("[PASS] MP4 lazy index (stsz/stco/co64 window cache, 200 samples)\n");
}

static void test_avi_idx1(void) {
    const char *files[] = { "tests/fixtures/mjpeg_idx1.avi", "tests/fixtures/mjpeg_idx1_abs.avi",
                            "tests/fixtures/mjpeg_noaudio.avi" };
    const uint32_t counts[] = { 4, 4, 2 };
    for (int f = 0; f < 3; f++) {
        file_ctx_t ctx;
        ace_io_t io = open_file_io(files[f], &ctx);
        static avi_demux_t a;
        static avi_frame_t vf[16], af[16];
        avi_init(&a, io);
        assert(avi_probe(&a) == 0);
        assert(a.total_frames == counts[f] && a.width == 64 && a.height == 48);
        assert(avi_is_mjpeg(&a) && a.video_stream == 0);
        a.video_frames = vf; a.max_video_frames = 16;
        a.audio_chunks = af; a.max_audio_chunks = 16;
        assert(avi_open(&a) == 0);
        assert(a.video_count == counts[f]);
        assert(a.audio_count == (f == 2 ? 0u : counts[f]));
        uint8_t buf[1024];
        for (uint32_t i = 0; i < a.video_count; i++) {
            int n = avi_read_video_frame(&a, i, buf, sizeof(buf), NULL);
            assert(n > 4 && buf[0] == 0xFF && buf[1] == 0xD8); /* SOI at payload start */
        }
        assert(avi_duration_ms(&a) == counts[f] * 50u);
        fclose(ctx.fp);
    }
    printf("[PASS] AVI strl/strf MJPG detection + idx1 (relative/absolute) + movi fallback\n");
}

static uint8_t g_jpeg_pool[ACE_JPEG_POOL_SIZE];

static int near565(uint16_t px, int r, int g, int b) {
    int pr = (px >> 11) << 3, pg = ((px >> 5) & 63) << 2, pb = (px & 31) << 3;
    return abs(pr - r) < 40 && abs(pg - g) < 40 && abs(pb - b) < 40;
}

static uint32_t read_whole(const char *path, uint8_t *buf, uint32_t cap) {
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    uint32_t n = (uint32_t)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static void test_jpeg_decode(void) {
    static uint8_t jpg[4096], nodht[4096];
    uint32_t n1 = read_whole("tests/data/quadrants_64x48.jpg", jpg, sizeof(jpg));
    uint32_t n2 = read_whole("tests/fixtures/quadrants_nodht.jpg", nodht, sizeof(nodht));
    ace_jpeg_info_t info;
    assert(ace_jpeg_probe(g_jpeg_pool, sizeof(g_jpeg_pool), jpg, n1, &info) == 0);
    assert(info.width == 64 && info.height == 48);

    static uint16_t a[64 * 48], b[64 * 48];
    uint16_t w, h;
    assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), jpg, n1, 0, a, 64 * 48, &w, &h) == 0);
    assert(w == 64 && h == 48);
    assert(near565(a[10 * 64 + 10], 255, 0, 0));     /* TL red */
    assert(near565(a[10 * 64 + 50], 0, 255, 0));     /* TR green */
    assert(near565(a[40 * 64 + 10], 0, 0, 255));     /* BL blue */
    assert(near565(a[40 * 64 + 50], 255, 255, 255)); /* BR white */
    /* the DHT-less frame decodes with the built-in standard tables to the same pixels */
    assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), nodht, n2, 0, b, 64 * 48, &w, &h) == 0);
    assert(memcmp(a, b, sizeof(a)) == 0);
    /* 1/2 scale and output-capacity check */
    assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), jpg, n1, 1, b, 32 * 24, &w, &h) == 0);
    assert(w == 32 && h == 24 && near565(b[5 * 32 + 5], 255, 0, 0));
    assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), jpg, n1, 0, b, 100, &w, &h) == -2);
    /* garbage and truncated input fail cleanly */
    assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), (const uint8_t *)"hello", 5, 0, b, 100, &w, &h) < 0);
    assert(ace_jpeg_probe(g_jpeg_pool, sizeof(g_jpeg_pool), jpg, 40, &info) < 0);
    assert(ace_jpeg_pick_scale(320, 240, 320 * 240) == 0);
    assert(ace_jpeg_pick_scale(640, 480, 320 * 240) == 1);
    assert(ace_jpeg_pick_scale(1280, 720, 320 * 240) == 2);
    printf("[PASS] JPEG decode (TJpgDec RGB565, std-DHT injection, 1/2 scale, bounds)\n");
}

/* Container + codec check + decode, as the phone does it per frame. */
static void test_mjpeg_end_to_end(void) {
    const char *files[] = { "tests/fixtures/mjpeg.mp4", "tests/fixtures/mjpeg_idx1.avi" };
    for (int f = 0; f < 2; f++) {
        file_ctx_t ctx;
        ace_io_t io = open_file_io(files[f], &ctx);
        static ace_player_t p;
        static mp4_stsc_entry_t stsc[8];
        static mp4_stts_entry_t stts[8];
        static avi_frame_t vf[16];
        ace_player_init(&p);
        p.mp4.video.stsc = stsc; p.mp4.video.max_stsc = 8;
        p.mp4.video.stts = stts; p.mp4.video.max_stts = 8;
        p.avi.video_frames = vf; p.avi.max_video_frames = 16;
        assert(ace_player_open(&p, io) == 0);
        assert(ace_player_is_mjpeg(&p));
        static uint8_t cbuf[4096];
        static uint16_t frame[64 * 48];
        static uint16_t fb[ACE_LCD_W * ACE_LCD_H];
        for (uint32_t i = 0; i < p.frame_count; i++) {
            assert(ace_player_advance(&p, i == 0 ? 0 : 50) == 1);
            assert(p.frame_index == i);
            int n = ace_player_read_frame(&p, cbuf, sizeof(cbuf), NULL);
            assert(n > 0);
            uint16_t w, h;
            assert(ace_jpeg_decode(g_jpeg_pool, sizeof(g_jpeg_pool), cbuf, (uint32_t)n, 0, frame, 64 * 48, &w, &h) == 0);
            assert(w == 64 && h == 48 && near565(frame[40 * 64 + 50], 255, 255, 255));
        }
        p.src_w = 64; p.src_h = 48;
        ace_player_render(&p, frame, fb);
        fclose(ctx.fp);
    }
    printf("[PASS] MJPEG end-to-end (MP4 + AVI -> decode -> render)\n");
}

static void test_clock(void) {
    ace_player_t p;
    ace_player_init(&p);
    /* synthetic AVI timing: 100 frames @ 40 ms */
    static avi_frame_t vf[100];
    p.fmt = ACE_FMT_AVI;
    p.avi.video_frames = vf; p.avi.video_count = 100; p.avi.us_per_frame = 40000;
    p.frame_count = 100; p.duration_ms = 4000;

    assert(ace_player_advance(&p, 0) == 1 && p.frame_index == 0);
    p.shown_index = 0;
    assert(ace_player_ms_to_next(&p) == 40);
    assert(ace_player_advance(&p, 39) == 0);          /* not yet */
    assert(ace_player_advance(&p, 1) == 1 && p.frame_index == 1);
    p.shown_index = 1;
    assert(ace_player_advance(&p, 400) == 1 && p.frame_index == 11); /* late: skip to due frame */
    p.shown_index = 11;

    p.speed_q4 = 8; /* 0.5x */
    uint32_t t0 = p.pts_ms;
    for (int i = 0; i < 10; i++) ace_player_advance(&p, 3); /* 30 ms wall -> 15 ms media, no drift */
    assert(p.pts_ms == t0 + 15);
    assert(ace_player_ms_to_next(&p) == (480u - p.pts_ms) * 2u);
    p.speed_q4 = 32; /* 2x */
    t0 = p.pts_ms;
    ace_player_advance(&p, 100);
    assert(p.pts_ms == t0 + 200);
    p.speed_q4 = 16;

    p.paused = 1;
    t0 = p.pts_ms;
    ace_player_advance(&p, 1000);
    assert(p.pts_ms == t0);
    p.paused = 0;

    /* A-B loop */
    ace_player_seek_to(&p, 1000);
    ace_player_handle_key(&p, ACE_KEY_2);
    ace_player_seek_to(&p, 1500);
    ace_player_handle_key(&p, ACE_KEY_2);
    assert(p.ab_state == 2 && p.ab_a_ms == 1000 && p.ab_b_ms == 1500);
    ace_player_advance(&p, 600);
    assert(p.pts_ms == 1000 && p.frame_index == 25);
    ace_player_handle_key(&p, ACE_KEY_2);
    assert(p.ab_state == 0);

    /* end of clip pauses on the last frame; OK replays */
    ace_player_seek_to(&p, 3990);
    ace_player_advance(&p, 100);
    assert(p.ended && p.paused && p.pts_ms == 4000 && p.frame_index == 99);
    ace_player_handle_key(&p, ACE_KEY_OK);
    assert(!p.ended && !p.paused && p.pts_ms == 0);
    /* seeking back from the end resumes playback */
    ace_player_seek_to(&p, 4000);
    ace_player_advance(&p, 10);
    assert(p.ended);
    ace_player_handle_key(&p, ACE_KEY_LEFT); /* -10 s at 1x zoom */
    assert(!p.ended && !p.paused && p.pts_ms == 0);
    /* volume keys are independent of zoom */
    p.view.zoom_q8 = ACE_ZOOM_2X;
    uint8_t v = p.volume;
    ace_player_handle_key(&p, ACE_KEY_VOL_UP);
    assert(p.volume == v + 1);
    p.volume = ACE_VOL_MAX;
    ace_player_handle_key(&p, ACE_KEY_VOL_UP);
    assert(p.volume == ACE_VOL_MAX);
    printf("[PASS] Media clock (speed, skip-late, pause, A-B, end/replay, seek)\n");
}

static void test_path_resume(void) {
    static const uint16_t path[] = { 'E',':','\\','V','i','d','e','o','s','\\','c','l','i','p','.','M','P','4',0 };
    static const uint16_t noext[] = { 'E',':','\\','a','.','b','\\','c','l','i','p',0 };
    uint16_t out[ACE_UCS2_PATH_CAP];
    assert(ace_ucs2_len(path) == 18);
    assert(ace_ucs2_ext_is(path, "mp4") && !ace_ucs2_ext_is(path, "avi") && !ace_ucs2_ext_is(path, "mp"));
    assert(ace_ucs2_replace_ext(out, ACE_UCS2_PATH_CAP, path, "srt") == 0);
    assert(ace_ucs2_len(out) == 18 && out[15] == 's' && out[17] == 't' && out[14] == '.');
    assert(ace_ucs2_replace_ext(out, ACE_UCS2_PATH_CAP, noext, "srt") == 0);  /* dot in dir is not an ext */
    assert(ace_ucs2_len(out) == 15 && out[10] == 'p' && out[11] == '.');
    assert(ace_ucs2_replace_ext(out, 10, path, "srt") == -1 && out[0] == 0);
    assert(ace_ucs2_on_drive(out, ACE_UCS2_PATH_CAP, path, "aceplayer.res") == 0);
    assert(out[0] == 'E' && out[2] == '\\' && out[3] == 'a' && ace_ucs2_len(out) == 16);
    assert(ace_ucs2_copy(out, 5, path) == -1 && ace_ucs2_copy(out, 19, path) == 0);
    static const uint16_t upper[] = { 'E',':','\\','V','I','D','E','O','S','\\','C','L','I','P','.','m','p','4',0 };
    assert(ace_ucs2_hash(path) == ace_ucs2_hash(upper));
    assert(ace_ucs2_hash(path) != ace_ucs2_hash(noext));

    static ace_resume_db_t db, db2;
    ace_resume_init(&db);
    assert(ace_resume_get(&db, 1) == 0);
    for (uint32_t i = 1; i <= ACE_RESUME_SLOTS + 5; i++) ace_resume_put(&db, i, i * 1000);
    assert(ace_resume_get(&db, 1) == 0 && ace_resume_get(&db, 5) == 0);   /* evicted oldest */
    assert(ace_resume_get(&db, 6) == 6000 && ace_resume_get(&db, ACE_RESUME_SLOTS + 5) == (ACE_RESUME_SLOTS + 5) * 1000);
    ace_resume_put(&db, 6, 0);
    assert(ace_resume_get(&db, 6) == 0);
    ace_resume_load(&db2, &db, sizeof(db));
    assert(ace_resume_get(&db2, 7) == 7000);
    ace_resume_load(&db2, "junk", 4);
    assert(db2.magic == ACE_RESUME_MAGIC && ace_resume_get(&db2, 7) == 0);
    /* volume: unset -> default; persisted with the table; v1 files migrate */
    assert(ace_resume_get_volume(&db, 8, 15) == 8);
    db.volume = 3;
    ace_resume_load(&db2, &db, sizeof(db));
    assert(ace_resume_get_volume(&db2, 8, 15) == 3);
    db.volume = 99;
    assert(ace_resume_get_volume(&db, 8, 15) == 8);
    db.magic = ACE_RESUME_MAGIC_V1;
    ace_resume_load(&db2, &db, (uint32_t)offsetof(ace_resume_db_t, volume));
    assert(db2.magic == ACE_RESUME_MAGIC && ace_resume_get(&db2, 7) == 7000);
    assert(ace_resume_get_volume(&db2, 8, 15) == 8);
    ace_resume_load(&db2, &db, sizeof(db));            /* full size but old magic: reject */
    assert(ace_resume_get(&db2, 7) == 0);
    assert(ace_resume_start_ms(3000, 60000) == 0);
    assert(ace_resume_start_ms(30000, 60000) == 28000);
    assert(ace_resume_start_ms(57000, 60000) == 0);
    printf("[PASS] UCS-2 path helpers + resume store\n");
}

/* ---- audio sync: fake MDI audio that records the calls ------------------ */

#define T(ms) ((uint32_t)((((uint64_t)(ms) << 15) + 999u) / 1000u))  /* ms -> 32 kHz ticks, rounded up */

static struct {
    ace_av_t *av;
    char log[256];          /* one letter per call: P play, S stop, Z pause, R resume, G progress */
    uint32_t play_ms[16];
    uint32_t nplay;
    uint8_t play_speed;     /* speed_q4 of the last successful play */
    uint32_t speeds;        /* sidecars present: bit speed_q4 / 8 */
    int play_ret, pause_ret, resume_ret, prog_ret;
    uint32_t prog_ms;
    uint32_t cur_tag;       /* tag of the "firmware's" current play */
    int stale_cbs;          /* -9006 delivered for our own stop */
} fk;

static void fk_log(char c) { size_t n = strlen(fk.log); assert(n + 1 < sizeof(fk.log)); fk.log[n] = c; fk.log[n + 1] = 0; }
#define SPD(q) (1u << ((q) / 8u))
static int fk_play(uint32_t ms, uint8_t speed_q4, uint32_t tag) {
    fk_log('P');
    assert(fk.speeds & SPD(speed_q4));      /* never asked to play a missing sidecar */
    if (fk.play_ret == 0) { fk.play_ms[fk.nplay++ & 15] = ms; fk.cur_tag = tag; fk.play_speed = speed_q4; }
    return fk.play_ret;
}
static uint32_t last_play(void) { return fk.play_ms[(fk.nplay - 1) & 15]; }
static int fk_has_speed(uint8_t speed_q4) { return (fk.speeds & SPD(speed_q4)) != 0; }
static void fk_stop(void) {
    fk_log('S');
    /* the firmware calls the callback with -9006 synchronously from stop */
    uint32_t before = fk.av->tag;
    ace_av_on_result(fk.av, ACE_AV_RES_TERMINATED, fk.cur_tag);
    fk.stale_cbs++;
    assert(fk.av->tag == before);
}
static int fk_pause(uint32_t tag) { fk_log('Z'); assert(tag == fk.cur_tag); return fk.pause_ret; }
static int fk_resume(uint32_t tag) { fk_log('R'); assert(tag == fk.cur_tag); return fk.resume_ret; }
static int fk_progress(uint32_t *ms) { fk_log('G'); *ms = fk.prog_ms; return fk.prog_ret; }
static const ace_av_ops_t fk_ops = { fk_play, fk_stop, fk_pause, fk_resume, fk_progress, fk_has_speed };

static void fk_reset(ace_av_t *av) {
    memset(&fk, 0, sizeof(fk));
    fk.av = av;
    fk.speeds = SPD(ACE_SPEED_1X);
    ace_av_init(av, &fk_ops);
}

static int log_is(const char *want) {
    int ok = strcmp(fk.log, want) == 0;
    if (!ok) fprintf(stderr, "audio calls: got \"%s\", want \"%s\"\n", fk.log, want);
    fk.log[0] = 0;
    return ok;
}

static void av_player(ace_player_t *p, uint32_t pts) {
    static avi_frame_t vf[1000];
    ace_player_init(p);
    p->fmt = ACE_FMT_AVI;
    p->avi.video_frames = vf; p->avi.video_count = 1000; p->avi.us_per_frame = 40000;
    p->frame_count = 1000; p->duration_ms = 40000;
    ace_player_seek_to(p, pts);
}

static void test_av_sync(void) {
    ace_av_t av;
    ace_player_t p;
    uint32_t now = 0x7FFFF000u, ms = 0;   /* near the 32-bit wrap of the tick counter */

    /* no sidecar: nothing is ever called, the video clock runs */
    ace_av_init(&av, NULL);
    av_player(&p, 1000);
    ace_av_update(&av, &p, now);
    ace_av_seek(&av);
    ace_av_stop(&av);
    assert(ace_av_clock(&av, now, &ms) == 0);
    assert(ace_av_advance(&av, &p, 100, now) == 1 && p.pts_ms == 1100);

    /* start: play at the position; video clock until the audio is seen running */
    fk_reset(&av);
    av_player(&p, 5000);
    ace_av_advance(&av, &p, 0, now);
    assert(log_is("P") && fk.play_ms[0] == 5000 && av.state == ACE_AV_PLAYING);
    fk.prog_ms = 5000;                                     /* not moving yet */
    now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 0 && log_is("G"));
    now += T(50);
    assert(ace_av_clock(&av, now, &ms) == 0 && log_is(""));  /* poll interval not elapsed */
    now += T(50);
    fk.prog_ms = 5120;                                     /* running: lock */
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 5120 && log_is("G"));
    /* interpolation between polls with the 32 kHz tick */
    now += T(200);
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 5320 && log_is(""));
    now += T(100);                                         /* 300 ms since the poll: re-anchor */
    fk.prog_ms = 5400;                                     /* audio a bit behind */
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 5400 && log_is("G"));
    /* audio master drives the video; the video never steps back, it holds */
    av_player(&p, 5450);
    p.shown_index = p.frame_index;
    now += T(10);
    assert(ace_av_advance(&av, &p, 500, now) == 0 && p.pts_ms == 5450);  /* wall 500 ignored */
    now += T(90);
    ace_av_advance(&av, &p, 90, now);
    assert(p.pts_ms == 5500 && log_is(""));

    /* pause / resume pass the same tag; resume re-locks from the paused position */
    p.paused = 1;
    ace_av_update(&av, &p, now);
    assert(log_is("Z") && av.state == ACE_AV_PAUSED && ace_av_clock(&av, now, &ms) == 0);
    now += T(5000);
    p.paused = 0;
    ace_av_update(&av, &p, now);
    assert(log_is("R") && av.state == ACE_AV_PLAYING && !av.locked);
    assert(ace_av_clock(&av, now, &ms) == 0 && log_is("G"));  /* first reading, 5400 */
    fk.prog_ms = 5560;
    now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 5560);
    fk.log[0] = 0;

    /* seek: stop + play at the new position; our own -9006 is ignored */
    ace_player_seek_to(&p, 20000);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is("SP") && fk.play_ms[1] == 20000 && av.state == ACE_AV_PLAYING && !av.failed);
    assert(fk.stale_cbs == 1);
    /* seek while paused: stop now, play at the target on resume */
    p.paused = 1;
    ace_av_update(&av, &p, now);
    assert(log_is("Z"));
    ace_player_seek_to(&p, 30000);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is("S") && av.state == ACE_AV_OFF);
    p.paused = 0;
    ace_av_update(&av, &p, now);
    assert(log_is("P") && fk.play_ms[2] == 30000);
    /* pause refused (-9024): stop instead, resume replays from the position */
    fk.pause_ret = -9024;
    p.paused = 1;
    ace_av_update(&av, &p, now);
    assert(log_is("ZS") && av.state == ACE_AV_OFF);
    fk.pause_ret = 0;
    p.paused = 0;
    ace_av_update(&av, &p, now);
    assert(log_is("P") && fk.play_ms[3] == 30000);

    /* speed: each speed plays its own time-stretched sidecar from video / speed
     * and the clock is file position x speed; a speed without one is silent */
    fk.speeds = SPD(ACE_SPEED_1X) | SPD(24) | SPD(32);     /* no 0.5x sidecar */
    p.speed_q4 = 24;                                        /* 1.5x: other file */
    ace_av_update(&av, &p, now);
    assert(log_is("SP") && last_play() == 20000 && fk.play_speed == 24 && av.state == ACE_AV_PLAYING);
    fk.prog_ms = 20000; now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 0);               /* first reading */
    fk.prog_ms = 20100; now += T(100);                      /* lock: file 20100 = video 30150 */
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 30150);
    now += T(200);                                          /* 200 ms real = 300 ms video */
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 30450 && log_is("GG"));
    ace_av_advance(&av, &p, 0, now);
    assert(p.pts_ms == 30450 && log_is(""));
    /* pause / resume at speed: same file, re-lock from the mapped position */
    p.paused = 1;
    ace_av_update(&av, &p, now);
    assert(log_is("Z") && av.state == ACE_AV_PAUSED);
    p.paused = 0;
    ace_av_update(&av, &p, now);
    assert(log_is("R") && av.state == ACE_AV_PLAYING && av.start_ms == 20300);
    /* seek at speed: stop + play the same file at the mapped position */
    ace_player_seek_to(&p, 36000);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is("SP") && last_play() == 24000 && fk.play_speed == 24);
    /* A-B loop at speed: the audio clock (x 1.5) passes B, wrap re-plays at A / 1.5 */
    p.ab_state = 2; p.ab_a_ms = 36000; p.ab_b_ms = 37000;
    fk.prog_ms = 24000; now += T(100); ace_av_clock(&av, now, &ms);
    fk.prog_ms = 24100; now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 36150);
    ace_av_advance(&av, &p, 0, now);
    assert(p.pts_ms == 36150);
    fk.log[0] = 0;
    fk.prog_ms = 24700; now += T(600);                      /* video 37050 > B */
    ace_av_advance(&av, &p, 600, now);
    assert(p.pts_ms == 36000 && log_is("GSP") && last_play() == 24000 && fk.play_speed == 24);
    p.ab_state = 0;
    /* 2x: switch files again */
    p.speed_q4 = 32;
    ace_av_update(&av, &p, now);
    assert(log_is("SP") && last_play() == 18000 && fk.play_speed == 32);
    /* 0.5x has no sidecar: stop, silent, wall clock; nothing else is called */
    p.speed_q4 = 8;
    ace_av_update(&av, &p, now);
    assert(log_is("S") && av.state == ACE_AV_OFF && ace_av_clock(&av, now, &ms) == 0);
    ace_av_advance(&av, &p, 1000, now);
    assert(p.pts_ms == 36500 && log_is(""));
    p.paused = 1; ace_av_update(&av, &p, now);
    p.paused = 0; ace_av_update(&av, &p, now);
    ace_player_seek_to(&p, 31500);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is(""));
    /* back to 1x: the 1x file at the video position */
    p.speed_q4 = ACE_SPEED_1X;
    ace_av_update(&av, &p, now);
    assert(log_is("P") && last_play() == 31500 && fk.play_speed == ACE_SPEED_1X);
    /* speed change while paused: stop now, the other file plays on resume */
    p.paused = 1;
    ace_av_update(&av, &p, now);
    assert(log_is("Z"));
    p.speed_q4 = 24;
    ace_av_update(&av, &p, now);
    assert(log_is("S") && av.state == ACE_AV_OFF);
    p.paused = 0;
    ace_av_update(&av, &p, now);
    assert(log_is("P") && last_play() == 21000 && fk.play_speed == 24);
    p.speed_q4 = ACE_SPEED_1X;
    ace_av_update(&av, &p, now);
    assert(log_is("SP") && last_play() == 31500 && fk.play_speed == ACE_SPEED_1X);

    /* A-B loop: the wrap back to A re-seeks the audio */
    p.ab_state = 2; p.ab_a_ms = 31000; p.ab_b_ms = 32000;
    fk.prog_ms = 31500;
    now += T(100);
    ace_av_clock(&av, now, &ms);                          /* first reading */
    fk.prog_ms = 31600;
    now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 1);
    fk.log[0] = 0;
    now += T(450);
    fk.prog_ms = 32050;                                   /* audio clock past B */
    ace_av_advance(&av, &p, 450, now);
    assert(p.pts_ms == 31000 && log_is("GSP") && last_play() == 31000);
    p.ab_state = 0;

    /* EOF (-9005): video clock takes over, no restart until a seek */
    ace_av_on_result(&av, ACE_AV_RES_EOF, av.tag);
    assert(av.state == ACE_AV_OFF && av.eof && ace_av_clock(&av, now, &ms) == 0);
    uint32_t t0 = p.pts_ms;
    ace_av_advance(&av, &p, 100, now);
    assert(p.pts_ms == t0 + 100 && log_is(""));
    ace_player_seek_to(&p, 1000);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is("P") && last_play() == 1000);
    /* stale callback (an older play's tag) is ignored */
    ace_av_on_result(&av, ACE_AV_RES_EOF, av.tag - 1);
    assert(av.state == ACE_AV_PLAYING);

    /* terminated by someone else: silent until the next start */
    ace_av_on_result(&av, ACE_AV_RES_TERMINATED, av.tag);
    assert(av.state == ACE_AV_OFF && av.failed);
    ace_av_update(&av, &p, now);
    assert(log_is(""));
    p.paused = 1; ace_av_update(&av, &p, now);
    p.paused = 0; ace_av_update(&av, &p, now);
    assert(log_is("P"));

    /* busy (in a call / recording): play refused, video-only, no retry storm */
    ace_av_stop(&av);
    fk.log[0] = 0;
    fk.play_ret = -9002;
    ace_av_update(&av, &p, now);
    ace_av_update(&av, &p, now);
    assert(log_is("P") && av.failed && ace_av_clock(&av, now, &ms) == 0);
    t0 = p.pts_ms;
    ace_av_advance(&av, &p, 40, now);
    assert(p.pts_ms == t0 + 40 && log_is(""));
    fk.play_ret = 0;

    /* readings that disagree with the video: never lock, stop polling */
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    fk.log[0] = 0;
    fk.prog_ms = 0; now += T(100); ace_av_clock(&av, now, &ms);
    fk.prog_ms = 9999000; now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 0 && av.no_lock);
    now += T(1000);
    assert(ace_av_clock(&av, now, &ms) == 0 && log_is("GG"));
    /* progress that counts from start_ms instead of the file start */
    ace_player_seek_to(&p, 10000);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    fk.log[0] = 0;
    fk.prog_ms = 0; now += T(100); ace_av_clock(&av, now, &ms);
    fk.prog_ms = 150; now += T(100);
    assert(ace_av_clock(&av, now, &ms) == 1 && ms == 10150);

    /* end of clip stops the audio; replay (OK) plays from 0 */
    ace_player_seek_to(&p, 39990);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    fk.log[0] = 0;
    ace_av_advance(&av, &p, 100, now);
    assert(p.ended && log_is("GS"));                   /* first progress poll, then stop */
    ace_player_handle_key(&p, ACE_KEY_OK);
    ace_av_seek(&av);
    ace_av_update(&av, &p, now);
    assert(log_is("P") && last_play() == 0);

    /* exit */
    ace_av_stop(&av);
    assert(log_is("S") && av.state == ACE_AV_OFF);
    assert(ace_av_ticks_to_ms(0xFFFFFFFFu) == 131071999u);

    /* time mapping and sidecar names (tools/ace_convert.py speed_tag) */
    assert(ace_av_to_file_ms(30000, 24) == 20000 && ace_av_to_video_ms(20000, 24) == 30000);
    assert(ace_av_to_file_ms(30000, 32) == 15000 && ace_av_to_video_ms(15000, 32) == 30000);
    assert(ace_av_to_file_ms(30000, 8) == 60000 && ace_av_to_video_ms(60000, 8) == 30000);
    assert(ace_av_to_file_ms(12345, ACE_SPEED_1X) == 12345 && ace_av_to_video_ms(12345, 0) == 12345);
    assert(ace_av_to_file_ms(0xF0000000u, 8) == 0xFFFFFFFFu);   /* saturates */
    assert(ace_av_to_video_ms(0xF0000000u, 32) == 0xFFFFFFFFu);
    char ext[16];
    static const struct { uint8_t q; const char *ext, *want; } names[] = {
        { 16, "mp3", "mp3" }, { 16, "amr", "amr" }, { 8, "mp3", "s050.mp3" },
        { 24, "amr", "s150.amr" }, { 32, "mp3", "s200.mp3" }, { 20, "mp3", "s125.mp3" },
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        assert(ace_av_sidecar_ext(ext, sizeof(ext), names[i].q, names[i].ext) == 0 &&
               strcmp(ext, names[i].want) == 0);
    for (uint32_t i = 0; i < ACE_SPEED_COUNT; i++)   /* every offered speed has a name */
        assert(ace_av_sidecar_ext(ext, sizeof(ext), ace_speed_levels[i], "mp3") == 0);
    assert(ace_av_sidecar_ext(ext, 8, 24, "mp3") == -1 && ext[0] == 0);   /* needs 9 */
    assert(ace_av_sidecar_ext(ext, 9, 24, "mp3") == 0);
    assert(ace_av_sidecar_ext(ext, 3, 16, "mp3") == -1);

    /* no has_speed op: only 1x has a sidecar */
    static const ace_av_ops_t only1x = { fk_play, fk_stop, fk_pause, fk_resume, fk_progress, NULL };
    fk_reset(&av);
    ace_av_init(&av, &only1x);
    av_player(&p, 3000);
    p.speed_q4 = 32;
    ace_av_update(&av, &p, now);
    assert(log_is(""));
    p.speed_q4 = ACE_SPEED_1X;
    ace_av_update(&av, &p, now);
    assert(log_is("P") && last_play() == 3000);
    printf("[PASS] Audio sync (master clock, pause/seek/A-B, speed sidecars + time mapping, EOF, -9006, busy)\n");
}

int main(void) {
    test_mp4();
    test_mp4_ffmpeg_mp4v_tag();
    test_avi();
    test_srt_zoom_pan_rotate();
    test_mp4_lazy_index();
    test_avi_idx1();
    test_jpeg_decode();
    test_mjpeg_end_to_end();
    test_clock();
    test_path_resume();
    test_av_sync();
    printf("ALL ACEPLAYER TESTS PASSED!\n");
    return 0;
}
