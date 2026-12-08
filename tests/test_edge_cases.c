/*
 * test_edge_cases.c - hostile and corner-case inputs for the portable core:
 * MP4 index (offset cursor, table overflow, missing duration), AVI index
 * sizing, card read failures, resume store sanitising, SRT line handling,
 * pixel aspect, OSD clock and screen re-entry state. MP4s are built in
 * memory so each test controls the exact boxes.
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/player_core.h"
#include "../src/ace_resume.h"

/* ------------------------------------------------------------ memory io */

typedef struct {
    const uint8_t *buf;
    uint32_t len, pos;
    long reads;         /* read calls */
    int fail;           /* 1: every read fails (card removed) */
} mem_io_t;

static int m_read(void *c, void *b, uint32_t n) {
    mem_io_t *m = (mem_io_t *)c;
    m->reads++;
    if (m->fail) return -1;
    if (m->pos >= m->len) return 0;
    uint32_t k = m->len - m->pos < n ? m->len - m->pos : n;
    memcpy(b, m->buf + m->pos, k);
    m->pos += k;
    return (int)k;
}

static int m_seek(void *c, uint64_t off) {
    mem_io_t *m = (mem_io_t *)c;
    if (off > m->len) return -1;
    m->pos = (uint32_t)off;
    return 0;
}

static uint64_t m_size(void *c) { return ((mem_io_t *)c)->len; }

static ace_io_t mem_io(mem_io_t *m, const uint8_t *buf, uint32_t len) {
    memset(m, 0, sizeof(*m));
    m->buf = buf;
    m->len = len;
    ace_io_t io = { m, m_read, m_seek, m_size };
    return io;
}

/* ---------------------------------------------------------- MP4 builder */

typedef struct { uint8_t *b; uint32_t n, cap; } bb_t;

static void bb_put(bb_t *bb, const void *p, uint32_t n) {
    if (bb->n + n > bb->cap) {
        bb->cap = (bb->n + n) * 2;
        bb->b = realloc(bb->b, bb->cap);
        assert(bb->b);
    }
    memcpy(bb->b + bb->n, p, n);
    bb->n += n;
}

static void be32(bb_t *bb, uint32_t v) {
    uint8_t x[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    bb_put(bb, x, 4);
}

static void zeros(bb_t *bb, uint32_t n) { while (n--) bb_put(bb, "", 1); }

static uint32_t box_begin(bb_t *bb, const char *type) {
    uint32_t at = bb->n;
    be32(bb, 0);
    bb_put(bb, type, 4);
    return at;
}

static void box_end(bb_t *bb, uint32_t at) {
    uint32_t sz = bb->n - at;
    bb->b[at] = (uint8_t)(sz >> 24); bb->b[at + 1] = (uint8_t)(sz >> 16);
    bb->b[at + 2] = (uint8_t)(sz >> 8); bb->b[at + 3] = (uint8_t)sz;
}

static uint32_t sample_size(uint32_t i) { return 8u + (i * 37u) % 29u; }

/* stts entries {count, delta}; stsc entries {first_chunk, spc} */
typedef struct {
    uint32_t nsamples;
    uint32_t timescale, mdhd_duration;
    const uint32_t (*stts)[2];
    uint32_t nstts;
    const uint32_t (*stsc)[2];
    uint32_t nstsc;
    uint32_t nchunks;           /* stco entries: chunk c starts at sample c * spc0 */
    uint32_t spc0;              /* samples per chunk used to lay out the chunks */
    uint32_t uniform;           /* stsz uniform size (0: per-sample sizes) */
} mp4_spec_t;

/* Builds the MP4 and returns its size; *mdat_data = offset of sample 0.
 * Sample i holds its index (big endian) followed by 0xA5 filler. */
static uint32_t build_mp4(bb_t *bb, const mp4_spec_t *sp, uint32_t *mdat_data) {
    memset(bb, 0, sizeof(*bb));
    uint32_t a = box_begin(bb, "ftyp");
    bb_put(bb, "isom", 4); be32(bb, 0x200); bb_put(bb, "isommp41", 8);
    box_end(bb, a);
    uint32_t mdat = box_begin(bb, "mdat");
    *mdat_data = bb->n;
    for (uint32_t i = 0; i < sp->nsamples; i++) {
        uint32_t sz = sp->uniform ? sp->uniform : sample_size(i);
        be32(bb, i);
        for (uint32_t k = 4; k < sz; k++) bb_put(bb, "\xA5", 1);
    }
    box_end(bb, mdat);

    uint32_t moov = box_begin(bb, "moov");
    uint32_t trak = box_begin(bb, "trak");
    uint32_t mdia = box_begin(bb, "mdia");
    a = box_begin(bb, "mdhd");
    be32(bb, 0); be32(bb, 0); be32(bb, 0); be32(bb, sp->timescale); be32(bb, sp->mdhd_duration); be32(bb, 0);
    box_end(bb, a);
    a = box_begin(bb, "hdlr");
    be32(bb, 0); be32(bb, 0); bb_put(bb, "vide", 4); zeros(bb, 12);
    box_end(bb, a);
    uint32_t minf = box_begin(bb, "minf");
    uint32_t stbl = box_begin(bb, "stbl");
    a = box_begin(bb, "stsd");
    be32(bb, 0); be32(bb, 1);
    uint32_t e = box_begin(bb, "jpeg");
    zeros(bb, 24);
    uint8_t wh[4] = { 0x01, 0x60, 0x01, 0x20 };          /* 352 x 288 */
    bb_put(bb, wh, 4);
    zeros(bb, 86 - 8 - 24 - 4);
    box_end(bb, e);
    box_end(bb, a);
    a = box_begin(bb, "stts");
    be32(bb, 0); be32(bb, sp->nstts);
    for (uint32_t i = 0; i < sp->nstts; i++) { be32(bb, sp->stts[i][0]); be32(bb, sp->stts[i][1]); }
    box_end(bb, a);
    a = box_begin(bb, "stsc");
    be32(bb, 0); be32(bb, sp->nstsc);
    for (uint32_t i = 0; i < sp->nstsc; i++) { be32(bb, sp->stsc[i][0]); be32(bb, sp->stsc[i][1]); be32(bb, 1); }
    box_end(bb, a);
    a = box_begin(bb, "stsz");
    be32(bb, 0); be32(bb, sp->uniform); be32(bb, sp->nsamples);
    if (!sp->uniform)
        for (uint32_t i = 0; i < sp->nsamples; i++) be32(bb, sample_size(i));
    box_end(bb, a);
    a = box_begin(bb, "stco");
    be32(bb, 0); be32(bb, sp->nchunks);
    uint32_t off = *mdat_data, s = 0;
    for (uint32_t c = 0; c < sp->nchunks; c++) {
        be32(bb, off);
        for (uint32_t k = 0; k < sp->spc0 && s < sp->nsamples; k++, s++)
            off += sp->uniform ? sp->uniform : sample_size(s);
    }
    box_end(bb, a);
    box_end(bb, stbl);
    box_end(bb, minf);
    box_end(bb, mdia);
    box_end(bb, trak);
    box_end(bb, moov);
    return bb->n;
}

static mp4_stsc_entry_t g_stsc[ACE_MP4_MAX_STSC];
static mp4_stts_entry_t g_stts[ACE_MP4_MAX_STTS];

/* Wire the player's tables as main_ace_os.c does (lazy stsz/stco). */
static void wire_mp4(mp4_track_t *t) {
    t->stsc = g_stsc;
    t->max_stsc = ACE_MP4_MAX_STSC;
    t->stts = g_stts;
    t->max_stts = ACE_MP4_MAX_STTS;
}

static int open_mp4(mp4_demux_t *d, mem_io_t *m, bb_t *bb) {
    mp4_init(d, mem_io(m, bb->b, bb->n));
    wire_mp4(&d->video);
    return mp4_open(d);
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* ffmpeg layout: every sample in one chunk. The offset of sample i used to
 * be summed from sample 0 on every read (O(i) per frame, and a card read
 * per 64 sizes through the lazy stsz). With the cursor, sequential reads
 * cost O(1); offsets must still match the naive prefix sum everywhere. */
static void test_mp4_single_chunk_cursor(void) {
    enum { N = 30000 };
    static const uint32_t stts[][2] = { { N, 40 } };
    static const uint32_t stsc[][2] = { { 1, N } };
    mp4_spec_t sp = { N, 1000, N * 40, stts, 1, stsc, 1, 1, N, 0 };
    bb_t bb;
    uint32_t data0;
    build_mp4(&bb, &sp, &data0);
    static uint64_t naive[N];
    for (uint32_t i = 0, off = data0; i < N; off += sample_size(i), i++) naive[i] = off;

    static mp4_demux_t d;
    mem_io_t m;
    assert(open_mp4(&d, &m, &bb) == 0);
    assert(d.video.sample_count == N && d.video.chunk_count == 1 && d.video.sample_sizes == NULL);

    /* sequential: every offset right, card reads ~ 1 per frame + 1 per 64 sizes */
    uint8_t buf[64];
    long r0 = m.reads;
    double t0 = now_s(), t_first = 0;
    for (uint32_t i = 0; i < N; i++) {
        ace_sample_loc_t loc;
        int n = mp4_read_sample(&d, &d.video, i, buf, sizeof buf, &loc);
        assert(n == (int)sample_size(i) && loc.offset == naive[i]);
        assert(buf[0] == (uint8_t)(i >> 24) && buf[3] == (uint8_t)i);
        assert(loc.pts_ms == i * 40u);
        if (i == 999) t_first = now_s() - t0;
        if (i == N - 1000) t0 = now_s();
    }
    double t_last = now_s() - t0;
    long reads = m.reads - r0;
    assert(reads <= N + N / 64 + 4);
    /* the last 1000 frames cost what the first 1000 did (naive: ~30x more) */
    assert(t_last < t_first * 4 + 0.002);

    /* one more step at the end of the clip: at most one card read for the size */
    r0 = m.reads;
    ace_sample_loc_t loc;
    assert(mp4_get_sample(&d, &d.video, N - 1, &loc) == 0 && loc.offset == naive[N - 1]);
    assert(m.reads - r0 <= 1);

    /* seeks: backward within the chunk (walks back from the cursor), far
     * backward (rebuilt from the chunk start), forward jumps, repeats */
    uint32_t pat[] = { N - 2, N - 300, 5, 0, 0, 1, N / 2, N / 2 - 1, N / 2 + 64, 17, N - 1, 12345 };
    for (unsigned k = 0; k < sizeof pat / sizeof pat[0]; k++) {
        assert(mp4_get_sample(&d, &d.video, pat[k], &loc) == 0);
        assert(loc.offset == naive[pat[k]] && loc.size == sample_size(pat[k]));
    }
    srand(7);
    for (int k = 0; k < 2000; k++) {
        uint32_t i = (uint32_t)rand() % N;
        assert(mp4_get_sample(&d, &d.video, i, &loc) == 0 && loc.offset == naive[i]);
    }
    /* index bounds */
    assert(mp4_get_sample(&d, &d.video, N, &loc) == -1);
    free(bb.b);
    printf("[PASS] MP4 single-chunk offset cursor: %d samples match the naive sum, "
           "%ld card reads sequentially, first/last 1000 frames %.2f/%.2f ms\n",
           N, reads, t_first * 1e3, t_last * 1e3);
}

/* Multi-chunk and uniform-size layouts through the same cursor; a crafted
 * spc of 0xFFFFFFFF with a uniform size must not loop over the samples. */
static void test_mp4_cursor_layouts(void) {
    enum { N = 1000, SPC = 7 };
    static const uint32_t stts[][2] = { { N, 50 } };
    static const uint32_t stsc[][2] = { { 1, SPC } };
    for (int uniform = 0; uniform < 2; uniform++) {
        mp4_spec_t sp = { N, 1000, 0, stts, 1, stsc, 1, (N + SPC - 1) / SPC, SPC, uniform ? 24u : 0u };
        bb_t bb;
        uint32_t data0;
        build_mp4(&bb, &sp, &data0);
        static mp4_demux_t d;
        mem_io_t m;
        assert(open_mp4(&d, &m, &bb) == 0);
        uint64_t off = data0;
        for (uint32_t i = 0; i < N; i++) {
            ace_sample_loc_t loc;
            uint8_t buf[64];
            assert(mp4_read_sample(&d, &d.video, i, buf, sizeof buf, &loc) > 0 && loc.offset == off);
            assert(buf[3] == (uint8_t)i);
            off += uniform ? 24u : sample_size(i);
        }
        for (uint32_t i = N; i-- > 0;) {          /* backwards across chunk changes */
            ace_sample_loc_t loc;
            assert(mp4_get_sample(&d, &d.video, i, &loc) == 0);
            off -= uniform ? 24u : sample_size(i);
            assert(loc.offset == off);
        }
        free(bb.b);
    }
    /* crafted: 0xFFFFFFF0 samples of 24 bytes in one chunk (uniform stsz) */
    static const uint32_t huge_stsc[][2] = { { 1, 0xFFFFFFFFu } };
    mp4_spec_t sp = { 16, 1000, 0, stts, 1, huge_stsc, 1, 1, 16, 24 };
    bb_t bb;
    uint32_t data0;
    build_mp4(&bb, &sp, &data0);
    uint32_t at = 0;                             /* patch stsz sample_count */
    for (uint32_t i = 0; i + 4 <= bb.n; i++) if (!memcmp(bb.b + i, "stsz", 4)) at = i + 4 + 8;
    bb.b[at] = 0xFF; bb.b[at + 1] = 0xFF; bb.b[at + 2] = 0xFF; bb.b[at + 3] = 0xF0;
    static mp4_demux_t d;
    mem_io_t m;
    assert(open_mp4(&d, &m, &bb) == 0 && d.video.sample_count == 0xFFFFFFF0u);
    ace_sample_loc_t loc;
    uint8_t buf[32];
    assert(mp4_get_sample(&d, &d.video, 0xFFFFFFEFu, &loc) == 0);
    assert(loc.offset == data0 + 0xFFFFFFEFull * 24u);
    assert(mp4_read_sample(&d, &d.video, 0xFFFFFFEFu, buf, sizeof buf, &loc) == -1); /* outside the file */
    free(bb.b);
    printf("[PASS] MP4 cursor across chunks (forward/backward), uniform sizes, crafted 2^32 spc\n");
}

/* stts/stsc larger than the player's tables: the clip is refused (stock
 * player) instead of playing with a truncated index; equal-delta runs merge. */
static void test_mp4_table_overflow(void) {
    enum { N = ACE_MP4_MAX_STTS + 200 };
    static uint32_t stts_var[N][2], stts_same[N][2];
    for (uint32_t i = 0; i < N; i++) {
        stts_var[i][0] = 1; stts_var[i][1] = 40 + (i & 1);     /* 25 fps VFR, alternating */
        stts_same[i][0] = 1; stts_same[i][1] = 40;            /* one entry per sample */
    }
    static const uint32_t stsc[][2] = { { 1, N } };
    bb_t bb;
    uint32_t data0;
    static mp4_demux_t d;
    mem_io_t m;
    mp4_spec_t sp = { N, 1000, 0, (const uint32_t (*)[2])stts_var, N, stsc, 1, 1, N, 0 };
    build_mp4(&bb, &sp, &data0);
    assert(open_mp4(&d, &m, &bb) == ACE_MP4_ERR_TABLE);
    free(bb.b);
    /* the same timing written one sample per entry merges into one run */
    sp.stts = (const uint32_t (*)[2])stts_same;
    build_mp4(&bb, &sp, &data0);
    assert(open_mp4(&d, &m, &bb) == 0 && d.video.stts_count == 1 && g_stts[0].sample_count == N);
    assert(mp4_duration_ms(&d.video) == N * 40u);
    free(bb.b);
    /* exactly the table size still opens */
    sp.nsamples = ACE_MP4_MAX_STTS;
    sp.nstts = ACE_MP4_MAX_STTS;
    sp.stts = (const uint32_t (*)[2])stts_var;
    sp.spc0 = ACE_MP4_MAX_STTS;
    static const uint32_t stsc2[][2] = { { 1, ACE_MP4_MAX_STTS } };
    sp.stsc = stsc2;
    build_mp4(&bb, &sp, &data0);
    assert(open_mp4(&d, &m, &bb) == 0 && d.video.stts_count == ACE_MP4_MAX_STTS);
    free(bb.b);
    /* stsc: one more distinct run than fits */
    enum { C = ACE_MP4_MAX_STSC + 1 };
    static uint32_t stsc_var[C][2];
    uint32_t ns = 0;
    for (uint32_t c = 0; c < C; c++) { stsc_var[c][0] = c + 1; stsc_var[c][1] = 1 + (c & 1); ns += 1 + (c & 1); }
    static const uint32_t stts1[][2] = { { 1u << 20, 40 } };
    mp4_spec_t sc = { ns, 1000, 0, stts1, 1, (const uint32_t (*)[2])stsc_var, C, C, 1, 16 };
    build_mp4(&bb, &sc, &data0);
    assert(open_mp4(&d, &m, &bb) == ACE_MP4_ERR_TABLE);
    free(bb.b);
    printf("[PASS] MP4 stts/stsc larger than the tables refused; equal-delta stts runs merged\n");
}

/* mdhd duration 0 (or short): the duration comes from the samples' times,
 * so the end, seek clamping and the progress bar work. */
static void test_mp4_zero_duration(void) {
    enum { N = 100 };
    static const uint32_t stts_full[][2] = { { N, 50 } };
    static const uint32_t stts_part[][2] = { { 10, 40 }, { 20, 50 } };   /* covers 30 of 100 */
    static const uint32_t stsc[][2] = { { 1, N } };
    bb_t bb;
    uint32_t data0;
    static ace_player_t p;
    mem_io_t m;

    mp4_spec_t sp = { N, 1000, 0, stts_full, 1, stsc, 1, 1, N, 0 };
    build_mp4(&bb, &sp, &data0);
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    assert(p.duration_ms == N * 50u);
    ace_player_seek_to(&p, 999999);
    assert(p.pts_ms == N * 50u && p.frame_index == N - 1);
    ace_player_seek_to(&p, 4000);
    assert(ace_player_advance(&p, 2000) == 1 && p.ended && p.paused && p.pts_ms == N * 50u);
    free(bb.b);

    /* short mdhd (1 s for a 5 s clip): the stts span wins */
    sp.mdhd_duration = 1000;
    build_mp4(&bb, &sp, &data0);
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0 && p.duration_ms == N * 50u);
    free(bb.b);

    /* stts covering 30 of 100 samples: the last delta continues */
    sp.mdhd_duration = 0;
    sp.stts = stts_part;
    sp.nstts = 2;
    build_mp4(&bb, &sp, &data0);
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    assert(p.duration_ms == 10 * 40 + 90 * 50);
    ace_sample_loc_t loc;
    assert(mp4_get_sample(&p.mp4, &p.mp4.video, 50, &loc) == 0 && loc.pts_ms == 400 + 40 * 50);
    assert(mp4_seek_ms(&p.mp4.video, 400 + 40 * 50 + 10) == 50);
    assert(mp4_seek_ms(&p.mp4.video, 0xFFFFFFFFu) == N - 1);
    free(bb.b);

    /* 64-bit mdhd-scale durations saturate instead of wrapping */
    mp4_track_t t;
    memset(&t, 0, sizeof t);
    t.present = 1;
    t.timescale = 90000;
    t.duration = 0xFFFFFFFFFFull;
    assert(mp4_duration_ms(&t) == ACE_MP4_MAX_MS);
    printf("[PASS] MP4 zero/short mdhd duration from stts (end, seek clamp, extrapolated tail)\n");
}

/* AVI index sizing: idx1 count, dwTotalFrames hint, nothing, overflow. */
static void test_avi_index_capacity(void) {
    avi_demux_t a;
    memset(&a, 0, sizeof a);
    const uint32_t cap = 100000;
    assert(avi_index_capacity(&a, cap) == cap);                     /* no count at all */
    a.total_frames = 100;
    assert(avi_index_capacity(&a, cap) == 164);                     /* hint + slack */
    a.total_frames = 0xFFFFFFFFu;
    assert(avi_index_capacity(&a, cap) == cap);                     /* old code wrapped to 63 */
    a.total_frames = 0xFFFFFFC0u;
    assert(avi_index_capacity(&a, cap) == cap);                     /* old code wrapped to 0 */
    a.total_frames = cap - 64;
    assert(avi_index_capacity(&a, cap) == cap);
    a.total_frames = 5;
    assert(avi_index_capacity(&a, 10) == 10 && avi_index_capacity(&a, 0) == 1);
    a.total_frames = 0;
    a.idx1_entries = 500;                                           /* idx1 beats the hint */
    assert(avi_index_capacity(&a, cap) == 500 && avi_index_capacity(&a, 300) == 300);
    a.total_frames = 3;
    assert(avi_index_capacity(&a, cap) == 500);

    /* a real file with dwTotalFrames = 0: idx1 still sizes the index right */
    FILE *f = fopen("tests/fixtures/mjpeg_idx1.avi", "rb");
    assert(f);
    static uint8_t buf[1 << 16];
    uint32_t len = (uint32_t)fread(buf, 1, sizeof buf, f);
    fclose(f);
    uint8_t *avih = NULL;
    for (uint32_t i = 0; i + 4 <= len; i++) if (!memcmp(buf + i, "avih", 4)) { avih = buf + i + 8; break; }
    assert(avih);
    memset(avih + 16, 0, 4);                                        /* dwTotalFrames = 0 */
    mem_io_t m;
    avi_init(&a, mem_io(&m, buf, len));
    assert(avi_probe(&a) == 0 && a.total_frames == 0 && a.idx1_entries == 8);
    uint32_t n = avi_index_capacity(&a, cap);
    static avi_frame_t vf[8];
    assert(n == 8);
    a.video_frames = vf;
    a.max_video_frames = n;
    assert(avi_open(&a) == 0 && a.video_count == 4);
    printf("[PASS] AVI index capacity: idx1 count, dwTotalFrames 0 / near 2^32, memory cap\n");
}

/* Card failures count; bad data does not; a good read resets the count. */
static void test_io_errors(void) {
    static const uint32_t stts[][2] = { { 10, 50 } };
    static const uint32_t stsc[][2] = { { 1, 10 } };
    mp4_spec_t sp = { 10, 1000, 500, stts, 1, stsc, 1, 1, 10, 0 };
    bb_t bb;
    uint32_t data0;
    build_mp4(&bb, &sp, &data0);
    static ace_player_t p;
    mem_io_t m;
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    uint8_t buf[64];
    ace_sample_loc_t meta;
    m.fail = 1;                                         /* card pulled */
    for (uint32_t i = 0; i < ACE_IO_ERRORS_MAX; i++) {
        assert(ace_player_read_frame_at(&p, i % 10, buf, sizeof buf, &meta) == ACE_PLAYER_ERR_IO);
    }
    assert(p.io_errors == ACE_IO_ERRORS_MAX);
    assert(ace_player_peek_frame(&p, 3, buf, 4) == ACE_PLAYER_ERR_IO && p.io_errors == ACE_IO_ERRORS_MAX + 1);
    m.fail = 0;
    assert(ace_player_read_frame_at(&p, 2, buf, sizeof buf, &meta) > 0 && p.io_errors == 0);
    /* too small a buffer, a missing frame: no card error */
    assert(ace_player_read_frame_at(&p, 2, buf, 4, &meta) == -2 && p.io_errors == 0);
    assert(ace_player_read_frame_at(&p, 99, buf, sizeof buf, &meta) == -1 && p.io_errors == 0);
    /* a chunk offset past the end of the file is bad data, not the card */
    uint8_t *stco = NULL;
    for (uint32_t i = 0; i + 4 <= bb.n; i++) if (!memcmp(bb.b + i, "stco", 4)) stco = bb.b + i + 12;
    assert(stco);
    stco[0] = 0x7F;
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    assert(ace_player_read_frame_at(&p, 0, buf, sizeof buf, &meta) == -1 && p.io_errors == 0);
    free(bb.b);

    /* AVI: a read failure is -3, an index entry outside the file -1 */
    FILE *f = fopen("tests/fixtures/mjpeg_idx1.avi", "rb");
    static uint8_t abuf[1 << 16];
    uint32_t len = (uint32_t)fread(abuf, 1, sizeof abuf, f);
    fclose(f);
    static avi_frame_t vf[8];
    ace_player_init(&p);
    p.avi.video_frames = vf;
    p.avi.max_video_frames = 8;
    assert(ace_player_open(&p, mem_io(&m, abuf, len)) == 0);
    static uint8_t big[4096];
    m.fail = 1;
    assert(ace_player_read_frame_at(&p, 0, big, sizeof big, &meta) == ACE_PLAYER_ERR_IO && p.io_errors == 1);
    m.fail = 0;
    vf[1].offset = len - 4;
    assert(ace_player_read_frame_at(&p, 1, big, sizeof big, &meta) == -1 && p.io_errors == 1);
    assert(ace_player_read_frame_at(&p, 0, big, sizeof big, &meta) > 0 && p.io_errors == 0);
    printf("[PASS] card read failures counted (MP4/AVI, peek), bad index/size not, reset on success\n");
}

/* Resume store: hostile files, the store counter at its limit, overflow-safe start. */
static void test_resume_sanitise(void) {
    static ace_resume_db_t db, raw;
    ace_resume_init(&raw);
    for (uint32_t i = 0; i < ACE_RESUME_SLOTS; i++) {
        raw.hash[i] = 100 + i;
        raw.pos_ms[i] = 60000 + i;
        raw.stamp[i] = 0xFFFFFF00u + i * 4;             /* LRU: slot 0 oldest */
    }
    raw.pos_ms[3] = 0x80000000u;                        /* impossible position: dropped */
    raw.pos_ms[4] = 0xFFFFFFFFu;
    raw.clock = 0xFFFFFFFFu;                            /* ++clock would wrap to 0 = empty */
    ace_resume_load(&db, &raw, sizeof raw);
    assert(db.clock < ACE_RESUME_CLOCK_LIMIT && db.clock == ACE_RESUME_SLOTS - 2);
    assert(ace_resume_get(&db, 103) == 0 && ace_resume_get(&db, 104) == 0);
    assert(ace_resume_get(&db, 100) == 60000 && ace_resume_get(&db, 131) == 60031);
    for (uint32_t i = 0; i < ACE_RESUME_SLOTS; i++) {
        if (i == 3 || i == 4) continue;
        assert(db.stamp[i] >= 1 && db.stamp[i] <= db.clock);
        if (i > 0 && i != 5) assert(db.stamp[i] > db.stamp[i - 1]);   /* order kept */
    }
    /* two puts fill the dropped slots, the third evicts the oldest (100) */
    ace_resume_put(&db, 200, 7000);
    ace_resume_put(&db, 201, 7000);
    ace_resume_put(&db, 202, 7000);
    assert(ace_resume_get(&db, 100) == 0 && ace_resume_get(&db, 101) == 60001);
    assert(ace_resume_get(&db, 200) == 7000 && ace_resume_get(&db, 202) == 7000);

    /* a stamp newer than the clock (inconsistent file) also renormalises */
    raw.clock = 5;
    raw.pos_ms[3] = raw.pos_ms[4] = 1000;
    ace_resume_load(&db, &raw, sizeof raw);
    assert(db.clock == ACE_RESUME_SLOTS);

    /* the counter at the limit during normal use: no zero stamp, LRU kept */
    ace_resume_init(&db);
    for (uint32_t i = 1; i <= ACE_RESUME_SLOTS; i++) ace_resume_put(&db, i, i * 1000);
    db.clock = ACE_RESUME_CLOCK_LIMIT - 1;
    for (uint32_t i = 0; i < ACE_RESUME_SLOTS; i++) db.stamp[i] += ACE_RESUME_CLOCK_LIMIT - 1 - ACE_RESUME_SLOTS;
    ace_resume_put(&db, 1, 1500);                        /* refresh 1: now the newest */
    ace_resume_put(&db, 99, 9000);                       /* evicts 2, the oldest */
    for (uint32_t i = 0; i < ACE_RESUME_SLOTS; i++) assert(db.stamp[i] != 0);
    assert(db.clock < 100);
    assert(ace_resume_get(&db, 2) == 0 && ace_resume_get(&db, 1) == 1500 && ace_resume_get(&db, 3) == 3000);
    for (uint32_t k = 0; k < 3 * ACE_RESUME_SLOTS; k++) ace_resume_put(&db, 1000 + k, 5000);
    assert(ace_resume_get(&db, 99) == 0);

    /* start position: no wrap near 2^32, stored beyond the clip = start over */
    assert(ace_resume_start_ms(0xFFFFFFFFu, 60000) == 0);
    assert(ace_resume_start_ms(0xFFFFF000u, 0xFFFFFFFFu) == 0);
    assert(ace_resume_start_ms(0xF0000000u, 0xFFFFFFFFu) == 0xF0000000u - 2000);
    assert(ace_resume_start_ms(70000, 60000) == 0);
    assert(ace_resume_start_ms(30000, 0) == 28000);
    printf("[PASS] resume store: bad positions dropped, clock renormalised by rank (load + wrap), "
           "start_ms overflow-safe\n");
}

static void srt_check(const char *txt, int ncues, const char *const *want) {
    static srt_track_t t;
    assert(srt_parse(&t, txt, (uint32_t)strlen(txt)) == ncues);
    for (int i = 0; i < ncues; i++) {
        if (strcmp(t.cues[i].text, want[i]) != 0) {
            fprintf(stderr, "cue %d: '%s' != '%s'\n", i, t.cues[i].text, want[i]);
            assert(0);
        }
    }
}

static void test_srt_line_ends(void) {
    static const char *two[] = { "Hello there", "World" };
    /* classic Mac line ends: lone CR */
    srt_check("1\r00:00:01,000 --> 00:00:02,000\rHello\rthere\r\r2\r00:00:03,000 --> 00:00:04,000\rWorld\r",
              2, two);
    /* CRLF and LF still work */
    srt_check("1\r\n00:00:01,000 --> 00:00:02,000\r\nHello\r\nthere\r\n\r\n2\r\n"
              "00:00:03,000 --> 00:00:04,000\r\nWorld\r\n", 2, two);
    /* no blank line between cues: the timing line ends the text, and the cue
     * number before it is not part of the previous cue */
    srt_check("1\n00:00:01,000 --> 00:00:02,000\nHello\nthere\n2\n00:00:03,000 --> 00:00:04,000\nWorld\n", 2, two);
    srt_check("00:00:01,000 --> 00:00:02,000\nHello there\n00:00:03,000 --> 00:00:04,000\nWorld", 2, two);
    /* position tags are dropped; an arrow inside text is still text */
    static const char *tag[] = { "Top line", "A --> B" };
    srt_check("1\n00:00:01,000 --> 00:00:02,000\n{\\an8}Top {\\i1}line\n\n"
              "2\n00:00:03,000 --> 00:00:04,000\nA --> B\n", 2, tag);
    /* an unterminated tag is kept as text */
    static const char *open_tag[] = { "{\\an8 x" };
    srt_check("1\n00:00:01,000 --> 00:00:02,000\n{\\an8 x\n", 1, open_tag);
    static srt_track_t t;
    const char *cr = "1\r00:00:01,000 --> 00:00:02,500\rHi\r";
    srt_parse(&t, cr, (uint32_t)strlen(cr));
    assert(t.count == 1 && t.cues[0].start_ms == 1000 && t.cues[0].end_ms == 2500);
    printf("[PASS] SRT: CR-only line ends, missing blank lines, {\\an8} tags\n");
}

/* H.263 pictures have 12:11 pixels: CIF/QCIF are 4:3 on screen. */
static void test_pixel_aspect(void) {
    ace_view_t v = { ACE_ZOOM_1X, 0, 0, 0 };
    int w, h, ox, oy;
    ace_blit_fit(&v, 352, 288, 12, 11, &w, &h, &ox, &oy);
    assert(w == 240 && h == 180 && ox == 0 && oy == 70);         /* 4:3 */
    ace_blit_fit(&v, 352, 288, 0, 0, &w, &h, &ox, &oy);
    assert(w == 240 && h == 196);                                /* square: 11:9 */
    ace_blit_fit(&v, 176, 144, 12, 11, &w, &h, &ox, &oy);
    assert(w == 240 && h == 180);
    ace_blit_fit(&v, 128, 96, 12, 11, &w, &h, &ox, &oy);
    assert(w == 240 && h == 165);                                /* sub-QCIF: 16:11 */
    v.rotate_90 = 1;
    ace_blit_fit(&v, 352, 288, 12, 11, &w, &h, &ox, &oy);
    assert(w == 320 && h == 240 && ox == 0 && oy == 0);          /* fills landscape */
    ace_blit_fit(&v, 352, 288, 0, 0, &w, &h, &ox, &oy);
    assert(w == 293 && h == 240);
    ace_blit_fit(&v, 320, 240, 1, 1, &w, &h, &ox, &oy);         /* MJPEG: square */
    assert(w == 320 && h == 240);
    /* zoomed: the crop keeps the aspect */
    v.rotate_90 = 0;
    v.zoom_q8 = ACE_ZOOM_2X;
    ace_blit_fit(&v, 352, 288, 12, 11, &w, &h, &ox, &oy);
    assert(w == 240 && h == 180);
    /* extreme shapes never produce an empty fit (the steps divide by it) */
    v.zoom_q8 = ACE_ZOOM_1X;
    ace_blit_fit(&v, 65535, 1, 1, 255, &w, &h, &ox, &oy);
    assert(w >= 1 && h >= 1);
    ace_blit_fit(&v, 1, 65535, 255, 1, &w, &h, &ox, &oy);
    assert(w >= 1 && h >= 1);
    printf("[PASS] pixel aspect: H.263 12:11 (CIF/QCIF 4:3, fills landscape), MJPEG square\n");
}

static void test_osd_clock(void) {
    char s[ACE_OSD_TIME_CAP];
    ace_osd_time_text(s, 0, 0);
    assert(!strcmp(s, "00:00/00:00"));
    ace_osd_time_text(s, 61000, 125000);
    assert(!strcmp(s, "01:01/02:05"));
    ace_osd_time_text(s, 99 * 60000 + 59000, 99 * 60000 + 59999);
    assert(!strcmp(s, "99:59/99:59"));
    ace_osd_time_text(s, 59 * 60000, 100 * 60000);
    assert(!strcmp(s, "0:59:00/1:40:00"));
    ace_osd_time_text(s, 100 * 60000 + 1000, 0);
    assert(!strcmp(s, "1:40:01/0:00:00"));
    ace_osd_time_text(s, 3723000, 36000000);
    assert(!strcmp(s, "1:02:03/10:00:00"));
    ace_osd_time_text(s, 0xFFFFFFFFu, 0xFFFFFFFFu);
    assert(!strcmp(s, "1193:02:47/1193:02:47") && strlen(s) < ACE_OSD_TIME_CAP);
    printf("[PASS] OSD clock: MM:SS, H:MM:SS from 100 minutes\n");
}

/* Screen exit + re-entry rebuilds the player: an ended clip stays ended. */
static void test_reentry_keeps_end(void) {
    static const uint32_t stts[][2] = { { 10, 100 } };
    static const uint32_t stsc[][2] = { { 1, 10 } };
    mp4_spec_t sp = { 10, 1000, 1000, stts, 1, stsc, 1, 1, 10, 0 };
    bb_t bb;
    uint32_t data0;
    build_mp4(&bb, &sp, &data0);
    static ace_player_t p;
    mem_io_t m;
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    p.view.zoom_q8 = ACE_ZOOM_2X;
    p.speed_q4 = 24;
    ace_player_advance(&p, 900);
    ace_player_advance(&p, 900);
    assert(p.ended && p.paused);
    ace_player_keep_t k;
    ace_player_keep(&p, &k);
    ace_player_init(&p);                                /* session_open(0) */
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    ace_player_restore(&p, &k);
    assert(p.ended && p.paused && p.pts_ms == 1000 && p.view.zoom_q8 == ACE_ZOOM_2X && p.speed_q4 == 24);
    ace_player_handle_key(&p, ACE_KEY_OK);              /* OK replays, as before the exit */
    assert(!p.ended && !p.paused && p.pts_ms == 0);
    /* paused mid-clip stays paused, not ended */
    ace_player_seek_to(&p, 400);
    p.paused = 1;
    ace_player_keep(&p, &k);
    ace_player_init(&p);
    wire_mp4(&p.mp4.video);
    assert(ace_player_open(&p, mem_io(&m, bb.b, bb.n)) == 0);
    ace_player_restore(&p, &k);
    assert(!p.ended && p.paused && p.pts_ms == 400 && p.frame_index == 4);
    /* even without the flag, a position at the end counts as ended */
    k.ended = 0;
    k.paused = 0;
    k.pts_ms = 1000;
    ace_player_restore(&p, &k);
    assert(p.ended && p.paused);
    free(bb.b);
    printf("[PASS] screen re-entry keeps ended/paused/view/speed; OK at the end replays\n");
}

int main(void) {
    test_mp4_single_chunk_cursor();
    test_mp4_cursor_layouts();
    test_mp4_table_overflow();
    test_mp4_zero_duration();
    test_avi_index_capacity();
    test_io_errors();
    test_resume_sanitise();
    test_srt_line_ends();
    test_pixel_aspect();
    test_osd_clock();
    test_reentry_keeps_end();
    printf("ALL EDGE-CASE TESTS PASSED!\n");
    return 0;
}
