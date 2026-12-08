#include "player_core.h"
#include <string.h>

static const uint16_t ZOOM_LEVELS[] = {
    ACE_ZOOM_1X, ACE_ZOOM_1_5X, ACE_ZOOM_2X, ACE_ZOOM_3X, ACE_ZOOM_4X
};
const uint8_t ace_speed_levels[ACE_SPEED_COUNT] = { 8, 16, 24, 32 }; /* 0.5x, 1.0x, 1.5x, 2.0x */

void ace_player_init(ace_player_t *p) {
    memset(p, 0, sizeof(*p));
    p->view.zoom_q8 = ACE_ZOOM_1X;
    p->show_osd = 1;
    p->volume = ACE_VOL_DEFAULT;
    p->speed_q4 = ACE_SPEED_1X;
    p->shown_index = ACE_NO_FRAME;
}

int ace_player_open(ace_player_t *p, ace_io_t io) {
    uint8_t magic[12];
    if (io.seek(io.ctx, 0) != 0 || io.read(io.ctx, magic, 12) != 12) return -1;

    if (memcmp(magic, "RIFF", 4) == 0 && memcmp(magic + 8, "AVI ", 4) == 0) {
        p->avi.io = io;
        if (avi_open(&p->avi) != 0) return -2;
        p->fmt = ACE_FMT_AVI;
        p->src_w = (uint16_t)(p->avi.width ? p->avi.width : 240);
        p->src_h = (uint16_t)(p->avi.height ? p->avi.height : 320);
        p->frame_count = p->avi.video_count;
        p->duration_ms = avi_duration_ms(&p->avi);
        p->frame_index = 0;
        p->pts_ms = 0;
        return 0;
    }

    /* Try ISO-BMFF MP4 */
    p->mp4.io = io;
    if (mp4_open(&p->mp4) != 0 || !p->mp4.video.present) return -3;
    p->fmt = ACE_FMT_MP4;
    p->src_w = p->mp4.video.width ? p->mp4.video.width : 240;
    p->src_h = p->mp4.video.height ? p->mp4.video.height : 320;
    p->frame_count = p->mp4.video.sample_count;
    p->duration_ms = mp4_duration_ms(&p->mp4.video);
    p->frame_index = 0;
    p->pts_ms = 0;
    return 0;
}

static uint32_t frame_for_ms(ace_player_t *p, uint32_t ms) {
    if (p->fmt == ACE_FMT_MP4) return mp4_seek_ms(&p->mp4.video, ms);
    if (p->fmt == ACE_FMT_AVI) return avi_seek_ms(&p->avi, ms);
    return 0;
}

void ace_player_seek_to(ace_player_t *p, uint32_t ms) {
    if (p->duration_ms > 0 && ms > p->duration_ms) ms = p->duration_ms;
    p->pts_ms = ms;
    p->clock_frac = 0;
    p->frame_index = frame_for_ms(p, ms);
    if (p->ended && (p->duration_ms == 0 || ms < p->duration_ms)) {
        p->ended = 0;
        p->paused = 0;
    }
}

void ace_player_keep(const ace_player_t *p, ace_player_keep_t *k) {
    k->view = p->view;
    k->show_osd = p->show_osd;
    k->volume = p->volume;
    k->speed_q4 = p->speed_q4;
    k->ab_state = p->ab_state;
    k->paused = p->paused;
    k->ended = p->ended;
    k->ab_a_ms = p->ab_a_ms;
    k->ab_b_ms = p->ab_b_ms;
    k->pts_ms = p->pts_ms;
}

void ace_player_restore(ace_player_t *p, const ace_player_keep_t *k) {
    p->view = k->view;
    p->show_osd = k->show_osd;
    p->volume = k->volume;
    p->speed_q4 = k->speed_q4;
    p->ab_state = k->ab_state;
    p->ab_a_ms = k->ab_a_ms;
    p->ab_b_ms = k->ab_b_ms;
    ace_player_seek_to(p, k->pts_ms);
    p->paused = k->paused;      /* come back paused if we were (e.g. after a call) */
    if (k->ended || (p->duration_ms > 0 && p->pts_ms >= p->duration_ms)) {
        p->ended = 1;
        p->paused = 1;
    }
}

static void player_seek_rel(ace_player_t *p, int32_t delta_ms) {
    int64_t target = (int64_t)p->pts_ms + delta_ms;
    if (target < 0) target = 0;
    ace_player_seek_to(p, (uint32_t)target);
}

/* H.263 fourccs: 's263' (3GPP sample entry), 'h263'/'H263' (MP4, AVI). */
static int is_h263_tag(uint32_t be) {
    be &= ~0x20000000u;                           /* first letter to upper case */
    return be == 0x53323633u /* S263 */ || be == 0x48323633u /* H263 */;
}

static uint32_t bswap32(uint32_t v) {
    return v >> 24 | (v >> 8 & 0xFF00u) | (v << 8 & 0xFF0000u) | v << 24;
}

ace_vcodec_t ace_avi_vcodec(const avi_demux_t *a) {
    if (avi_is_mjpeg(a)) return ACE_VCODEC_MJPEG;
    if (is_h263_tag(bswap32(a->video_fourcc)) || is_h263_tag(bswap32(a->video_handler)))
        return ACE_VCODEC_H263;
    return ACE_VCODEC_NONE;
}

ace_vcodec_t ace_player_codec(const ace_player_t *p) {
    if (p->fmt == ACE_FMT_AVI) return ace_avi_vcodec(&p->avi);
    if (p->fmt == ACE_FMT_MP4) {
        uint32_t c = p->mp4.video.codec_fourcc;
        if (c == 0x6A706567u /* jpeg */ || c == 0x6D6A7061u /* mjpa */ ||
            c == 0x4A504547u /* JPEG */ || c == 0x4D4A5047u /* MJPG */)
            return ACE_VCODEC_MJPEG;
        if (is_h263_tag(c)) return ACE_VCODEC_H263;
    }
    return ACE_VCODEC_NONE;
}

int ace_player_is_mjpeg(const ace_player_t *p) {
    return ace_player_codec(p) == ACE_VCODEC_MJPEG;
}

void ace_player_handle_key(ace_player_t *p, ace_key_t key) {
    int pan_step = (p->src_w > 0) ? (p->src_w / 10) : 20;
    if (pan_step < 8) pan_step = 8;

    switch (key) {
    case ACE_KEY_OK:
        if (p->ended || (p->duration_ms > 0 && p->pts_ms >= p->duration_ms))
            ace_player_seek_to(p, 0);   /* replay from the start */
        else p->paused = !p->paused;
        break;
    case ACE_KEY_HASH: {
        int next = 0;
        for (int i = 0; i < 5; i++) {
            if (p->view.zoom_q8 == ZOOM_LEVELS[i]) { next = (i + 1) % 5; break; }
        }
        p->view.zoom_q8 = ZOOM_LEVELS[next];
        ace_view_clamp(&p->view, p->src_w, p->src_h);
        break;
    }
    case ACE_KEY_0:
        p->view.zoom_q8 = ACE_ZOOM_1X;
        p->view.pan_x = 0;
        p->view.pan_y = 0;
        break;
    case ACE_KEY_STAR:
        p->view.rotate_90 = !p->view.rotate_90;
        break;
    case ACE_KEY_1: {
        int next = 1;
        for (int i = 0; i < ACE_SPEED_COUNT; i++) {
            if (p->speed_q4 == ace_speed_levels[i]) { next = (i + 1) % ACE_SPEED_COUNT; break; }
        }
        p->speed_q4 = ace_speed_levels[next];
        break;
    }
    case ACE_KEY_2:
        if (p->ab_state == 0) {
            p->ab_a_ms = p->pts_ms;
            p->ab_state = 1;
        } else if (p->ab_state == 1 && p->pts_ms > p->ab_a_ms) {
            p->ab_b_ms = p->pts_ms;
            p->ab_state = 2;
        } else {
            p->ab_state = 0;
        }
        break;
    case ACE_KEY_3:
        p->show_osd = !p->show_osd;
        break;
    case ACE_KEY_LEFT:
        if (p->view.zoom_q8 > ACE_ZOOM_1X) {
            p->view.pan_x = (int16_t)(p->view.pan_x - pan_step);
            ace_view_clamp(&p->view, p->src_w, p->src_h);
        } else {
            player_seek_rel(p, -10000);
        }
        break;
    case ACE_KEY_RIGHT:
        if (p->view.zoom_q8 > ACE_ZOOM_1X) {
            p->view.pan_x = (int16_t)(p->view.pan_x + pan_step);
            ace_view_clamp(&p->view, p->src_w, p->src_h);
        } else {
            player_seek_rel(p, +10000);
        }
        break;
    case ACE_KEY_UP:
        if (p->view.zoom_q8 > ACE_ZOOM_1X) {
            p->view.pan_y = (int16_t)(p->view.pan_y - pan_step);
            ace_view_clamp(&p->view, p->src_w, p->src_h);
        } else if (p->volume < ACE_VOL_MAX) {
            p->volume++;
        }
        break;
    case ACE_KEY_DOWN:
        if (p->view.zoom_q8 > ACE_ZOOM_1X) {
            p->view.pan_y = (int16_t)(p->view.pan_y + pan_step);
            ace_view_clamp(&p->view, p->src_w, p->src_h);
        } else if (p->volume > 0) {
            p->volume--;
        }
        break;
    case ACE_KEY_7:
        player_seek_rel(p, -60000);
        break;
    case ACE_KEY_9:
        player_seek_rel(p, +60000);
        break;
    case ACE_KEY_VOL_UP:
        if (p->volume < ACE_VOL_MAX) p->volume++;
        break;
    case ACE_KEY_VOL_DOWN:
        if (p->volume > 0) p->volume--;
        break;
    default:
        break;
    }
}

/* After the clock moved forward: A-B loop wrap, end of clip. */
static void clock_bounds(ace_player_t *p) {
    if (p->ab_state == 2 && p->pts_ms >= p->ab_b_ms) {
        p->pts_ms = p->ab_a_ms;
        p->clock_frac = 0;
    }
    if (p->duration_ms > 0 && p->pts_ms >= p->duration_ms) {
        p->pts_ms = p->duration_ms;
        p->ended = 1;
        p->paused = 1;
    }
}

/* Select the frame due at the clock; 1 if it is not the one on screen. */
static int pick_frame(ace_player_t *p) {
    p->frame_index = frame_for_ms(p, p->pts_ms);
    if (p->frame_index >= p->frame_count) p->frame_index = p->frame_count - 1;
    return p->frame_index != p->shown_index;
}

int ace_player_advance(ace_player_t *p, uint32_t wall_ms) {
    if (p->frame_count == 0) return 0;
    if (!p->paused && !p->ended) {
        uint32_t acc = wall_ms * p->speed_q4 + p->clock_frac;
        p->pts_ms += acc / 16u;
        p->clock_frac = acc % 16u;
        clock_bounds(p);
    }
    return pick_frame(p);
}

int ace_player_advance_to(ace_player_t *p, uint32_t ms) {
    if (p->frame_count == 0) return 0;
    if (!p->paused && !p->ended && ms > p->pts_ms) {
        p->pts_ms = ms;
        p->clock_frac = 0;
        clock_bounds(p);
    }
    return pick_frame(p);
}

/* Count consecutive card read failures (not bad data or too-small buffers). */
static void io_result(ace_player_t *p, int n) {
    if (n == ACE_PLAYER_ERR_IO) {
        if (p->io_errors < 0xFFu) p->io_errors++;
    } else if (n > 0) {
        p->io_errors = 0;
    }
}

int ace_player_read_frame_at(ace_player_t *p, uint32_t index, uint8_t *dst, uint32_t dst_cap,
                             ace_sample_loc_t *meta) {
    ace_sample_loc_t loc = { 0, 0, 0, 0 };
    int n = -1;
    if (p->fmt == ACE_FMT_MP4) {
        n = mp4_read_sample(&p->mp4, &p->mp4.video, index, dst, dst_cap, &loc);
    } else if (p->fmt == ACE_FMT_AVI) {
        n = avi_read_video_frame(&p->avi, index, dst, dst_cap, &loc);
    }
    if (meta && n != -1) *meta = loc;
    io_result(p, n);
    return n;
}

int ace_player_read_frame(ace_player_t *p, uint8_t *dst, uint32_t dst_cap, ace_sample_loc_t *meta) {
    int n = ace_player_read_frame_at(p, p->frame_index, dst, dst_cap, meta);
    if (n > 0) p->shown_index = p->frame_index;
    return n;
}

int ace_player_peek_frame(ace_player_t *p, uint32_t index, uint8_t *dst, uint32_t len) {
    ace_sample_loc_t loc;
    int n = ace_player_read_frame_at(p, index, dst, len, &loc);
    if (n != -2 || loc.size == 0) return n;
    ace_io_t *io = p->fmt == ACE_FMT_AVI ? &p->avi.io : &p->mp4.io;
    n = io->seek(io->ctx, loc.offset) == 0 && io->read(io->ctx, dst, len) == (int)len
        ? (int)len : ACE_PLAYER_ERR_IO;
    io_result(p, n);
    return n;
}

uint32_t ace_player_ms_to_next(const ace_player_t *p) {
    if (p->paused || p->ended || p->frame_count == 0 || p->speed_q4 == 0) return 0;
    uint32_t next_pts;
    if (p->fmt == ACE_FMT_AVI) {
        next_pts = (uint32_t)(((uint64_t)(p->shown_index + 1) * p->avi.us_per_frame) / 1000ULL);
    } else {
        /* constant-rate approximation from the track average; exact enough for
         * scheduling since advance() recomputes the due frame from the clock */
        uint32_t avg = p->duration_ms / p->frame_count;
        next_pts = (p->shown_index + 1) * avg;
    }
    if (p->shown_index == ACE_NO_FRAME || next_pts <= p->pts_ms) return 0;
    return (next_pts - p->pts_ms) * 16u / p->speed_q4;
}

static void render_osd(const ace_player_t *p, uint16_t *lcd_fb) {
    if (p->show_osd) {
        ace_osd_t osd;
        osd.pts_ms = p->pts_ms;
        osd.duration_ms = p->duration_ms;
        osd.zoom_q8 = p->view.zoom_q8;
        osd.speed_q4 = p->speed_q4;
        osd.volume = (uint8_t)((p->volume * 100u + ACE_VOL_MAX / 2u) / ACE_VOL_MAX); /* OSD shows % */
        osd.paused = p->paused;
        osd.landscape = p->view.rotate_90;
        osd.ab_state = p->ab_state;
        osd.subtitle = srt_find_active(&p->srt, p->pts_ms);
        ace_draw_osd(lcd_fb, &osd);
    }
}

void ace_player_render(const ace_player_t *p, const uint16_t *rgb565_frame, uint16_t *lcd_fb) {
    ace_zoom_blit_rgb565(rgb565_frame, p->src_w, p->src_h, lcd_fb, &p->view);
    render_osd(p, lcd_fb);
}

void ace_player_render_yuv(const ace_player_t *p, const ace_yuv_frame_t *frame, uint16_t *lcd_fb) {
    ace_zoom_blit_yuv420(frame, lcd_fb, &p->view);
    render_osd(p, lcd_fb);
}
