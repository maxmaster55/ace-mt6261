#ifndef ACE_SRT_PARSER_H
#define ACE_SRT_PARSER_H

#include <stdint.h>

#define ACE_SRT_MAX_CUES 256
#define ACE_SRT_MAX_TEXT 96

typedef struct {
    uint32_t start_ms;
    uint32_t end_ms;
    char text[ACE_SRT_MAX_TEXT];
} srt_cue_t;

typedef struct {
    srt_cue_t cues[ACE_SRT_MAX_CUES];
    uint32_t count;
} srt_track_t;

int srt_parse(srt_track_t *track, const char *data, uint32_t len);
const char *srt_find_active(const srt_track_t *track, uint32_t pts_ms);

#endif
