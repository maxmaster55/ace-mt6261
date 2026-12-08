#include "av_sync.h"
#include <string.h>

uint32_t ace_av_ticks_to_ms(uint32_t ticks) {
    return (uint32_t)(((uint64_t)ticks * 1000u) >> 15);
}

static uint32_t ms_to_ticks(uint32_t ms) {
    return (uint32_t)(((uint64_t)ms << 15) / 1000u);
}

static uint32_t absdiff(uint32_t a, uint32_t b) {
    return a > b ? a - b : b - a;
}

/* ms * num / den, saturated to 32 bits */
static uint32_t scale_ms(uint32_t ms, uint32_t num, uint32_t den) {
    uint64_t v = ((uint64_t)ms * num) / den;
    return v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)v;
}

uint32_t ace_av_to_file_ms(uint32_t video_ms, uint8_t speed_q4) {
    return speed_q4 ? scale_ms(video_ms, ACE_SPEED_1X, speed_q4) : video_ms;
}

uint32_t ace_av_to_video_ms(uint32_t file_ms, uint8_t speed_q4) {
    return speed_q4 ? scale_ms(file_ms, speed_q4, ACE_SPEED_1X) : file_ms;
}

int ace_av_sidecar_ext(char *out, uint32_t cap, uint8_t speed_q4, const char *ext) {
    uint32_t n = 0;
    if (speed_q4 != ACE_SPEED_1X) {
        uint32_t pct = ((uint32_t)speed_q4 * 100u + ACE_SPEED_1X / 2u) / ACE_SPEED_1X;
        if (pct > 999u || cap < 6u) return -1;
        out[n++] = 's';
        out[n++] = (char)('0' + pct / 100u);
        out[n++] = (char)('0' + pct / 10u % 10u);
        out[n++] = (char)('0' + pct % 10u);
        out[n++] = '.';
    }
    for (; *ext; ext++) {
        if (n + 1u >= cap) { if (cap) out[0] = 0; return -1; }
        out[n++] = *ext;
    }
    if (n >= cap) { if (cap) out[0] = 0; return -1; }
    out[n] = 0;
    return 0;
}

static int has_speed(const ace_av_t *s, uint8_t speed_q4) {
    return s->ops->has_speed ? s->ops->has_speed(speed_q4) != 0 : speed_q4 == ACE_SPEED_1X;
}

void ace_av_init(ace_av_t *s, const ace_av_ops_t *ops) {
    memset(s, 0, sizeof(*s));
    s->ops = ops;
    s->speed_q4 = ACE_SPEED_1X;
}

ace_av_want_t ace_av_want(const ace_player_t *p) {
    if (p->ended || p->frame_count == 0) return ACE_AV_WANT_STOP;
    return p->paused ? ACE_AV_WANT_PAUSE : ACE_AV_WANT_PLAY;
}

/* (Re)started at file position pos: forget the anchor, look for a new one,
 * and poll on the next ace_av_clock(). */
static void begin_lock(ace_av_t *s, uint32_t pos, uint32_t now) {
    s->locked = 0;
    s->have_first = 0;
    s->no_lock = 0;
    s->start_ms = pos;
    s->start_ticks = now;
    s->poll_ticks = now - ms_to_ticks(ACE_AV_LOCK_POLL_MS);
}

static void stop_audio(ace_av_t *s) {
    s->tag++;               /* the synchronous -9006 of this stop is now stale */
    s->ops->stop();
    s->state = ACE_AV_OFF;
    s->locked = 0;
}

/* Play the sidecar of the current speed from video position video_ms. */
static void start_audio(ace_av_t *s, uint32_t video_ms, uint32_t now) {
    uint32_t pos = ace_av_to_file_ms(video_ms, s->speed_q4);
    s->tag++;
    if (s->ops->play(pos, s->speed_q4, s->tag) != 0) {
        s->failed = 1;      /* busy (call, recording) or bad file: stay silent */
        return;
    }
    s->state = ACE_AV_PLAYING;
    begin_lock(s, pos, now);
}

void ace_av_update(ace_av_t *s, const ace_player_t *p, uint32_t now_ticks) {
    if (!s->ops) return;
    if (p->speed_q4 != s->speed_q4) {
        /* another speed is another file: stop; the play below (now, or on
         * resume when paused) starts the new one at the mapped position */
        if (s->state != ACE_AV_OFF) stop_audio(s);
        s->speed_q4 = p->speed_q4;
        s->eof = 0;
        s->failed = 0;
    }
    ace_av_want_t want = ace_av_want(p);
    if (want != ACE_AV_WANT_STOP && !has_speed(s, s->speed_q4)) want = ACE_AV_WANT_STOP; /* silent */
    if (want == ACE_AV_WANT_PLAY && s->want != ACE_AV_WANT_PLAY) s->failed = 0; /* fresh start: retry */
    s->want = (uint8_t)want;

    switch (want) {
    case ACE_AV_WANT_STOP:
        if (s->state != ACE_AV_OFF) stop_audio(s);
        break;
    case ACE_AV_WANT_PAUSE:
        if (s->state == ACE_AV_PLAYING) {
            if (s->ops->pause(s->tag) == 0) {
                s->state = ACE_AV_PAUSED;
                s->locked = 0;
            } else {
                stop_audio(s);   /* cannot pause (-9024): resume replays from the position */
            }
        }
        break;
    case ACE_AV_WANT_PLAY:
        if (s->state == ACE_AV_PAUSED) {
            if (s->ops->resume(s->tag) == 0) {
                s->state = ACE_AV_PLAYING;
                begin_lock(s, ace_av_to_file_ms(p->pts_ms, s->speed_q4), now_ticks);
            } else {
                stop_audio(s);
            }
        }
        if (s->state == ACE_AV_OFF && !s->eof && !s->failed) start_audio(s, p->pts_ms, now_ticks);
        break;
    }
}

void ace_av_seek(ace_av_t *s) {
    if (!s->ops) return;
    if (s->state != ACE_AV_OFF) stop_audio(s);
    s->eof = 0;
    s->failed = 0;
}

void ace_av_stop(ace_av_t *s) {
    if (!s->ops) return;
    if (s->state != ACE_AV_OFF) stop_audio(s);
    s->want = ACE_AV_WANT_STOP;
}

/* One progress reading (file ms). Before the lock it must have moved since
 * the first reading (the audio really runs) and agree with the video position
 * (mapped to the file) within ACE_AV_LOCK_TOL_MS. The firmware is read as an absolute file position (I);
 * should it count from start_ms instead, the closer interpretation wins. */
static void take_reading(ace_av_t *s, uint32_t r, uint32_t now) {
    if (!s->locked) {
        if (!s->have_first) {
            s->first_ms = r;
            s->have_first = 1;
            return;
        }
        if (r == s->first_ms) return;               /* not started yet */
        uint32_t expected = s->start_ms + ace_av_ticks_to_ms(now - s->start_ticks);
        uint32_t abs_err = absdiff(r, expected);
        uint32_t rel_err = absdiff(r + s->start_ms, expected);
        s->rel_base = rel_err < abs_err ? s->start_ms : 0;
        if ((rel_err < abs_err ? rel_err : abs_err) > ACE_AV_LOCK_TOL_MS) {
            s->no_lock = 1;                         /* untrustworthy: video clock */
            return;
        }
        s->locked = 1;
    }
    s->anchor_ms = r + s->rel_base;
    s->anchor_ticks = now;
}

int ace_av_clock(ace_av_t *s, uint32_t now_ticks, uint32_t *ms) {
    if (!s->ops || s->state != ACE_AV_PLAYING) return 0;
    uint32_t interval = ms_to_ticks(s->locked ? ACE_AV_POLL_MS : ACE_AV_LOCK_POLL_MS);
    if (!s->no_lock && now_ticks - s->poll_ticks >= interval) {
        uint32_t r = 0;
        s->poll_ticks = now_ticks;
        if (s->ops->progress(&r) == 0) take_reading(s, r, now_ticks);
    }
    if (!s->locked) return 0;
    *ms = ace_av_to_video_ms(s->anchor_ms + ace_av_ticks_to_ms(now_ticks - s->anchor_ticks), s->speed_q4);
    return 1;
}

int ace_av_advance(ace_av_t *s, ace_player_t *p, uint32_t wall_ms, uint32_t now_ticks) {
    uint32_t before = p->pts_ms, audio_ms;
    int due = ace_av_clock(s, now_ticks, &audio_ms) ? ace_player_advance_to(p, audio_ms)
                                                    : ace_player_advance(p, wall_ms);
    if (p->pts_ms < before) ace_av_seek(s);     /* A-B loop wrapped back to A */
    ace_av_update(s, p, now_ticks);
    return due;
}

void ace_av_on_result(ace_av_t *s, int result, uint32_t tag) {
    if (!s->ops || tag != s->tag || s->state == ACE_AV_OFF) return;  /* stale: our own stop/replay */
    s->state = ACE_AV_OFF;
    s->locked = 0;
    if (result == ACE_AV_RES_EOF || result == ACE_AV_RES_OK) s->eof = 1;
    else s->failed = 1;     /* error, or terminated by someone else: run silent */
}
