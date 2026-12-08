#include "srt_parser.h"
#include <string.h>

static int parse_2digits(const char *p) {
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -1;
    return (p[0] - '0') * 10 + (p[1] - '0');
}

static int parse_3digits(const char *p) {
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9' || p[2] < '0' || p[2] > '9') return -1;
    return (p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0');
}

static int parse_ts(const char *p, uint32_t *out_ms) {
    /* HH:MM:SS,mmm */
    int hh = parse_2digits(p);
    int mm = parse_2digits(p + 3);
    int ss = parse_2digits(p + 6);
    int ms = parse_3digits(p + 9);
    if (hh < 0 || mm < 0 || ss < 0 || ms < 0) return -1;
    if (p[2] != ':' || p[5] != ':' || (p[8] != ',' && p[8] != '.')) return -1;
    *out_ms = ((uint32_t)hh * 3600U + (uint32_t)mm * 60U + (uint32_t)ss) * 1000U + (uint32_t)ms;
    return 0;
}

/* Next line [*ls, *le) from pos; "\r\n", "\n" and a lone "\r" all end a
 * line. Returns the position after the line break. */
static uint32_t next_line(const char *data, uint32_t len, uint32_t pos, uint32_t *ls, uint32_t *le) {
    *ls = pos;
    while (pos < len && data[pos] != '\n' && data[pos] != '\r') pos++;
    *le = pos;
    if (pos < len && data[pos] == '\r') pos++;
    if (pos < len && data[pos] == '\n' && (pos == *le || data[pos - 1] == '\r')) pos++;
    return pos;
}

/* "HH:MM:SS,mmm --> HH:MM:SS,mmm" (trailing spaces or position text after
 * the second time are allowed). 0 and the times, or -1. */
static int parse_timing(const char *data, uint32_t ls, uint32_t le, uint32_t *start_ms, uint32_t *end_ms) {
    while (le > ls && data[le - 1] == ' ') le--;
    if (le - ls < 29) return -1;
    const char *arrow = NULL;
    for (uint32_t i = ls; i + 3 <= le; i++) {
        if (data[i] == '-' && data[i + 1] == '-' && data[i + 2] == '>') {
            arrow = data + i;
            break;
        }
    }
    if (!arrow) return -1;
    const char *s2 = arrow + 3;
    while (s2 < data + le && *s2 == ' ') s2++;
    if (s2 + 12 > data + le) return -1;
    return parse_ts(data + ls, start_ms) == 0 && parse_ts(s2, end_ms) == 0 ? 0 : -1;
}

static int all_digits(const char *data, uint32_t ls, uint32_t le) {
    if (ls == le) return 0;
    for (uint32_t i = ls; i < le; i++)
        if (data[i] < '0' || data[i] > '9') return 0;
    return 1;
}

int srt_parse(srt_track_t *track, const char *data, uint32_t len) {
    track->count = 0;
    uint32_t pos = 0;
    /* Skip UTF-8 BOM if present */
    if (len >= 3 && (uint8_t)data[0] == 0xEF && (uint8_t)data[1] == 0xBB && (uint8_t)data[2] == 0xBF) {
        pos = 3;
    }
    while (pos < len && track->count < ACE_SRT_MAX_CUES) {
        /* Find the next timing line ("... --> ...") */
        uint32_t line_start, line_end, start_ms, end_ms;
        pos = next_line(data, len, pos, &line_start, &line_end);
        if (parse_timing(data, line_start, line_end, &start_ms, &end_ms) != 0) continue;

        srt_cue_t *cue = &track->cues[track->count];
        cue->start_ms = start_ms;
        cue->end_ms = end_ms;
        uint32_t out_i = 0;
        uint32_t cut = 0;           /* text length before the last line (and its separator) */
        int last_digits = 0;        /* the last line was only digits (a cue number) */

        /* Collect text lines until a blank line, or until the next cue's
         * timing line when the blank line is missing (that line is then
         * parsed again by the outer loop, and a cue number just before it
         * is not text). */
        while (pos < len) {
            uint32_t ts, te;
            uint32_t next = next_line(data, len, pos, &ts, &te);
            uint32_t t0, t1;
            if (te == ts) { pos = next; break; } /* blank line ends cue */
            if (parse_timing(data, ts, te, &t0, &t1) == 0) {
                if (last_digits) out_i = cut;
                break;
            }
            pos = next;
            cut = out_i;
            if (out_i > 0 && out_i + 1 < ACE_SRT_MAX_TEXT) {
                cue->text[out_i++] = ' ';
            }
            last_digits = all_digits(data, ts, te);
            for (uint32_t i = ts; i < te && out_i + 1 < ACE_SRT_MAX_TEXT; i++) {
                /* override tags such as {\an8} (position) are not text */
                if (data[i] == '{' && i + 1 < te && data[i + 1] == '\\') {
                    uint32_t k = i + 2;
                    while (k < te && data[k] != '}') k++;
                    if (k < te) { i = k; continue; }
                }
                cue->text[out_i++] = data[i];
            }
        }
        cue->text[out_i] = '\0';
        if (out_i > 0) track->count++;
    }
    return (int)track->count;
}

const char *srt_find_active(const srt_track_t *track, uint32_t pts_ms) {
    for (uint32_t i = 0; i < track->count; i++) {
        if (pts_ms >= track->cues[i].start_ms && pts_ms <= track->cues[i].end_ms) {
            return track->cues[i].text;
        }
    }
    return NULL;
}
