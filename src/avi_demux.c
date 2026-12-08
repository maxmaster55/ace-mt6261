#include "avi_demux.h"
#include <string.h>

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int read_at(ace_io_t *io, uint64_t off, void *buf, uint32_t len) {
    if (io->seek(io->ctx, off) != 0) return -1;
    uint8_t *p = (uint8_t *)buf;
    uint32_t got = 0;
    while (got < len) {
        int r = io->read(io->ctx, p + got, len - got);
        if (r <= 0) return -1;
        got += (uint32_t)r;
    }
    return 0;
}

void avi_init(avi_demux_t *a, ace_io_t io) {
    memset(a, 0, sizeof(*a));
    a->io = io;
}

/* Two ASCII digits -> stream number, or -1. */
static int stream_no(const uint8_t *ckid) {
    if (ckid[0] < '0' || ckid[0] > '9' || ckid[1] < '0' || ckid[1] > '9') return -1;
    return (ckid[0] - '0') * 10 + (ckid[1] - '0');
}

static int is_video_ck(const avi_demux_t *a, const uint8_t *ckid) {
    return stream_no(ckid) == (int)a->video_stream &&
           ((ckid[2] == 'd' && ckid[3] == 'c') || (ckid[2] == 'd' && ckid[3] == 'b'));
}

static int is_audio_ck(const uint8_t *ckid) {
    return stream_no(ckid) >= 0 && ckid[2] == 'w' && ckid[3] == 'b';
}

static void add_chunk(avi_demux_t *a, const uint8_t *ckid, uint64_t data_off, uint32_t size) {
    if (data_off > 0xFFFFFFFFu) return; /* AVI 1.0 offsets are 32-bit */
    if (is_video_ck(a, ckid)) {
        if (a->video_frames && a->video_count < a->max_video_frames) {
            a->video_frames[a->video_count].offset = (uint32_t)data_off;
            a->video_frames[a->video_count].size = size;
            a->video_count++;
        }
    } else if (is_audio_ck(ckid)) {
        if (a->audio_chunks && a->audio_count < a->max_audio_chunks) {
            a->audio_chunks[a->audio_count].offset = (uint32_t)data_off;
            a->audio_chunks[a->audio_count].size = size;
            a->audio_count++;
        }
    }
}

/* hdrl: avih + strl lists; remembers the first 'vids' stream. */
static void parse_hdrl(avi_demux_t *a, uint64_t sub, uint64_t end) {
    uint32_t strl_index = 0;
    int have_video = 0;
    while (sub + 8 <= end) {
        uint8_t sh[12];
        if (read_at(&a->io, sub, sh, 8) != 0) break;
        uint32_t ssz = rd_le32(sh + 4);
        uint64_t snext = sub + 8 + ssz + (ssz & 1);
        if (snext > end) snext = end;
        if (memcmp(sh, "avih", 4) == 0 && ssz >= 40) {
            uint8_t avih[40];
            if (read_at(&a->io, sub + 8, avih, 40) == 0) {
                a->us_per_frame = rd_le32(avih + 0);
                a->total_frames = rd_le32(avih + 16);
                a->width = rd_le32(avih + 32);
                a->height = rd_le32(avih + 36);
            }
        } else if (memcmp(sh, "LIST", 4) == 0 && ssz >= 4 &&
                   read_at(&a->io, sub + 8, sh + 8, 4) == 0 && memcmp(sh + 8, "strl", 4) == 0) {
            uint64_t p = sub + 12;
            int is_vids = 0;
            while (p + 8 <= snext) {
                uint8_t ch[8];
                if (read_at(&a->io, p, ch, 8) != 0) break;
                uint32_t csz = rd_le32(ch + 4);
                if (memcmp(ch, "strh", 4) == 0 && csz >= 8) {
                    uint8_t strh[8];
                    if (read_at(&a->io, p + 8, strh, 8) == 0 && memcmp(strh, "vids", 4) == 0 && !have_video) {
                        is_vids = 1;
                        have_video = 1;
                        a->video_handler = rd_le32(strh + 4);
                        a->video_stream = strl_index;
                    }
                } else if (memcmp(ch, "strf", 4) == 0 && is_vids && csz >= 20) {
                    uint8_t bih[20];
                    if (read_at(&a->io, p + 8, bih, 20) == 0) {
                        a->video_fourcc = rd_le32(bih + 16);
                        if (!a->width) a->width = rd_le32(bih + 4);
                        if (!a->height) a->height = rd_le32(bih + 8);
                    }
                }
                p += 8 + csz + (csz & 1);
            }
            strl_index++;
        }
        sub = snext;
    }
}

/* Walk top-level chunks; reports movi and idx1 locations. */
static int scan_top(avi_demux_t *a, uint64_t *movi_pos, uint64_t *movi_end,
                    uint64_t *idx1_pos, uint32_t *idx1_size) {
    uint8_t hdr[12];
    if (read_at(&a->io, 0, hdr, 12) != 0) return -1;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "AVI ", 4) != 0) return -2;
    *movi_pos = *movi_end = *idx1_pos = 0;
    *idx1_size = 0;
    uint64_t pos = 12;
    while (pos + 8 <= a->file_size) {
        uint8_t ch[12];
        if (read_at(&a->io, pos, ch, 8) != 0) break;
        uint32_t csize = rd_le32(ch + 4);
        uint64_t next = pos + 8 + csize + (csize & 1);
        if (next > a->file_size) next = a->file_size;
        if (memcmp(ch, "LIST", 4) == 0 && pos + 12 <= a->file_size &&
            read_at(&a->io, pos + 8, ch + 8, 4) == 0) {
            if (memcmp(ch + 8, "hdrl", 4) == 0) {
                parse_hdrl(a, pos + 12, next);
            } else if (memcmp(ch + 8, "movi", 4) == 0 && *movi_pos == 0) {
                *movi_pos = pos + 8;
                *movi_end = next;
            }
        } else if (memcmp(ch, "idx1", 4) == 0) {
            *idx1_pos = pos + 8;
            *idx1_size = (uint32_t)(next - (pos + 8));
        }
        pos = next;
    }
    if (a->us_per_frame == 0) a->us_per_frame = 40000; /* default 25fps */
    return 0;
}

int avi_probe(avi_demux_t *a) {
    a->file_size = a->io.size(a->io.ctx);
    if (a->file_size < 64) return -1;
    uint64_t mp, me, ip;
    uint32_t is;
    int rc = scan_top(a, &mp, &me, &ip, &is);
    if (rc != 0) return rc;
    a->movi_data_off = mp;
    a->idx1_entries = ip ? is / 16u : 0;
    return mp ? 0 : -3;
}

#define AVI_INDEX_SLACK 64u

uint32_t avi_index_capacity(const avi_demux_t *a, uint32_t cap) {
    uint32_t n = cap ? cap : 1;
    if (a->idx1_entries != 0 && a->idx1_entries < n)
        n = a->idx1_entries;
    else if (a->idx1_entries == 0 && a->total_frames != 0 && n > AVI_INDEX_SLACK &&
             a->total_frames < n - AVI_INDEX_SLACK)
        n = a->total_frames + AVI_INDEX_SLACK;      /* < cap: cannot wrap */
    return n;
}

static int load_idx1(avi_demux_t *a, uint64_t idx1_pos, uint32_t idx1_size) {
    uint8_t buf[512]; /* 32 entries per read */
    uint32_t n = idx1_size / 16;
    int base_known = 0;
    uint64_t base = 0;
    for (uint32_t i = 0; i < n;) {
        uint32_t batch = n - i;
        if (batch > sizeof(buf) / 16) batch = sizeof(buf) / 16;
        if (read_at(&a->io, idx1_pos + (uint64_t)i * 16, buf, batch * 16) != 0) return -1;
        for (uint32_t k = 0; k < batch; k++) {
            const uint8_t *e = buf + k * 16;
            uint32_t off = rd_le32(e + 8), size = rd_le32(e + 12);
            if (!base_known && (is_video_ck(a, e) || is_audio_ck(e))) {
                /* idx1 offsets are normally relative to the 'movi' fourcc, but
                 * some muxers write absolute file offsets: check which one
                 * lands on a chunk header carrying this ckid. */
                uint8_t probe[4];
                if (read_at(&a->io, a->movi_data_off + off, probe, 4) == 0 && memcmp(probe, e, 4) == 0) {
                    base = a->movi_data_off;
                } else if (read_at(&a->io, off, probe, 4) == 0 && memcmp(probe, e, 4) == 0) {
                    base = 0;
                } else {
                    return -2;
                }
                base_known = 1;
            }
            if (base_known) add_chunk(a, e, base + off + 8, size);
        }
        i += batch;
    }
    return 0;
}

static void scan_movi(avi_demux_t *a, uint64_t sub, uint64_t end) {
    while (sub + 8 <= end) {
        uint8_t sh[12];
        if (read_at(&a->io, sub, sh, 8) != 0) break;
        uint32_t ssz = rd_le32(sh + 4);
        if (memcmp(sh, "LIST", 4) == 0) { /* 'rec ' groups: descend */
            sub += 12;
            continue;
        }
        add_chunk(a, sh, sub + 8, ssz);
        sub += 8 + ssz + (ssz & 1);
    }
}

int avi_open(avi_demux_t *a) {
    a->file_size = a->io.size(a->io.ctx);
    if (a->file_size < 64) return -1;
    uint64_t movi_pos, movi_end, idx1_pos;
    uint32_t idx1_size;
    int rc = scan_top(a, &movi_pos, &movi_end, &idx1_pos, &idx1_size);
    if (rc != 0) return rc;
    if (movi_pos == 0) return -3;
    a->movi_data_off = movi_pos;
    a->video_count = a->audio_count = 0;
    if (idx1_pos == 0 || load_idx1(a, idx1_pos, idx1_size) != 0 || a->video_count == 0) {
        a->video_count = a->audio_count = 0;
        scan_movi(a, movi_pos + 4, movi_end);
    }
    return a->video_count > 0 ? 0 : -3;
}

int avi_read_video_frame(avi_demux_t *a, uint32_t index, uint8_t *dst, uint32_t cap, ace_sample_loc_t *meta) {
    if (index >= a->video_count) return -1;
    avi_frame_t f = a->video_frames[index];
    if (meta) {
        meta->offset = f.offset;
        meta->size = f.size;
        meta->pts_ms = (uint32_t)(((uint64_t)index * a->us_per_frame) / 1000ULL);
        meta->duration_ms = a->us_per_frame / 1000U;
    }
    if (f.offset > a->file_size || f.size > a->file_size - f.offset) return -1;
    if (f.size == 0 || f.size > cap) return -2;
    if (read_at(&a->io, f.offset, dst, f.size) != 0) return -3;
    return (int)f.size;
}

uint32_t avi_seek_ms(const avi_demux_t *a, uint32_t target_ms) {
    if (a->video_count == 0 || a->us_per_frame == 0) return 0;
    uint32_t idx = (uint32_t)(((uint64_t)target_ms * 1000ULL) / a->us_per_frame);
    return idx < a->video_count ? idx : (a->video_count - 1);
}

uint32_t avi_duration_ms(const avi_demux_t *a) {
    return (uint32_t)(((uint64_t)a->video_count * a->us_per_frame) / 1000ULL);
}

static uint32_t upper4(uint32_t f) {
    uint32_t r = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t c = (uint8_t)(f >> (8 * i));
        if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 32);
        r |= (uint32_t)c << (8 * i);
    }
    return r;
}

int avi_is_mjpeg(const avi_demux_t *a) {
    static const uint32_t MJPEG_TAGS[] = {
        ACE_FOURCC_LE('M','J','P','G'), ACE_FOURCC_LE('J','P','E','G'),
        ACE_FOURCC_LE('A','V','R','N'), ACE_FOURCC_LE('A','V','D','J'),
        ACE_FOURCC_LE('A','V','I','1'), ACE_FOURCC_LE('D','M','B','1'),
    };
    uint32_t c = upper4(a->video_fourcc), h = upper4(a->video_handler);
    for (unsigned i = 0; i < sizeof(MJPEG_TAGS) / sizeof(MJPEG_TAGS[0]); i++) {
        if (c == MJPEG_TAGS[i] || h == MJPEG_TAGS[i]) return 1;
    }
    return 0;
}
