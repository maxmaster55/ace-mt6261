#ifndef ACE_MP4_DEMUX_H
#define ACE_MP4_DEMUX_H

#include <stdint.h>
#include <stddef.h>

/* Stream abstraction so demuxer runs identically on MT6261 FS_Read/FS_Seek and host FILE*. */
typedef struct {
    void *ctx;
    int (*read)(void *ctx, void *buf, uint32_t len);       /* returns bytes read, <=0 on EOF/err */
    int (*seek)(void *ctx, uint64_t offset);               /* returns 0 on success */
    uint64_t (*size)(void *ctx);                           /* total file size in bytes */
} ace_io_t;

/* Capacity of the stsc / stts tables the player allocates (the one source of
 * truth for main_ace_os.c and the tests). stsz/stco stay on the card (lazy
 * tables below), so these are the only per-clip index tables in RAM:
 * 512 x 12 + 1024 x 8 = 14 KiB. A video track whose table does not fit
 * (stts after merging equal-delta runs) fails mp4_open() with
 * ACE_MP4_ERR_TABLE, so the clip goes to the stock player instead of playing
 * with a truncated index. */
#define ACE_MP4_MAX_STSC      512
#define ACE_MP4_MAX_STTS     1024

/* Error codes */
#define ACE_MP4_ERR_TABLE   (-4)    /* mp4_open: video stsc/stts larger than its table */
#define ACE_MP4_ERR_IO      (-3)    /* mp4_get_sample / mp4_read_sample: read failed */

typedef struct {
    uint32_t first_chunk;      /* 1-based */
    uint32_t samples_per_chunk;
    uint32_t sample_desc_idx;
} mp4_stsc_entry_t;

typedef struct {
    uint32_t sample_count;
    uint32_t sample_delta;
} mp4_stts_entry_t;

/* Entry table read on demand from the file (stsz / stco / co64) through a small
 * window cache, so the index of an hour-long clip does not need RAM. Used when
 * the caller does not provide sample_sizes / chunk_offsets arrays. */
#define ACE_MP4_TBL_CACHE 64
typedef struct {
    uint64_t file_off;   /* offset of entry 0; 0 = table absent */
    uint32_t count;      /* number of entries */
    uint8_t esz;         /* entry size: 4 or 8 */
    uint32_t first;      /* first cached entry index */
    uint32_t n;          /* cached entries (0 = empty) */
    uint8_t raw[ACE_MP4_TBL_CACHE * 8];
} mp4_lazy_tbl_t;

typedef struct {
    int present;
    uint32_t handler_type;     /* 'vide' or 'soun' */
    uint32_t codec_fourcc;     /* 'mjpa', 'jpeg', 'mp4v', 'mp4a', '.mp3', 'sowt', etc. */
    uint32_t timescale;
    uint64_t duration;         /* in timescale units: mdhd, or the stts span when
                                  mdhd is zero or shorter (see mp4_open) */
    uint16_t width;
    uint16_t height;
    uint16_t channels;
    uint32_t sample_rate;

    uint32_t sample_count;
    uint32_t uniform_sample_size;
    uint32_t *sample_sizes;    /* caller-provided or statically backed array */
    uint32_t max_samples;

    uint32_t chunk_count;
    uint64_t *chunk_offsets;
    uint32_t max_chunks;

    uint32_t stsc_count;
    mp4_stsc_entry_t *stsc;
    uint32_t max_stsc;

    uint32_t stts_count;
    mp4_stts_entry_t *stts;
    uint32_t max_stts;

    uint8_t table_overflow;    /* stsc/stts had more entries than max_stsc/max_stts */

    /* Offset cursor: file offset of sample cur_sample, which lies in chunk
     * cur_chunk. mp4_get_sample() walks from it, so sequential access costs
     * O(1) per sample even when every sample sits in one chunk (ffmpeg's
     * layout); a seek or a chunk change rebuilds it from the chunk offset.
     * cur_valid == 0: no cursor. */
    uint8_t cur_valid;
    uint32_t cur_chunk;
    uint32_t cur_sample;
    uint64_t cur_off;

    mp4_lazy_tbl_t lazy_stsz;  /* used when sample_sizes == NULL */
    mp4_lazy_tbl_t lazy_stco;  /* used when chunk_offsets == NULL */
} mp4_track_t;

typedef struct {
    ace_io_t io;
    uint64_t file_size;
    uint32_t movie_timescale;
    uint32_t movie_duration;
    mp4_track_t video;
    mp4_track_t audio;
} mp4_demux_t;

typedef struct {
    uint64_t offset;
    uint32_t size;
    uint32_t pts_ms;
    uint32_t duration_ms;
} ace_sample_loc_t;

/* Initialize track buffers before calling mp4_open(). */
void mp4_init(mp4_demux_t *d, ace_io_t io);

/* Parse ftyp/moov/trak/stbl atoms. Returns 0 on success, <0 on error
 * (ACE_MP4_ERR_TABLE: the video track's stsc/stts did not fit). */
int mp4_open(mp4_demux_t *d);

/* Locate sample `index` (0-based) in track. Returns 0 on success, <0 if out
 * of range or the index is inconsistent, ACE_MP4_ERR_IO if reading the index
 * from the card failed.
 * Not const: lazily-read index tables refill their cache through d->io. */
int mp4_get_sample(mp4_demux_t *d, mp4_track_t *t, uint32_t index, ace_sample_loc_t *out);

/* Read sample bytes into `dst` (up to `dst_cap`). Returns bytes read or <0
 * (-1: no such sample or it lies outside the file; -2: empty or larger than
 * dst_cap, meta is still filled;
 * ACE_MP4_ERR_IO: a read failed, meta is filled only if the index was read). */
int mp4_read_sample(mp4_demux_t *d, mp4_track_t *t, uint32_t index,
                    uint8_t *dst, uint32_t dst_cap, ace_sample_loc_t *meta);

/* Find sample index closest to `target_ms`. */
uint32_t mp4_seek_ms(const mp4_track_t *t, uint32_t target_ms);

/* Total duration of track in milliseconds, at most ACE_MP4_MAX_MS. */
#define ACE_MP4_MAX_MS 0x7FFFFFFFu
uint32_t mp4_duration_ms(const mp4_track_t *t);

#endif
