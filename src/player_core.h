#ifndef ACE_PLAYER_CORE_H
#define ACE_PLAYER_CORE_H

#include "mp4_demux.h"
#include "avi_demux.h"
#include "zoom_blit.h"
#include "srt_parser.h"

typedef enum {
    ACE_FMT_NONE = 0,
    ACE_FMT_MP4  = 1,
    ACE_FMT_AVI  = 2,
} ace_container_t;

/* Video codecs the player decodes itself. */
typedef enum {
    ACE_VCODEC_NONE  = 0,   /* anything else: the stock player takes the file */
    ACE_VCODEC_MJPEG = 1,   /* intra-only, decoded to RGB565 (ace_jpeg) */
    ACE_VCODEC_H263  = 2,   /* I/P pictures, decoded to YUV 4:2:0 in order (h263_dec, vid_seq) */
} ace_vcodec_t;

typedef enum {
    ACE_KEY_NONE = 0,
    ACE_KEY_OK,
    ACE_KEY_UP,
    ACE_KEY_DOWN,
    ACE_KEY_LEFT,
    ACE_KEY_RIGHT,
    ACE_KEY_STAR,     /* Toggle 90° landscape fullscreen */
    ACE_KEY_HASH,     /* Cycle zoom 1x -> 1.5x -> 2x -> 3x -> 4x */
    ACE_KEY_0,        /* Reset zoom & pan */
    ACE_KEY_1,        /* Cycle playback speed 0.5x / 1x / 1.5x / 2x */
    ACE_KEY_2,        /* A-B loop */
    ACE_KEY_3,        /* Toggle OSD */
    ACE_KEY_7,        /* Seek -60s */
    ACE_KEY_9,        /* Seek +60s */
    ACE_KEY_VOL_UP,   /* Volume +1 (side keys; independent of zoom) */
    ACE_KEY_VOL_DOWN, /* Volume -1 */
} ace_key_t;

#define ACE_NO_FRAME 0xFFFFFFFFu
#define ACE_PLAYER_ERR_IO (-3)     /* frame reads: the card read failed (== ACE_MP4_ERR_IO, AVI -3) */
#define ACE_IO_ERRORS_MAX 10u      /* consecutive failed card reads after which the player gives up */
#define ACE_VOL_MAX      15u   /* media volume level 0..15 (firmware set_volume range) */
#define ACE_VOL_DEFAULT  8u
#define ACE_SPEED_1X     16u   /* speed_q4 at normal speed */
#define ACE_SPEED_COUNT  4
/* Playback speeds key 1 cycles through, as speed_q4 (x/16). The converter
 * (tools/ace_convert.py SPEEDS) writes one time-stretched sidecar per speed. */
extern const uint8_t ace_speed_levels[ACE_SPEED_COUNT];

typedef struct {
    ace_container_t fmt;
    mp4_demux_t mp4;
    avi_demux_t avi;
    srt_track_t srt;

    uint16_t src_w;
    uint16_t src_h;
    uint32_t frame_index;
    uint32_t frame_count;
    uint32_t pts_ms;
    uint32_t duration_ms;

    ace_view_t view;
    uint8_t paused;
    uint8_t show_osd;
    uint8_t volume;         /* 0..ACE_VOL_MAX */
    uint8_t speed_q4;       /* 8, 16, 24, 32 */
    uint8_t ab_state;       /* 0=off, 1=A set, 2=looping */
    uint8_t ended;          /* clock reached duration (playback paused there) */
    uint32_t ab_a_ms;
    uint32_t ab_b_ms;

    /* Media clock: pts_ms advances by wall time x speed in ace_player_advance().
     * clock_frac keeps the sub-millisecond remainder in 1/16 ms (speed is Q4). */
    uint32_t clock_frac;
    uint32_t shown_index;   /* frame currently on screen, ACE_NO_FRAME if none */
    uint8_t io_errors;      /* consecutive frame reads that failed on the card
                               (ACE_PLAYER_ERR_IO; bad data does not count), saturates */
} ace_player_t;

/* What survives a screen exit and re-entry (the session is closed and
 * reopened in between, which re-initialises ace_player_t). */
typedef struct {
    ace_view_t view;
    uint8_t show_osd, volume, speed_q4, ab_state, paused, ended;
    uint32_t ab_a_ms, ab_b_ms, pts_ms;
} ace_player_keep_t;

void ace_player_keep(const ace_player_t *p, ace_player_keep_t *k);

/* After the clip is open again: restore the settings and the position. An
 * ended clip stays ended (OK replays it). */
void ace_player_restore(ace_player_t *p, const ace_player_keep_t *k);

/* Initialize player state (caller must wire sample/chunk arrays on p->mp4 / p->avi before open). */
void ace_player_init(ace_player_t *p);

/* Auto-detect MP4 or AVI container and open it. Returns 0 on success. */
int ace_player_open(ace_player_t *p, ace_io_t io);

/* Handle keypad event (play/pause, zoom, pan, seek, speed, landscape, A-B loop, OSD). */
void ace_player_handle_key(ace_player_t *p, ace_key_t key);

/* Video codec of an opened clip / of a probed AVI (by fourcc). */
ace_vcodec_t ace_player_codec(const ace_player_t *p);
ace_vcodec_t ace_avi_vcodec(const avi_demux_t *a);

/* 1 if the video track is Motion-JPEG. */
int ace_player_is_mjpeg(const ace_player_t *p);

/* Jump the media clock to `ms` (clamped to the clip); clears the end state. */
void ace_player_seek_to(ace_player_t *p, uint32_t ms);

/* Advance the media clock by `wall_ms` of real time (scaled by speed, stopped
 * while paused; A-B loop and end-of-clip handled here). Sets frame_index to the
 * frame due at the new clock and returns 1 if that differs from the frame on
 * screen, i.e. late frames are skipped rather than queued. */
int ace_player_advance(ace_player_t *p, uint32_t wall_ms);

/* Same, but the media clock is driven by an external master (the audio
 * clock): the clock moves to `ms` if that is ahead of it, never back, so a
 * video that runs ahead of the master holds its frame until the master
 * catches up. Paused/ended clips do not move. A-B loop and end as above. */
int ace_player_advance_to(ace_player_t *p, uint32_t ms);

/* Read frame `frame_index` (compressed) into dst and mark it as shown.
 * Returns its size, or <0 (-2: larger than dst_cap, meta->size tells how big;
 * ACE_PLAYER_ERR_IO: the card read failed; -1: no such frame / bad index).
 * Card failures count in p->io_errors, a successful read resets it. */
int ace_player_read_frame(ace_player_t *p, uint8_t *dst, uint32_t dst_cap, ace_sample_loc_t *meta);

/* Read frame `index` without touching the playback state; same results. */
int ace_player_read_frame_at(ace_player_t *p, uint32_t index, uint8_t *dst, uint32_t dst_cap,
                             ace_sample_loc_t *meta);

/* Read only the first `len` bytes of frame `index` (picture header peek).
 * Returns the bytes read (fewer if the frame is shorter) or <0. */
int ace_player_peek_frame(ace_player_t *p, uint32_t index, uint8_t *dst, uint32_t len);

/* Milliseconds of media time until the frame after the shown one is due at the
 * current speed (wall-clock ms), for scheduling the next timer; 0 if due now. */
uint32_t ace_player_ms_to_next(const ace_player_t *p);

/* Render decoded RGB565 frame with current zoom/pan/rotation + OSD + subtitle into 240x320 fb. */
void ace_player_render(const ace_player_t *p, const uint16_t *rgb565_frame, uint16_t *lcd_fb);

/* Same for a decoded YUV 4:2:0 picture (converted to RGB565 while blitting). */
void ace_player_render_yuv(const ace_player_t *p, const ace_yuv_frame_t *frame, uint16_t *lcd_fb);

#endif
