#ifndef ACE_AVI_DEMUX_H
#define ACE_AVI_DEMUX_H

#include "mp4_demux.h"

typedef struct {
    uint32_t offset;   /* file offset of the chunk payload */
    uint32_t size;
} avi_frame_t;

typedef struct {
    ace_io_t io;
    uint64_t file_size;
    uint32_t width;
    uint32_t height;
    uint32_t us_per_frame;
    uint32_t total_frames;     /* avih dwTotalFrames (hint for sizing video_frames) */
    uint32_t video_fourcc;     /* strf biCompression of the first 'vids' stream, as read
                                  little-endian ('MJPG' == 0x47504A4D); 0 if unknown */
    uint32_t video_handler;    /* strh fccHandler of that stream (little-endian) */
    uint32_t video_stream;     /* stream number of that stream (the NN in "NNdc") */
    uint64_t movi_data_off;    /* file offset of the 'movi' fourcc (idx1 base) */
    uint32_t idx1_entries;     /* entries in idx1 (video + audio), 0 if none; set by avi_probe */

    avi_frame_t *video_frames;
    uint32_t max_video_frames;
    uint32_t video_count;

    avi_frame_t *audio_chunks;
    uint32_t max_audio_chunks;
    uint32_t audio_count;
} avi_demux_t;

#define ACE_FOURCC_LE(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

void avi_init(avi_demux_t *a, ace_io_t io);

/* Parse headers only (avih, first video stream's strh/strf). No index. */
int avi_probe(avi_demux_t *a);

/* Parse headers and build the frame index: from idx1 when present (one
 * sequential read), otherwise by walking the movi list. */
int avi_open(avi_demux_t *a);

/* Video index entries to allocate for avi_open(), at most `cap` (what the
 * caller can afford), at least 1: idx1's entry count when the file has one
 * (an upper bound, it also lists audio), else dwTotalFrames plus slack (it
 * is only a hint), else `cap` (no count at all: the movi walk fills what
 * fits). Call after avi_probe(). */
uint32_t avi_index_capacity(const avi_demux_t *a, uint32_t cap);

/* Read video frame `index`. Returns its size, -1 (no such frame, or the
 * index points outside the file), -2 (larger than cap; meta is filled) or
 * -3 (the read failed: card error). */
int avi_read_video_frame(avi_demux_t *a, uint32_t index, uint8_t *dst, uint32_t cap, ace_sample_loc_t *meta);
uint32_t avi_seek_ms(const avi_demux_t *a, uint32_t target_ms);
uint32_t avi_duration_ms(const avi_demux_t *a);

/* 1 if the video codec is Motion-JPEG (MJPG/mjpg/AVRn/... handler or compression). */
int avi_is_mjpeg(const avi_demux_t *a);

#endif
