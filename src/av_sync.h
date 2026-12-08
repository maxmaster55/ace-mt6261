#ifndef ACE_AV_SYNC_H
#define ACE_AV_SYNC_H

/*
 * av_sync - audio side of the player: drives a sidecar audio file through an
 * abstract play/stop/pause/resume/progress interface (the firmware MDI audio
 * API on the phone, a recording fake in the host tests) and turns its
 * progress into the master clock for the video.
 *
 * The caller never issues audio commands itself. After any change to the
 * player state it calls ace_av_update(), which compares what the audio should
 * be doing (playing, paused, or stopped) with what it is doing and issues the
 * commands that close the gap. Discontinuities of the media clock (user seek,
 * A-B loop wrap, replay, screen re-entry) are reported with ace_av_seek(),
 * which stops the audio so the next update restarts it at the new position.
 *
 * Speed: the firmware has no rate control, so each speed has its own sidecar,
 * time-stretched on the PC to duration / speed (tools/ace_convert.py, named by
 * ace_av_sidecar_ext()). At speed s the file for s plays from video_ms / s and
 * its position maps back as audio_ms * s; a speed change stops the audio and
 * plays the other file at the mapped position. A speed without a sidecar
 * (ops->has_speed() == 0) is silent and the video runs on the wall clock.
 *
 * Clock: while the audio plays, ace_av_clock() polls its progress every
 * ACE_AV_POLL_MS and interpolates in between with the 32 kHz tick (the file
 * always plays in real time, so the anchor and the lock check are in file ms;
 * only the result is scaled by the speed). It reports no clock (the caller
 * keeps the wall clock) until the audio has visibly started and the reading
 * agrees with the video position, and whenever the audio is not playing: no
 * sidecar for this speed, refused (busy: call, recording), ended, or
 * terminated by someone else.
 *
 * Completion callbacks carry a tag (passed as the firmware user_data). Every
 * stop and play takes a new tag first, so the -9006 the firmware delivers for
 * our own stop or replay is stale on arrival and ignored.
 */

#include <stdint.h>
#include "player_core.h"

/* Firmware result codes the logic distinguishes (values: src/ace_audio.h). */
#define ACE_AV_RES_OK          0
#define ACE_AV_RES_EOF     (-9005)
#define ACE_AV_RES_TERMINATED (-9006)

#define ACE_AV_POLL_MS        300u   /* progress poll while locked (250..500) */
#define ACE_AV_LOCK_POLL_MS   100u   /* poll while waiting for the audio to start */
#define ACE_AV_LOCK_TOL_MS   1500u   /* max |audio - expected| accepted at lock */

typedef struct {
    /* Play the sidecar for speed_q4 from start_ms (a position in that file).
     * 0 on success, else a negative firmware code. `tag` goes back to
     * ace_av_on_result() with the completion of this play. */
    int  (*play)(uint32_t start_ms, uint8_t speed_q4, uint32_t tag);
    void (*stop)(void);
    int  (*pause)(uint32_t tag);
    int  (*resume)(uint32_t tag);
    int  (*progress)(uint32_t *ms);
    /* 1 if there is a sidecar for speed_q4. NULL: only for ACE_SPEED_1X. */
    int  (*has_speed)(uint8_t speed_q4);
} ace_av_ops_t;

typedef enum {
    ACE_AV_OFF = 0,     /* nothing of ours is playing */
    ACE_AV_PLAYING,
    ACE_AV_PAUSED,
} ace_av_state_t;

typedef enum {
    ACE_AV_WANT_STOP = 0,
    ACE_AV_WANT_PLAY,
    ACE_AV_WANT_PAUSE,
} ace_av_want_t;

typedef struct {
    const ace_av_ops_t *ops;  /* NULL: no sidecar, the module does nothing */
    uint8_t state;            /* ace_av_state_t */
    uint8_t want;             /* last ace_av_want_t seen by ace_av_update */
    uint8_t eof;              /* audio ran out: stay off until the next seek */
    uint8_t failed;           /* play refused/lost: retry on the next start */
    uint8_t locked;           /* anchor valid: ace_av_clock() is the master */
    uint8_t have_first;       /* first progress reading after (re)start taken */
    uint8_t no_lock;          /* readings disagree with the video: never lock */
    uint8_t speed_q4;         /* speed (= sidecar file) the state refers to */
    uint32_t tag;             /* tag of the current play */
    /* positions below are in the sidecar's own (file) ms */
    uint32_t start_ms;        /* position at the last (re)start */
    uint32_t start_ticks;     /* 32 kHz tick of the last (re)start */
    uint32_t first_ms;        /* first progress reading since then */
    uint32_t rel_base;        /* 0, or start_ms if progress counts from the start */
    uint32_t anchor_ms;       /* position of the last reading */
    uint32_t anchor_ticks;
    uint32_t poll_ticks;      /* tick of the last poll */
} ace_av_t;

/* ops == NULL disables audio (no sidecar): every call below is then a no-op. */
void ace_av_init(ace_av_t *s, const ace_av_ops_t *ops);

/* What the audio should be doing for this player state (ignoring whether
 * there is a sidecar for its speed). */
ace_av_want_t ace_av_want(const ace_player_t *p);

/* Reconcile the audio with the player (issues play/stop/pause/resume). */
void ace_av_update(ace_av_t *s, const ace_player_t *p, uint32_t now_ticks);

/* The media clock jumped: stop the audio; the next update restarts it at the
 * new position. Also clears the ended/failed latches. */
void ace_av_seek(ace_av_t *s);

/* Stop the audio (exit). The next update would start it again. */
void ace_av_stop(ace_av_t *s);

/* Audio master clock: 1 and *ms = current audio position mapped to video
 * time (x speed), or 0 (use the video clock). May poll the progress (one
 * blocking firmware call). */
int ace_av_clock(ace_av_t *s, uint32_t now_ticks, uint32_t *ms);

/* One player tick: advance the media clock (audio master if locked, else by
 * wall_ms), report an A-B wrap as a seek, then reconcile the audio. Returns
 * ace_player_advance()'s "new frame due". */
int ace_av_advance(ace_av_t *s, ace_player_t *p, uint32_t wall_ms, uint32_t now_ticks);

/* Completion callback of a play (firmware result code, tag of that play). */
void ace_av_on_result(ace_av_t *s, int result, uint32_t tag);

/* 32 kHz ticks -> ms (exact for any 32-bit tick delta). */
uint32_t ace_av_ticks_to_ms(uint32_t ticks);

/* Time mapping at speed_q4 (x/16): position in the stretched sidecar for a
 * video position (video_ms / speed), and back (file_ms * speed). */
uint32_t ace_av_to_file_ms(uint32_t video_ms, uint8_t speed_q4);
uint32_t ace_av_to_video_ms(uint32_t file_ms, uint8_t speed_q4);

/* Sidecar extension (replaces the video's) for a speed: "<ext>" at 1x, else
 * "s<percent, 3 digits>.<ext>", e.g. "s050.mp3", "s150.amr", "s200.mp3".
 * Must match tools/ace_convert.py speed_tag(). 0, or -1 if it does not fit. */
int ace_av_sidecar_ext(char *out, uint32_t cap, uint8_t speed_q4, const char *ext);

#endif
