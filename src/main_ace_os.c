/*
 * main_ace_os.c - aceplayer.bin: MJPEG and H.263 (MP4/3GP/AVI) player hosted by the stock
 * MAUI MMI, loaded and relocated by hook/loader (contract: hook/include/ace_abi.h,
 * structure follows hook/player_test/test_player.c).
 *
 * Flow
 *   ace_main(path, api, ctx)      [file manager option-exec context, MMI task]
 *     session_open(): open file, demux, check codec, allocate, read frame 0
 *       not MJPEG or H.263 baseline / any failure -> free everything, return
 *       1: the loader runs the stock player (which handles MPEG-4 itself)
 *     api->ui_begin(ctx); screen_entry()
 *   screen_entry   scrn_enter(group, screen, screen_exit, screen_entry, 0),
 *                  (re)open the session if needed, keys, start tick timer
 *   on_tick        advance the media clock (the audio clock when a sidecar is
 *                  playing, else the 32 kHz counter), reconcile the audio,
 *                  decode the due frame (late frames are skipped), render,
 *                  blt, re-arm. One frame per tick; never loops waiting.
 *   screen_exit    runs when the screen is covered (call, alarm) AND when it
 *                  is closed (RSK, END to idle). We cannot tell which, so it
 *                  always saves the resume point and releases every resource
 *                  (file handle, heap). screen_entry re-acquires them on
 *                  return from history; the loader frees the image block on
 *                  group de-init, after screen_exit, so nothing leaks.
 *   leave          api->request_exit() (deferred close by the loader). Also
 *                  taken after ACE_IO_ERRORS_MAX failed card reads in a row
 *                  (card removed, I/O error); bad frame data only skips the
 *                  frame.
 *   on_deinit      ctx->on_deinit, set once ui_begin succeeded: the loader
 *                  calls it when the group is de-initialised, after
 *                  screen_exit, before it frees the image. Releases whatever is
 *                  still held (an entry the framework deferred and never ran
 *                  leaves the session open with no screen_exit to close it).
 *
 * Audio: a sidecar `<video>.mp3` or `<video>.amr` next to the clip is played
 * through the firmware MDI audio API (src/ace_audio.h, evidence in
 * re/audio/README.md) and drives the media clock; av_sync.c holds the
 * portable state machine. Speeds other than 1x play their own time-stretched
 * sidecar (`<video>.s150.mp3` etc., see ace_av_sidecar_ext()); a speed
 * without one is silent. Without any sidecar, or when the audio is refused
 * (call, recording) or fails, the clip plays silently on the wall clock and no
 * audio call is made at all (background music keeps playing then). Every MDI
 * call is a blocking message to MED, so they are only made from the timer,
 * key and screen handlers, never inside decoding.
 *
 * No audio callback after the image is freed: on_audio is the completion
 * callback of our plays and lives in the image. audio_close() runs in
 * screen_exit/leave and again in on_deinit, i.e. always before the loader
 * frees the image, and it stops the play with ACE_MDI_StopFile. We rely on
 * the firmware behaviour read from the code (re/audio/README.md "Busy
 * rules", "Completion"; not observed on the phone): stop_file calls the
 * callback with -9006 synchronously, inside the call, and sets the MDI state
 * to idle; the PLAY_FINISH_IND handler only calls the callback in state
 * 1/2 (playing/paused), so a finish message still queued for the stopped
 * play is dropped. Hence once audio_close() returns, nothing calls into the
 * image. We never pass a seek cache to MED (see aud_play), so MED holds no
 * pointer into our memory either.
 */
#include "ace_abi.h"
#include "ace_os.h"
#include "ace_audio.h"
#include "av_sync.h"
#include "player_core.h"
#include "ace_jpeg.h"
#include "h263_dec.h"
#include "vid_seq.h"
#include "ace_path.h"
#include "ace_resume.h"
#include <string.h>

/* On-device trace to <drive>:\acelog.txt (the loader's writer, hook/include/ace_log.h).
 * Build with PLAYER_LOG=0 to drop it. */
#if ACE_PLAYER_LOG
#include "ace_log.h"
#define PLOG(tag, a, b) ACE_LOG(g_ctx->drive, (tag), NULL, (a), (b))
#else
#define PLOG(tag, a, b) ((void)0)
#endif
/* Refuse the clip, logging which check said no. */
#define FAIL() do { PLOG("p_fail", __LINE__, 0); goto fail; } while (0)

#define SCRN_TYPE        0u        /* EntryNewScreen-style, as test_player.c */
#define TICK_MIN_MS      5u        /* yield to the MMI queue between frames */
#define TICK_MAX_MS      100u
#define TICK_PAUSED_MS   250u
#define MAX_SRC_PX       (320u * 240u)  /* decoded frame budget (larger -> 1/2, 1/4..) */
#define CBUF_INITIAL     (48u * 1024u)
#define CBUF_MAX         (256u * 1024u)
#define SRT_MAX_BYTES    (64u * 1024u)
#define AVI_MAX_FRAMES   (4u * 60u * 60u * 30u)   /* 4 h @ 30 fps index cap */
#define AVI_INDEX_MEM_DIV 4u   /* the AVI index may take 1/4 of the largest free block */
#define RES_FILE         "aceplayer.res"

/* Everything that must survive a screen exit/re-entry lives here (bss). */
static const ace_api *g_api;
static ace_ctx *g_ctx;
static int g_exiting;
static ace_player_t g_p;              /* view/speed/A-B/clock state + demuxers + srt */
static ace_resume_db_t g_res;
static uint32_t g_path_hash;

/* Audio (a sidecar found: g_av.ops != NULL; bss survives exit/re-entry). */
static const char *const g_audio_exts[] = { "mp3", "amr" };  /* lookup order */
static ace_av_t g_av;
static uint8_t g_audio_ext[ACE_SPEED_COUNT];  /* per ace_speed_levels[]: 1 + g_audio_exts index, 0 none */
static uint16_t g_audio_path[ACE_UCS2_PATH_CAP];
static uint8_t g_audio_on;      /* background play suspended by us, volume applied */
static uint8_t g_audio_muted;   /* last set_mute sent (0xFF: unknown) */

/* Session resources (valid while g_s.open). */
static struct {
    int open;
    int fh;
    uint32_t fsize;
    mp4_stsc_entry_t *stsc;
    mp4_stts_entry_t *stts;
    avi_frame_t *avi_frames;
    void *jpool;
    uint8_t *cbuf;
    uint32_t cbuf_cap;
    uint16_t *frame;           /* decoded RGB565, g_p.src_w x g_p.src_h */
    uint32_t frame_px;
    uint8_t jscale;
    uint8_t codec;             /* ace_vcodec_t */
    uint8_t have_frame;
    void *vmem;                /* H.263: decoder + its two YUV frames */
    h263_dec_t *h263;
    ace_vseq_t vseq;
    uint32_t last_ticks;
    uint32_t tick_rem;         /* 32 kHz ticks not yet converted to ms */
} g_s;

/* ------------------------------------------------------------------ io */

static int io_read(void *c, void *buf, uint32_t len) {
    (void)c;
    uint32_t got = 0;
    if (g_api->fs_read(g_s.fh, buf, len, &got) != 0) return -1;
    return (int)got;
}

static int io_seek(void *c, uint64_t off) {
    (void)c;
    if (off > 0x7FFFFFFFu) return -1;
    return ACE_FS_Seek(g_s.fh, (int32_t)off, ACE_FS_SEEK_BEGIN) == (int)off ? 0 : -1;
}

static uint64_t io_size(void *c) {
    (void)c;
    return g_s.fsize;
}

static void *zalloc(uint32_t size) {
    void *p = g_api->mem_alloc(size);
    if (p) memset(p, 0, size);
    return p;
}

static void mfree(void *pp) {
    void **p = (void **)pp;
    if (*p) g_api->mem_free(*p);
    *p = NULL;
}

/* Read a whole small file into a fresh heap block (NUL-terminated). */
static uint8_t *load_small_file(const uint16_t *path, uint32_t max, uint32_t *len_out) {
    int h = g_api->fs_open(path, ACE_FS_READ_ONLY);
    if (h < 0) return NULL;
    uint32_t sz = 0, got = 0;
    uint8_t *buf = NULL;
    if (g_api->fs_get_file_size(h, &sz) == 0 && sz > 0 && sz <= max &&
        (buf = (uint8_t *)g_api->mem_alloc(sz + 1)) != NULL) {
        if (g_api->fs_read(h, buf, sz, &got) != 0 || got != sz) {
            g_api->mem_free(buf);
            buf = NULL;
        } else {
            buf[sz] = 0;
            *len_out = sz;
        }
    }
    g_api->fs_close(h);
    return buf;
}

/* --------------------------------------------------------------- resume */

static void resume_path(uint16_t *out) {
    ace_ucs2_on_drive(out, ACE_UCS2_PATH_CAP, g_ctx->path, RES_FILE);
}

static void resume_load(void) {
    uint16_t rp[ACE_UCS2_PATH_CAP];
    uint32_t len = 0;
    ace_resume_init(&g_res);
    resume_path(rp);
    if (!rp[0]) return;
    uint8_t *b = load_small_file(rp, sizeof(g_res), &len);
    if (b) {
        ace_resume_load(&g_res, b, len);
        g_api->mem_free(b);
    }
}

static void resume_save(void) {
    uint16_t rp[ACE_UCS2_PATH_CAP];
    uint32_t pos = g_p.ended ? 0 : g_p.pts_ms;
    if (ace_resume_get(&g_res, g_path_hash) == pos && g_res.volume == g_p.volume) return;
    ace_resume_put(&g_res, g_path_hash, pos);
    g_res.volume = g_p.volume;
    resume_path(rp);
    if (!rp[0]) return;
    int h = g_api->fs_open(rp, ACE_FS_CREATE_ALWAYS);
    if (h < 0) return;
    uint32_t wr = 0;
    ACE_FS_Write(h, &g_res, sizeof(g_res), &wr);
    g_api->fs_close(h);
}

/* -------------------------------------------------------------- session */

static void session_close(void) {
    if (!g_s.open) return;
    mfree(&g_s.stsc);
    mfree(&g_s.stts);
    mfree(&g_s.avi_frames);
    mfree(&g_s.jpool);
    mfree(&g_s.cbuf);
    mfree(&g_s.frame);
    mfree(&g_s.vmem);
    g_api->fs_close(g_s.fh);
    g_s.open = 0;
}

static void load_subtitles(void) {
    uint16_t sp[ACE_UCS2_PATH_CAP];
    uint32_t len = 0;
    g_p.srt.count = 0;
    if (ace_ucs2_replace_ext(sp, ACE_UCS2_PATH_CAP, g_ctx->path, "srt") != 0) return;
    char *txt = (char *)load_small_file(sp, SRT_MAX_BYTES, &len);
    if (!txt) return;
    srt_parse(&g_p.srt, txt, len);
    g_api->mem_free(txt);
}

/* Read frame `index` into cbuf, growing it once if the frame is larger. */
static int read_frame_at(uint32_t index) {
    ace_sample_loc_t meta;
    int n = ace_player_read_frame_at(&g_p, index, g_s.cbuf, g_s.cbuf_cap, &meta);
    if (n == -2 && meta.size > g_s.cbuf_cap && meta.size <= CBUF_MAX) {
        uint8_t *nb = (uint8_t *)g_api->mem_alloc(meta.size);
        if (!nb) return -1;
        mfree(&g_s.cbuf);
        g_s.cbuf = nb;
        g_s.cbuf_cap = meta.size;
        n = ace_player_read_frame_at(&g_p, index, g_s.cbuf, g_s.cbuf_cap, &meta);
    }
    return n;
}

static int read_current_frame(void) {
    int n = read_frame_at(g_p.frame_index);
    if (n > 0) g_p.shown_index = g_p.frame_index;
    return n;
}

/* H.263 frames for vid_seq: keyframe test from the picture header only. */
static int h263_is_key(void *c, uint32_t index) {
    (void)c;
    uint8_t hdr[16];
    h263_pic_info_t info;
    int n = ace_player_peek_frame(&g_p, index, hdr, sizeof hdr);
    if (n <= 0) return -1;
    return h263_peek(hdr, (uint32_t)n, &info) == H263_OK && info.intra;
}

static int h263_decode(void *c, uint32_t index) {
    (void)c;
    int n = read_frame_at(index);
    if (n <= 0) return -1;
    int rc = h263_dec_decode(g_s.h263, g_s.cbuf, (uint32_t)n);
    return rc == H263_OK || rc == H263_ERR_DATA ? 0 : -1;
}

static const ace_vseq_ops_t g_h263_ops = { NULL, h263_is_key, h263_decode };

static int decode_current_frame(void) {
    if (g_s.codec == ACE_VCODEC_H263) {
        /* P pictures need their predecessors: vid_seq decodes in order and
         * reports the newest picture it reached */
        uint32_t shown = ace_vseq_step(&g_s.vseq, g_p.frame_index);
        if (shown == ACE_VSEQ_NONE) return -1;
        g_p.shown_index = shown;
        g_s.have_frame = 1;
        return 0;
    }
    int n = read_current_frame();
    if (n <= 0) return -1;
    uint16_t w, h;
    if (ace_jpeg_decode(g_s.jpool, ACE_JPEG_POOL_SIZE, g_s.cbuf, (uint32_t)n, g_s.jscale,
                        g_s.frame, g_s.frame_px, &w, &h) != 0)
        return -1;
    g_p.src_w = w;
    g_p.src_h = h;
    g_s.have_frame = 1;
    return 0;
}

/* MJPEG: size the RGB565 frame from frame 0's real JPEG header. */
static int open_mjpeg(void) {
    g_s.jpool = g_api->mem_alloc(ACE_JPEG_POOL_SIZE);
    if (!g_s.jpool) return -1;
    int n = read_current_frame();
    ace_jpeg_info_t info;
    if (n <= 0 || ace_jpeg_probe(g_s.jpool, ACE_JPEG_POOL_SIZE, g_s.cbuf, (uint32_t)n, &info) != 0)
        return -1;
    g_s.jscale = ace_jpeg_pick_scale(info.width, info.height, MAX_SRC_PX);
    g_s.frame_px = (uint32_t)ace_jpeg_scaled_dim(info.width, g_s.jscale) *
                   ace_jpeg_scaled_dim(info.height, g_s.jscale);
    g_s.frame = (uint16_t *)zalloc(g_s.frame_px * 2u);
    if (!g_s.frame) return -1;
    g_p.src_w = ace_jpeg_scaled_dim(info.width, g_s.jscale);
    g_p.src_h = ace_jpeg_scaled_dim(info.height, g_s.jscale);
    return 0;
}

/* H.263: size the decoder from frame 0's picture header; options we do not
 * decode (H.263v2, Annexes D-G, > CIF) leave the clip to the stock player. */
static int open_h263(void) {
    int n = read_frame_at(0);
    h263_pic_info_t info;
    if (n <= 0 || h263_peek(g_s.cbuf, (uint32_t)n, &info) != H263_OK) return -1;
    uint32_t size = h263_dec_mem_size(info.width, info.height);
    g_s.vmem = size ? g_api->mem_alloc(size) : NULL;
    if (!g_s.vmem) return -1;
    g_s.h263 = h263_dec_init(g_s.vmem, size, info.width, info.height);
    if (!g_s.h263) return -1;
    ace_vseq_init(&g_s.vseq, &g_h263_ops);
    g_p.src_w = info.width;
    g_p.src_h = info.height;
    return 0;
}

/* Acquire everything for playback. On re-entry (first == 0) the clock, view
 * and loop settings in g_p are kept. Returns 0, or <0 with nothing held. */
static int session_open(int first) {
    /* user settings to carry over a screen exit/re-entry (g_p is re-initialised) */
    ace_player_keep_t keep;
    ace_player_keep(&g_p, &keep);
    uint8_t magic[12];
    uint32_t got = 0;

    memset(&g_s, 0, sizeof(g_s));
    g_s.fh = g_api->fs_open(g_ctx->path, ACE_FS_READ_ONLY);
    if (g_s.fh < 0) { PLOG("p_open", g_s.fh, 0); return -1; }
    g_s.open = 1;
    if (g_api->fs_get_file_size(g_s.fh, &g_s.fsize) != 0 || g_s.fsize < 64) FAIL();

    ace_io_t io = { NULL, io_read, io_seek, io_size };
    ace_player_init(&g_p);
    if (io_seek(NULL, 0) != 0 || g_api->fs_read(g_s.fh, magic, 12, &got) != 0 || got != 12) FAIL();

    if (memcmp(magic, "RIFF", 4) == 0 && memcmp(magic + 8, "AVI ", 4) == 0) {
        avi_init(&g_p.avi, io);
        if (avi_probe(&g_p.avi) != 0 || ace_avi_vcodec(&g_p.avi) == ACE_VCODEC_NONE) FAIL();
        /* idx1's entry count, else dwTotalFrames (a hint) + slack, within
         * what we can afford; the rest of the session still has to fit */
        uint32_t cap = g_api->mem_max_free() / AVI_INDEX_MEM_DIV / sizeof(avi_frame_t);
        uint32_t n = avi_index_capacity(&g_p.avi, cap < AVI_MAX_FRAMES ? cap : AVI_MAX_FRAMES);
        g_s.avi_frames = (avi_frame_t *)g_api->mem_alloc(n * sizeof(avi_frame_t));
        if (!g_s.avi_frames) FAIL();
        g_p.avi.video_frames = g_s.avi_frames;
        g_p.avi.max_video_frames = n;
    } else {
        /* stsz/stco stay on the card (lazy index); stsc/stts are small */
        g_s.stsc = (mp4_stsc_entry_t *)g_api->mem_alloc(ACE_MP4_MAX_STSC * sizeof(mp4_stsc_entry_t));
        g_s.stts = (mp4_stts_entry_t *)g_api->mem_alloc(ACE_MP4_MAX_STTS * sizeof(mp4_stts_entry_t));
        if (!g_s.stsc || !g_s.stts) FAIL();
        g_p.mp4.video.stsc = g_s.stsc;
        g_p.mp4.video.max_stsc = ACE_MP4_MAX_STSC;
        g_p.mp4.video.stts = g_s.stts;
        g_p.mp4.video.max_stts = ACE_MP4_MAX_STTS;
    }
    if (ace_player_open(&g_p, io) != 0 || g_p.frame_count == 0) FAIL();
    g_s.codec = (uint8_t)ace_player_codec(&g_p);
    if (g_s.codec == ACE_VCODEC_NONE) FAIL();

    g_s.cbuf = (uint8_t *)g_api->mem_alloc(CBUF_INITIAL);
    if (!g_s.cbuf) FAIL();
    g_s.cbuf_cap = CBUF_INITIAL;
    g_p.frame_index = 0;
    if ((g_s.codec == ACE_VCODEC_H263 ? open_h263() : open_mjpeg()) != 0) FAIL();
    g_p.shown_index = ACE_NO_FRAME;

    load_subtitles();

    if (first) {
        ace_player_seek_to(&g_p, ace_resume_start_ms(ace_resume_get(&g_res, g_path_hash), g_p.duration_ms));
        g_p.volume = (uint8_t)ace_resume_get_volume(&g_res, ACE_VOL_DEFAULT, ACE_VOL_MAX);
    } else {
        ace_player_restore(&g_p, &keep);
    }
    ace_view_clamp(&g_p.view, g_p.src_w, g_p.src_h);
    g_s.last_ticks = ACE_GetTicks32k();
    return 0;

fail:
    session_close();
    return -1;
}

/* --------------------------------------------------------------- output */

static void render(void) {
    const void *layer = ace_gdi_active_layer();
    if (!layer || ACE_GDI_LAYER_W(layer) != ACE_LCD_W || ACE_GDI_LAYER_H(layer) != ACE_LCD_H ||
        ACE_GDI_LAYER_BPP(layer) != 16 || !ACE_GDI_LAYER_BUF(layer)) {
        /* unexpected layer: show a red screen instead of writing blind */
        g_api->draw_solid_rect(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1, g_api->color_argb(255, 160, 0, 0));
    } else if (g_s.have_frame && g_s.codec == ACE_VCODEC_H263) {
        ace_yuv_frame_t f;
        h263_dec_frame(g_s.h263, &f);
        ace_player_render_yuv(&g_p, &f, ACE_GDI_LAYER_BUF(layer));
    } else if (g_s.have_frame) {
        ace_player_render(&g_p, g_s.frame, ACE_GDI_LAYER_BUF(layer));
    } else {
        g_api->draw_solid_rect(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1, g_api->color_argb(255, 0, 0, 0));
    }
    g_api->blt_previous(0, 0, ACE_LCD_W - 1, ACE_LCD_H - 1);
}

/* ----------------------------------------------------------------- audio */

static void on_audio(int result, void *user) {
    ace_av_on_result(&g_av, result, (uint32_t)(uintptr_t)user);
}

/* Sidecar ext slot for a speed (see g_audio_ext), 0 if none. */
static uint8_t audio_ext_of(uint8_t speed_q4) {
    for (uint32_t i = 0; i < ACE_SPEED_COUNT; i++)
        if (ace_speed_levels[i] == speed_q4) return g_audio_ext[i];
    return 0;
}

/* g_audio_path = the sidecar for (speed, ext); -1 if it does not fit the
 * firmware request. */
static int audio_path(uint8_t speed_q4, const char *ext) {
    char e[16];
    if (ace_av_sidecar_ext(e, sizeof(e), speed_q4, ext) != 0 ||
        ace_ucs2_replace_ext(g_audio_path, ACE_UCS2_PATH_CAP, g_ctx->path, e) != 0 ||
        (ace_ucs2_len(g_audio_path) + 1u) * 2u > ACE_MDI_PATH_MAX_BYTES)
        return -1;
    return 0;
}

static int aud_has_speed(uint8_t speed_q4) {
    return audio_ext_of(speed_q4) != 0;
}

/* No 2 KiB seek cache: MED builds it in the background and might still write
 * it after a stop, when our image may already be freed (unverified). The
 * firmware copies the path into its request, so g_audio_path may be reused. */
static int aud_play(uint32_t start_ms, uint8_t speed_q4, uint32_t tag) {
    uint8_t x = audio_ext_of(speed_q4);
    if (!x || audio_path(speed_q4, g_audio_exts[x - 1u]) != 0) return ACE_MDI_AUDIO_FAIL;
    return ACE_MDI_PlayFilePortion(g_audio_path, start_ms, 0, ACE_AUD_PLAY_ONCE, NULL,
                                   on_audio, (void *)(uintptr_t)tag, ACE_AUD_VOL_EX(g_p.volume),
                                   ACE_AUD_PATH_DEFAULT);
}

static void aud_stop(void) {
    ACE_MDI_StopFile();
}

static int aud_pause(uint32_t tag) {
    return ACE_MDI_Pause(on_audio, (void *)(uintptr_t)tag);
}

static int aud_resume(uint32_t tag) {
    return ACE_MDI_Resume(on_audio, (void *)(uintptr_t)tag);
}

static int aud_progress(uint32_t *ms) {
    return ACE_MDI_GetProgressTime(ms);
}

static const ace_av_ops_t g_aud_ops = { aud_play, aud_stop, aud_pause, aud_resume, aud_progress,
                                        aud_has_speed };

/* Per speed, `<video>[.sNNN].mp3`, else `.amr`, if it exists and its path
 * fits the firmware request; any one found enables audio for this launch. */
static void audio_find_sidecar(void) {
    uint8_t any = 0;
    ace_av_init(&g_av, NULL);
    for (uint32_t i = 0; i < ACE_SPEED_COUNT; i++) {
        g_audio_ext[i] = 0;
        for (uint32_t j = 0; j < sizeof(g_audio_exts) / sizeof(g_audio_exts[0]); j++) {
            if (audio_path(ace_speed_levels[i], g_audio_exts[j]) != 0) continue;
            int h = g_api->fs_open(g_audio_path, ACE_FS_READ_ONLY);
            if (h >= 0) {
                g_api->fs_close(h);
                g_audio_ext[i] = (uint8_t)(j + 1u);
                any = 1;
                break;
            }
        }
    }
    if (any) ace_av_init(&g_av, &g_aud_ops);
}

/* Volume level 0 mutes, like the stock video player. */
static void audio_volume(void) {
    if (!g_audio_on) return;
    uint8_t mute = g_p.volume == 0;
    if (mute != g_audio_muted) {
        ACE_MDI_SetMute(ACE_AUD_VOL_TYPE_MEDIA, mute);
        g_audio_muted = mute;
    }
    if (!mute) ACE_MDI_SetVolume(ACE_AUD_VOL_TYPE_MEDIA, ACE_AUD_VOL_EX(g_p.volume));
}

/* Screen entry: take the audio over from background players (music, FM),
 * as the stock video player does, and (re)start at the current position. */
static void audio_open(void) {
    if (!g_av.ops || g_audio_on) return;
    ACE_MDI_SuspendBackground();
    g_audio_on = 1;
    g_audio_muted = 0xFF;
    audio_volume();
    ace_av_seek(&g_av);
}

/* Screen exit or leave: stop, unmute, hand the audio back. */
static void audio_close(void) {
    if (!g_audio_on) return;
    ace_av_stop(&g_av);
    ACE_MDI_SetMute(ACE_AUD_VOL_TYPE_MEDIA, 0);
    ACE_MDI_ResumeBackground();
    g_audio_on = 0;
}

static void audio_sync(void) {
    if (g_audio_on) ace_av_update(&g_av, &g_p, ACE_GetTicks32k());
}

/* ---------------------------------------------------------------- timing */

static uint32_t elapsed_ms(void) {
    uint32_t now = ACE_GetTicks32k();
    uint32_t ticks = now - g_s.last_ticks + g_s.tick_rem; /* wraps every 36 h: fine */
    g_s.last_ticks = now;
    uint32_t ms = (uint32_t)(((uint64_t)ticks * 1000u) >> 15);
    g_s.tick_rem = ticks - (uint32_t)(((uint64_t)ms << 15) / 1000u);
    if (ms > 1000u) ms = 1000u; /* after a long stall do not jump ahead wildly */
    return ms;
}

static void on_tick(void);
static void leave(void);

static void arm_tick(uint32_t ms) {
    if (g_exiting || !g_s.open) return;
    /* keys re-arm while the timer may be pending: never start an id twice */
    g_api->stop_timer(g_api->timer_id[0]);
    g_api->start_timer(g_api->timer_id[0], ms, on_tick);
}

static void schedule_next(void) {
    uint32_t ms;
    if (g_p.paused) {
        ms = TICK_PAUSED_MS;
    } else {
        ms = ace_player_ms_to_next(&g_p);
        if (ms < TICK_MIN_MS) ms = TICK_MIN_MS;
        if (ms > TICK_MAX_MS) ms = TICK_MAX_MS;
    }
    arm_tick(ms);
}

static void on_tick(void) {
    if (g_exiting || !g_s.open) return;
    uint32_t wall = elapsed_ms();   /* always: keeps the wall clock current */
    int due = g_audio_on ? ace_av_advance(&g_av, &g_p, wall, ACE_GetTicks32k())
                         : ace_player_advance(&g_p, wall);
    if (due) {
        if (decode_current_frame() != 0) g_p.shown_index = g_p.frame_index; /* skip a bad frame */
        if (g_p.io_errors >= ACE_IO_ERRORS_MAX) {
            /* the card is gone (or failing): stop, keep the last resume point */
            PLOG("p_io", g_p.frame_index, g_p.io_errors);
            leave();
            return;
        }
        render();
    }
    schedule_next();
}

/* ------------------------------------------------------------------ keys */

static void leave(void) {
    if (g_exiting) return;
    g_exiting = 1;
    g_api->stop_timer(g_api->timer_id[0]);
    audio_close();
    g_api->request_exit();
}

static void player_key(ace_key_t k) {
    if (g_exiting || !g_s.open) return;
    uint32_t pos = g_p.pts_ms;
    uint8_t vol = g_p.volume;
    ace_player_handle_key(&g_p, k);
    if (g_p.volume != vol) audio_volume();
    if (g_p.pts_ms != pos) {
        ace_av_seek(&g_av);               /* the next audio_sync plays from the new position */
        g_p.shown_index = ACE_NO_FRAME;   /* seek: decode the new frame now */
        on_tick();
        return;
    }
    audio_sync();                         /* pause/resume, speed change */
    render();
    schedule_next();
}

#define KEY_HANDLER(name, k) static void name(void) { player_key(k); }
KEY_HANDLER(k_ok, ACE_KEY_OK)
KEY_HANDLER(k_up, ACE_KEY_UP)
KEY_HANDLER(k_down, ACE_KEY_DOWN)
KEY_HANDLER(k_left, ACE_KEY_LEFT)
KEY_HANDLER(k_right, ACE_KEY_RIGHT)
KEY_HANDLER(k_star, ACE_KEY_STAR)
KEY_HANDLER(k_hash, ACE_KEY_HASH)
KEY_HANDLER(k_0, ACE_KEY_0)
KEY_HANDLER(k_1, ACE_KEY_1)
KEY_HANDLER(k_2, ACE_KEY_2)
KEY_HANDLER(k_3, ACE_KEY_3)
KEY_HANDLER(k_7, ACE_KEY_7)
KEY_HANDLER(k_9, ACE_KEY_9)
KEY_HANDLER(k_vol_up, ACE_KEY_VOL_UP)
KEY_HANDLER(k_vol_down, ACE_KEY_VOL_DOWN)

static void set_keys(void) {
    static const struct { uint8_t key; uint8_t repeat; ace_void_fn fn; } map[] = {
        { ACE_MMI_KEY_CSK, 0, k_ok },   { ACE_MMI_KEY_LSK, 0, k_ok },
        { ACE_MMI_KEY_24, 0, k_ok },    { ACE_MMI_KEY_ENTER, 0, k_ok },
        { ACE_MMI_KEY_UP, 1, k_up },    { ACE_MMI_KEY_DOWN, 1, k_down },
        { ACE_MMI_KEY_LEFT, 1, k_left },{ ACE_MMI_KEY_RIGHT, 1, k_right },
        { ACE_MMI_KEY_STAR, 0, k_star },{ ACE_MMI_KEY_POUND, 0, k_hash },
        { ACE_MMI_KEY_0, 0, k_0 },      { ACE_MMI_KEY_1, 0, k_1 },
        { ACE_MMI_KEY_2, 0, k_2 },      { ACE_MMI_KEY_3, 0, k_3 },
        { ACE_MMI_KEY_7, 0, k_7 },      { ACE_MMI_KEY_9, 0, k_9 },
        { ACE_MMI_KEY_VOL_UP, 1, k_vol_up }, { ACE_MMI_KEY_VOL_DOWN, 1, k_vol_down },
        { ACE_MMI_KEY_RSK, 0, leave },  { ACE_MMI_KEY_CLEAR, 0, leave },
    };
    /* END (18) is left to the framework: it closes the group -> screen_exit. */
    for (uint32_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        g_api->set_key_handler(map[i].fn, map[i].key, ACE_KEY_EVENT_DOWN);
        if (map[i].repeat) g_api->set_key_handler(map[i].fn, map[i].key, ACE_KEY_REPEAT);
    }
}

/* ---------------------------------------------------------------- screen */

static void screen_exit(void) {
    g_api->stop_timer(g_api->timer_id[0]);
    audio_close();
    if (g_s.open) {
        resume_save();
        session_close();
    }
}

/* ctx->on_deinit: the group is going away and the image is freed right after
 * we return. Normally screen_exit already released everything and this does
 * nothing; it matters when the framework de-inits the group without a
 * screen_exit (entry deferred by scrn_enter and never run, failed group
 * entry). Idempotent with screen_exit/leave/session_close; no UI calls, no
 * file writes (the position is only saved by a screen the user saw). */
static void on_deinit(void) {
    g_exiting = 1;                          /* late timer/key callbacks do nothing */
    g_api->stop_timer(g_api->timer_id[0]);
    audio_close();                          /* stops our play: no callback after this */
    session_close();                        /* clip handle + every mem_alloc block */
}

static void screen_entry(void) {
    const ace_api *api = g_api;
    if (!api->scrn_enter(api->group_id, api->screen_id, screen_exit, screen_entry, SCRN_TYPE))
        return;
    if (g_exiting) return;
    if (!g_s.open && session_open(0) != 0) {
        leave();          /* file vanished (card removed during a call...) */
        return;
    }
    set_keys();
    audio_open();
    on_tick();            /* starts the audio, decodes + draws the frame, arms the timer */
    if (!g_s.have_frame) render();
}

int ace_main(const uint16_t *path, const ace_api *api, ace_ctx *ctx) {
    (void)path; /* == ctx->path, which lives as long as this image */
    if (api->abi_version != ACE_ABI_VERSION) return 1;
    g_api = api;
    g_ctx = ctx;
    PLOG("p_main", ctx->file_size, api->mem_max_free());
    g_path_hash = ace_ucs2_hash(ctx->path);
    resume_load();
    if (session_open(1) != 0) return 1;      /* not ours: stock player */
    audio_find_sidecar();
    if (api->ui_begin(ctx) != 0) {
        session_close();
        return 1;
    }
    ctx->on_deinit = on_deinit;              /* the group owns us now */
    /* scrn_enter returns 0 when the framework is mid-transition: it queues the
     * entry and calls screen_entry again later (ZIMAGE 0xF03824A4). That is not
     * a failure, so once the UI group exists the player owns the session. */
    screen_entry();
    return 0;
}
