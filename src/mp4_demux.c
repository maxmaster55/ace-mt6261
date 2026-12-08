#include "mp4_demux.h"
#include <string.h>

#define FOURCC(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint64_t rd_be64(const uint8_t *p) {
    return ((uint64_t)rd_be32(p) << 32) | rd_be32(p + 4);
}

static int io_read_at(ace_io_t *io, uint64_t off, void *buf, uint32_t len) {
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

static int read_box_header(ace_io_t *io, uint64_t off, uint64_t limit,
                           uint32_t *type_out, uint64_t *payload_off, uint64_t *box_end) {
    if (off + 8 > limit) return -1;
    uint8_t hdr[16];
    if (io_read_at(io, off, hdr, 8) != 0) return -1;
    uint64_t sz = rd_be32(hdr);
    uint32_t ty = rd_be32(hdr + 4);
    uint64_t hdr_len = 8;
    if (sz == 1) {
        if (off + 16 > limit) return -1;
        if (io_read_at(io, off + 8, hdr + 8, 8) != 0) return -1;
        sz = rd_be64(hdr + 8);
        hdr_len = 16;
    } else if (sz == 0) {
        sz = limit - off;
    }
    /* off + hdr_len <= limit was checked above; compare without adding, so a
     * 64-bit largesize cannot wrap off + sz past zero (that looped forever). */
    if (sz < hdr_len || sz > limit - off) return -1;
    *type_out = ty;
    *payload_off = off + hdr_len;
    *box_end = off + sz;
    return 0;
}

void mp4_init(mp4_demux_t *d, ace_io_t io) {
    memset(d, 0, sizeof(*d));
    d->io = io;
}

static int parse_mdhd(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    uint8_t buf[32];
    if (off + 24 > end) return -1;
    uint32_t to_read = (uint32_t)((end - off) < 32 ? (end - off) : 32);
    if (io_read_at(io, off, buf, to_read) != 0) return -1;
    uint8_t ver = buf[0];
    if (ver == 0 && to_read >= 24) {
        t->timescale = rd_be32(buf + 12);
        t->duration = rd_be32(buf + 16);
        if (t->duration == 0xFFFFFFFFu) t->duration = 0;    /* all ones: unknown */
    } else if (ver == 1 && to_read >= 32) {
        t->timescale = rd_be32(buf + 20);
        t->duration = rd_be64(buf + 24);
        if (t->duration == ~(uint64_t)0) t->duration = 0;
    }
    return 0;
}

static int parse_hdlr(ace_io_t *io, uint64_t off, uint64_t end, uint32_t *handler_type) {
    uint8_t buf[16];
    if (off + 12 > end) return -1;
    if (io_read_at(io, off, buf, 12) != 0) return -1;
    *handler_type = rd_be32(buf + 8);
    return 0;
}

/* MPEG-4 descriptor length: up to 4 bytes, 7 bits each, high bit = more. */
static uint32_t desc_len(const uint8_t **p, const uint8_t *end) {
    uint32_t len = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        uint8_t b = *(*p)++;
        len = (len << 7) | (b & 0x7Fu);
        if (!(b & 0x80u)) break;
    }
    return len;
}

/* objectTypeIndication from an 'esds' payload (ISO 14496-1 ES_Descriptor ->
 * DecoderConfigDescriptor), or 0 if it cannot be found. */
static uint8_t esds_object_type(const uint8_t *p, const uint8_t *end) {
    p += 4;                                     /* version + flags */
    if (p >= end || *p++ != 0x03) return 0;     /* ES_DescrTag */
    desc_len(&p, end);
    if (p + 3 > end) return 0;
    uint8_t flags = p[2];
    p += 3;                                     /* ES_ID, flags */
    if (flags & 0x80u) p += 2;                  /* dependsOn_ES_ID */
    if (flags & 0x40u) { if (p >= end) return 0; p += 1u + *p; } /* URL */
    if (flags & 0x20u) p += 2;                  /* OCR_ES_Id */
    if (p >= end || *p++ != 0x04) return 0;     /* DecoderConfigDescrTag */
    desc_len(&p, end);
    return p < end ? *p : 0;
}

/* ffmpeg's MP4 muxer stores MJPEG as an 'mp4v' sample entry whose esds
 * objectTypeIndication is 0x6C (JPEG). Report such tracks as 'jpeg'. */
static void resolve_mp4v(ace_io_t *io, uint64_t entry_off, uint32_t entry_size, uint64_t end, mp4_track_t *t) {
    uint64_t p = entry_off + 86;                /* VisualSampleEntry fixed part */
    uint64_t stop = entry_off + entry_size;
    if (stop > end) stop = end;
    while (p + 8 <= stop) {
        uint8_t box[8];
        if (io_read_at(io, p, box, 8) != 0) return;
        uint32_t sz = rd_be32(box);
        if (sz < 8 || p + sz > stop) return;
        if (rd_be32(box + 4) == FOURCC('e','s','d','s')) {
            uint8_t es[64];
            uint32_t n = sz - 8 < sizeof es ? sz - 8 : (uint32_t)sizeof es;
            if (io_read_at(io, p + 8, es, n) != 0) return;
            if (esds_object_type(es, es + n) == 0x6C) t->codec_fourcc = FOURCC('j','p','e','g');
            return;
        }
        p += sz;
    }
}

static int parse_stsd(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    uint8_t hdr[8];
    if (off + 8 > end) return -1;
    if (io_read_at(io, off, hdr, 8) != 0) return -1;
    uint32_t count = rd_be32(hdr + 4);
    if (count == 0 || off + 16 > end) return 0;

    uint8_t entry[40];
    uint32_t avail = (uint32_t)((end - (off + 8)) < 40 ? (end - (off + 8)) : 40);
    if (io_read_at(io, off + 8, entry, avail) != 0) return -1;
    t->codec_fourcc = rd_be32(entry + 4);
    if (t->handler_type == FOURCC('v','i','d','e') && avail >= 36) {
        t->width = rd_be16(entry + 32);
        t->height = rd_be16(entry + 34);
        if (t->codec_fourcc == FOURCC('m','p','4','v'))
            resolve_mp4v(io, off + 8, rd_be32(entry), end, t);
    } else if (t->handler_type == FOURCC('s','o','u','n') && avail >= 36) {
        t->channels = rd_be16(entry + 24);
        t->sample_rate = rd_be32(entry + 32) >> 16;
    }
    return 0;
}

/* Sequential reader for a full box's entry table (count from the header,
 * entries of esz bytes), batched so long tables cost few card reads. The
 * box end bounds the walk whatever the header count says. */
typedef struct {
    ace_io_t *io;
    uint64_t pos, end;
    uint32_t left;          /* entries the header still promises */
    uint32_t esz;
    uint32_t have, at;      /* buffered bytes, consumed bytes */
    uint8_t buf[240];       /* a multiple of 8 and 12 */
} tbl_reader_t;

static int tbl_open(tbl_reader_t *r, ace_io_t *io, uint64_t off, uint64_t end, uint32_t esz) {
    uint8_t hdr[8];
    if (off + 8 > end || io_read_at(io, off, hdr, 8) != 0) return -1;
    r->io = io;
    r->pos = off + 8;
    r->end = end;
    r->left = rd_be32(hdr + 4);
    r->esz = esz;
    r->have = r->at = 0;
    return 0;
}

/* Next entry, NULL at the end of the table or on a read error. */
static const uint8_t *tbl_next(tbl_reader_t *r) {
    if (r->left == 0) return NULL;
    if (r->at == r->have) {
        uint64_t avail = (r->end - r->pos) / r->esz;
        uint32_t n = (uint32_t)sizeof(r->buf) / r->esz;
        if (n > r->left) n = r->left;
        if (n > avail) n = (uint32_t)avail;
        if (n == 0 || io_read_at(r->io, r->pos, r->buf, n * r->esz) != 0) return NULL;
        r->pos += (uint64_t)n * r->esz;
        r->have = n * r->esz;
        r->at = 0;
    }
    r->left--;
    r->at += r->esz;
    return r->buf + r->at - r->esz;
}

/* stts, with adjacent runs of the same delta merged (some muxers write one
 * entry per sample). More runs than max_stts: table_overflow. */
static int parse_stts(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    tbl_reader_t r;
    if (tbl_open(&r, io, off, end, 8) != 0) return -1;
    if (!t->stts || t->max_stts == 0) return 0;
    t->stts_count = 0;
    const uint8_t *e;
    while ((e = tbl_next(&r)) != NULL) {
        uint32_t c = rd_be32(e), delta = rd_be32(e + 4);
        if (c == 0) continue;
        mp4_stts_entry_t *last = t->stts_count ? &t->stts[t->stts_count - 1] : NULL;
        if (last && last->sample_delta == delta && last->sample_count <= 0xFFFFFFFFu - c) {
            last->sample_count += c;
            continue;
        }
        if (t->stts_count == t->max_stts) {
            t->table_overflow = 1;
            return 0;
        }
        t->stts[t->stts_count].sample_count = c;
        t->stts[t->stts_count].sample_delta = delta;
        t->stts_count++;
    }
    return 0;
}

/* stsc; an entry repeating the previous samples-per-chunk only continues its
 * run and is dropped. More runs than max_stsc: table_overflow. */
static int parse_stsc(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    tbl_reader_t r;
    if (tbl_open(&r, io, off, end, 12) != 0) return -1;
    if (!t->stsc || t->max_stsc == 0) return 0;
    t->stsc_count = 0;
    const uint8_t *e;
    while ((e = tbl_next(&r)) != NULL) {
        uint32_t spc = rd_be32(e + 4);
        if (t->stsc_count && t->stsc[t->stsc_count - 1].samples_per_chunk == spc) continue;
        if (t->stsc_count == t->max_stsc) {
            t->table_overflow = 1;
            return 0;
        }
        t->stsc[t->stsc_count].first_chunk = rd_be32(e);
        t->stsc[t->stsc_count].samples_per_chunk = spc;
        t->stsc[t->stsc_count].sample_desc_idx = rd_be32(e + 8);
        t->stsc_count++;
    }
    return 0;
}

static int parse_stsz(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    uint8_t hdr[12];
    if (off + 12 > end) return -1;
    if (io_read_at(io, off, hdr, 12) != 0) return -1;
    t->uniform_sample_size = rd_be32(hdr + 4);
    t->sample_count = rd_be32(hdr + 8);
    if (t->uniform_sample_size != 0) return 0;
    if (!t->sample_sizes || t->max_samples == 0) {
        uint64_t avail = (end - (off + 12)) / 4;
        if (t->sample_count > avail) t->sample_count = (uint32_t)avail;
        t->lazy_stsz.file_off = off + 12;
        t->lazy_stsz.count = t->sample_count;
        t->lazy_stsz.esz = 4;
        t->lazy_stsz.n = 0;
        return 0;
    }
    uint32_t n = t->sample_count;
    if (n > t->max_samples) n = t->max_samples;
    t->sample_count = n;
    uint64_t pos = off + 12;
    uint8_t chunk[256];
    uint32_t idx = 0;
    while (idx < n && pos + 4 <= end) {
        uint32_t batch = n - idx;
        if (batch > 64) batch = 64;
        if (pos + batch * 4 > end) batch = (uint32_t)((end - pos) / 4);
        if (io_read_at(io, pos, chunk, batch * 4) != 0) return -1;
        for (uint32_t i = 0; i < batch; i++) {
            t->sample_sizes[idx++] = rd_be32(chunk + i * 4);
        }
        pos += batch * 4;
    }
    return 0;
}

static int parse_stco(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t, int is_co64) {
    uint8_t hdr[8];
    if (off + 8 > end) return -1;
    if (io_read_at(io, off, hdr, 8) != 0) return -1;
    uint32_t count = rd_be32(hdr + 4);
    uint32_t esz = is_co64 ? 8 : 4;
    if (!t->chunk_offsets || t->max_chunks == 0) {
        uint64_t avail = (end - (off + 8)) / esz;
        if (count > avail) count = (uint32_t)avail;
        t->chunk_count = count;
        t->lazy_stco.file_off = off + 8;
        t->lazy_stco.count = count;
        t->lazy_stco.esz = (uint8_t)esz;
        t->lazy_stco.n = 0;
        return 0;
    }
    if (count > t->max_chunks) count = t->max_chunks;
    t->chunk_count = 0;
    uint64_t pos = off + 8;
    uint8_t buf[256];
    while (t->chunk_count < count && pos + esz <= end) {
        uint32_t batch = count - t->chunk_count;
        uint32_t max_b = 256 / esz;
        if (batch > max_b) batch = max_b;
        if (pos + batch * esz > end) batch = (uint32_t)((end - pos) / esz);
        if (io_read_at(io, pos, buf, batch * esz) != 0) return -1;
        for (uint32_t i = 0; i < batch; i++) {
            t->chunk_offsets[t->chunk_count++] = is_co64
                ? rd_be64(buf + i * 8)
                : (uint64_t)rd_be32(buf + i * 4);
        }
        pos += batch * esz;
    }
    return 0;
}

static int parse_stbl(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    uint64_t pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('s','t','s','d')) parse_stsd(io, pay, bend, t);
        else if (ty == FOURCC('s','t','t','s')) parse_stts(io, pay, bend, t);
        else if (ty == FOURCC('s','t','s','c')) parse_stsc(io, pay, bend, t);
        else if (ty == FOURCC('s','t','s','z')) parse_stsz(io, pay, bend, t);
        else if (ty == FOURCC('s','t','c','o')) parse_stco(io, pay, bend, t, 0);
        else if (ty == FOURCC('c','o','6','4')) parse_stco(io, pay, bend, t, 1);
        pos = bend;
    }
    return 0;
}

static int parse_minf(ace_io_t *io, uint64_t off, uint64_t end, mp4_track_t *t) {
    uint64_t pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('s','t','b','l')) parse_stbl(io, pay, bend, t);
        pos = bend;
    }
    return 0;
}

static int parse_mdia(ace_io_t *io, uint64_t off, uint64_t end, mp4_demux_t *d) {
    /* Pass 1: find hdlr first so we know whether to populate video or audio track buffers. */
    uint32_t handler = 0;
    uint64_t pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('h','d','l','r')) parse_hdlr(io, pay, bend, &handler);
        pos = bend;
    }
    mp4_track_t *target = NULL;
    if (handler == FOURCC('v','i','d','e') && !d->video.present) {
        target = &d->video;
    } else if (handler == FOURCC('s','o','u','n') && !d->audio.present) {
        target = &d->audio;
    } else {
        return 0;
    }
    target->present = 1;
    target->handler_type = handler;

    pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('m','d','h','d')) parse_mdhd(io, pay, bend, target);
        else if (ty == FOURCC('m','i','n','f')) parse_minf(io, pay, bend, target);
        pos = bend;
    }
    return 0;
}

static int parse_trak(ace_io_t *io, uint64_t off, uint64_t end, mp4_demux_t *d) {
    uint64_t pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('m','d','i','a')) parse_mdia(io, pay, bend, d);
        pos = bend;
    }
    return 0;
}

static int parse_mvhd(ace_io_t *io, uint64_t off, uint64_t end, mp4_demux_t *d) {
    uint8_t buf[32];
    if (off + 24 > end) return -1;
    uint32_t n = (uint32_t)((end - off) < 32 ? (end - off) : 32);
    if (io_read_at(io, off, buf, n) != 0) return -1;
    if (buf[0] == 0 && n >= 20) {
        d->movie_timescale = rd_be32(buf + 12);
        d->movie_duration = rd_be32(buf + 16);
    } else if (buf[0] == 1 && n >= 32) {
        d->movie_timescale = rd_be32(buf + 20);
        d->movie_duration = (uint32_t)rd_be64(buf + 24);
    }
    return 0;
}

static int parse_moov(ace_io_t *io, uint64_t off, uint64_t end, mp4_demux_t *d) {
    uint64_t pos = off;
    while (pos + 8 <= end) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(io, pos, end, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('m','v','h','d')) parse_mvhd(io, pay, bend, d);
        else if (ty == FOURCC('t','r','a','k')) parse_trak(io, pay, bend, d);
        pos = bend;
    }
    return 0;
}

/* Start of sample `index` in timescale ticks (index == sample_count: the end
 * of the last sample) and its duration (*dur may be NULL). Samples the stts
 * table does not cover continue at its last delta. */
static uint64_t stts_ticks(const mp4_track_t *t, uint32_t index, uint32_t *dur) {
    uint64_t ticks = 0;
    uint32_t rem = index, delta = 0;
    for (uint32_t i = 0; i < t->stts_count; i++) {
        uint32_t c = t->stts[i].sample_count;
        delta = t->stts[i].sample_delta;
        if (rem < c) break;
        ticks += (uint64_t)c * delta;
        rem -= c;
    }
    if (dur) *dur = delta;
    return ticks + (uint64_t)rem * delta;
}

int mp4_open(mp4_demux_t *d) {
    d->file_size = d->io.size(d->io.ctx);
    if (d->file_size < 16) return -1;
    int saw_moov = 0;
    uint64_t pos = 0;
    while (pos + 8 <= d->file_size) {
        uint32_t ty;
        uint64_t pay, bend;
        if (read_box_header(&d->io, pos, d->file_size, &ty, &pay, &bend) != 0) break;
        if (ty == FOURCC('m','o','o','v')) {
            parse_moov(&d->io, pay, bend, d);
            saw_moov = 1;
        }
        pos = bend;
    }
    if (!saw_moov || !(d->video.present || d->audio.present)) return -2;
    if (d->video.present && d->video.table_overflow) return ACE_MP4_ERR_TABLE;
    /* A zero (or short) mdhd duration would leave the clip without an end,
     * seek clamp or progress bar: the samples' own times say how long it is. */
    mp4_track_t *tracks[2] = { &d->video, &d->audio };
    for (int i = 0; i < 2; i++) {
        mp4_track_t *t = tracks[i];
        uint64_t span = stts_ticks(t, t->sample_count, NULL);
        if (t->present && t->duration < span) t->duration = span;
    }
    return 0;
}

/* Entry `idx` of a lazily-read table, refilling the window cache on a miss.
 * -1: no such entry; ACE_MP4_ERR_IO: the read failed. */
static int lazy_get(ace_io_t *io, mp4_lazy_tbl_t *tb, uint32_t idx, uint64_t *out) {
    if (tb->file_off == 0 || idx >= tb->count) return -1;
    if (tb->n == 0 || idx < tb->first || idx >= tb->first + tb->n) {
        uint32_t first = idx - (idx % ACE_MP4_TBL_CACHE);
        uint32_t n = tb->count - first;
        if (n > ACE_MP4_TBL_CACHE) n = ACE_MP4_TBL_CACHE;
        tb->n = 0;
        if (io_read_at(io, tb->file_off + (uint64_t)first * tb->esz, tb->raw, n * tb->esz) != 0)
            return ACE_MP4_ERR_IO;
        tb->first = first;
        tb->n = n;
    }
    const uint8_t *p = tb->raw + (idx - tb->first) * tb->esz;
    *out = tb->esz == 8 ? rd_be64(p) : rd_be32(p);
    return 0;
}

static int sample_size_at(mp4_demux_t *d, mp4_track_t *t, uint32_t idx, uint32_t *out) {
    if (t->uniform_sample_size != 0) { *out = t->uniform_sample_size; return 0; }
    if (idx >= t->sample_count) return -1;
    if (t->sample_sizes) { *out = t->sample_sizes[idx]; return 0; }
    uint64_t v;
    int rc = lazy_get(&d->io, &t->lazy_stsz, idx, &v);
    if (rc == 0) *out = (uint32_t)v;
    return rc;
}

static int chunk_offset_at(mp4_demux_t *d, mp4_track_t *t, uint32_t idx, uint64_t *out) {
    if (idx >= t->chunk_count) return -1;
    if (t->chunk_offsets) { *out = t->chunk_offsets[idx]; return 0; }
    return lazy_get(&d->io, &t->lazy_stco, idx, out);
}

/* *off += the sizes of samples [from, to) (sign -1: -=). Bounded by
 * to <= index < sample_count. */
static int add_sizes(mp4_demux_t *d, mp4_track_t *t, uint32_t from, uint32_t to, int sign, uint64_t *off) {
    for (uint32_t s = from; s < to; s++) {
        uint32_t sz;
        int rc = sample_size_at(d, t, s, &sz);
        if (rc != 0) return rc;
        *off = sign > 0 ? *off + sz : *off - sz;
    }
    return 0;
}

/* File offset of sample `index`, the in_chunk-th sample of chunk `chunk`.
 * Walks from the cursor when it is in the same chunk and nearer than the
 * chunk start (forward, or back by the shorter distance), else from the
 * chunk offset; then moves the cursor here. */
static int sample_offset(mp4_demux_t *d, mp4_track_t *t, uint32_t chunk, uint32_t index,
                         uint32_t in_chunk, uint64_t *out) {
    uint32_t first = index - in_chunk;
    uint64_t off;
    int rc;
    if (t->uniform_sample_size != 0) {
        rc = chunk_offset_at(d, t, chunk, &off);
        if (rc == 0) *out = off + (uint64_t)in_chunk * t->uniform_sample_size;
        return rc;
    }
    if (t->cur_valid && t->cur_chunk == chunk && index >= t->cur_sample) {
        off = t->cur_off;
        rc = add_sizes(d, t, t->cur_sample, index, 1, &off);
    } else if (t->cur_valid && t->cur_chunk == chunk && t->cur_sample - index <= in_chunk) {
        off = t->cur_off;
        rc = add_sizes(d, t, index, t->cur_sample, -1, &off);
    } else {
        rc = chunk_offset_at(d, t, chunk, &off);
        if (rc == 0) rc = add_sizes(d, t, first, index, 1, &off);
    }
    if (rc != 0) return rc;
    t->cur_valid = 1;
    t->cur_chunk = chunk;
    t->cur_sample = index;
    t->cur_off = off;
    *out = off;
    return 0;
}

int mp4_get_sample(mp4_demux_t *d, mp4_track_t *t, uint32_t index, ace_sample_loc_t *out) {
    if (!t->present || index >= t->sample_count || t->chunk_count == 0 || t->stsc_count == 0) {
        return -1;
    }
    /* Map sample index -> (chunk_idx, in_chunk_idx) via stsc */
    uint64_t sample_cursor = 0;
    uint32_t target_chunk = 0;
    uint32_t in_chunk = 0;
    int found = 0;

    for (uint32_t i = 0; i < t->stsc_count; i++) {
        uint32_t first_c = t->stsc[i].first_chunk; /* 1-based */
        uint32_t next_c = (i + 1 < t->stsc_count) ? t->stsc[i + 1].first_chunk : (t->chunk_count + 1);
        if (first_c == 0 || next_c <= first_c) continue;
        uint32_t num_chunks = next_c - first_c;
        uint32_t spc = t->stsc[i].samples_per_chunk;
        if (spc == 0) continue;
        uint64_t span = (uint64_t)num_chunks * spc;
        if ((uint64_t)index < sample_cursor + span) {
            uint64_t rel = index - sample_cursor;
            target_chunk = (first_c - 1) + (uint32_t)(rel / spc);
            in_chunk = (uint32_t)(rel % spc);
            found = 1;
            break;
        }
        sample_cursor += span;
    }
    if (!found || target_chunk >= t->chunk_count) return -2;

    uint64_t off;
    int rc = sample_offset(d, t, target_chunk, index, in_chunk, &off);
    if (rc != 0) return rc == ACE_MP4_ERR_IO ? ACE_MP4_ERR_IO : -2;
    uint32_t size;
    rc = sample_size_at(d, t, index, &size);
    if (rc != 0) return rc == ACE_MP4_ERR_IO ? ACE_MP4_ERR_IO : -2;

    uint32_t dur_ticks;
    uint64_t pts_ticks = stts_ticks(t, index, &dur_ticks);
    uint32_t ts = t->timescale ? t->timescale : 1000;
    out->offset = off;
    out->size = size;
    out->pts_ms = (uint32_t)((pts_ticks * 1000ULL) / ts);
    out->duration_ms = (uint32_t)(((uint64_t)dur_ticks * 1000ULL) / ts);
    return 0;
}

int mp4_read_sample(mp4_demux_t *d, mp4_track_t *t, uint32_t index,
                    uint8_t *dst, uint32_t dst_cap, ace_sample_loc_t *meta) {
    ace_sample_loc_t loc;
    int rc = mp4_get_sample(d, t, index, &loc);
    if (rc != 0) return rc == ACE_MP4_ERR_IO ? ACE_MP4_ERR_IO : -1;
    if (meta) *meta = loc;
    /* outside the file: a bad index, not a card error */
    if (loc.offset > d->file_size || loc.size > d->file_size - loc.offset) return -1;
    if (loc.size == 0 || loc.size > dst_cap) return -2;
    if (io_read_at(&d->io, loc.offset, dst, loc.size) != 0) return ACE_MP4_ERR_IO;
    return (int)loc.size;
}

uint32_t mp4_seek_ms(const mp4_track_t *t, uint32_t target_ms) {
    if (!t->present || t->sample_count == 0) return 0;
    uint32_t ts = t->timescale ? t->timescale : 1000;
    uint64_t target_ticks = ((uint64_t)target_ms * ts) / 1000ULL;
    uint64_t acc = 0, idx = 0;
    uint32_t delta = 0;
    for (uint32_t i = 0; i < t->stts_count && idx < t->sample_count; i++) {
        uint32_t c = t->stts[i].sample_count;
        delta = t->stts[i].sample_delta;
        uint64_t span = (uint64_t)c * delta;
        if (delta > 0 && acc + span > target_ticks) {
            idx += (target_ticks - acc) / delta;
            return idx < t->sample_count ? (uint32_t)idx : (t->sample_count - 1);
        }
        acc += span;
        idx += c;
    }
    /* past the table: the last delta continues (as in stts_ticks) */
    if (delta > 0 && idx < t->sample_count) idx += (target_ticks - acc) / delta;
    return idx < t->sample_count ? (uint32_t)idx : t->sample_count - 1;
}

uint32_t mp4_duration_ms(const mp4_track_t *t) {
    if (!t->present || t->timescale == 0) return 0;
    uint64_t sec = t->duration / t->timescale;
    if (sec >= ACE_MP4_MAX_MS / 1000u) return ACE_MP4_MAX_MS;
    return (uint32_t)(sec * 1000u + (t->duration % t->timescale) * 1000u / t->timescale);
}
