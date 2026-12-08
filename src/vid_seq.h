#ifndef ACE_VID_SEQ_H
#define ACE_VID_SEQ_H

/* vid_seq - keeps an inter-coded video decoder (H.263: I and P pictures) in
 * step with the player's frame clock.
 *
 * MJPEG frames decode on their own, so the player simply decodes whatever
 * frame is due. A P picture only decodes on top of the picture before it,
 * so here every frame from the last keyframe on is decoded in order:
 *   - due frame a few frames ahead: decode the ones in between (at most
 *     ACE_VSEQ_MAX_DECODES per call, the rest on the following ticks);
 *   - further ahead, or behind (seek): restart at the last keyframe at or
 *     before the due frame (found by peeking picture headers, cached), so a
 *     seek or a decoder that falls behind costs at most one GOP of decoding;
 *   - no keyframe within ACE_VSEQ_KEY_SCAN frames before a backward target:
 *     decode on top of the current picture (artefacts until the next I).
 * The frame shown is the newest one decoded, which may trail the clock by a
 * few frames while catching up. Portable; host-tested with fake ops. */

#include <stdint.h>

#define ACE_VSEQ_NONE        0xFFFFFFFFu
#define ACE_VSEQ_MAX_DECODES 4u      /* pictures decoded per call (one timer tick) */
#define ACE_VSEQ_KEY_SCAN    300u    /* frames searched back for a keyframe (20 s at 15 fps) */

typedef struct {
    void *ctx;
    /* 1 if frame `index` is a keyframe, 0 if not, <0 if it cannot be read. */
    int (*is_key)(void *ctx, uint32_t index);
    /* Decode frame `index` into the decoder. 0 = the decoder now shows that
     * frame (possibly with concealed errors), <0 = it could not. */
    int (*decode)(void *ctx, uint32_t index);
} ace_vseq_ops_t;

typedef struct {
    const ace_vseq_ops_t *ops;
    uint32_t dec_index;      /* frame the decoder holds, ACE_VSEQ_NONE if none */
    uint32_t nokey_lo;       /* frames nokey_lo..nokey_hi are known not to be */
    uint32_t nokey_hi;       /* keyframes (empty when lo > hi) */
} ace_vseq_t;

void ace_vseq_init(ace_vseq_t *s, const ace_vseq_ops_t *ops);

/* Decode toward frame `target`. Returns the frame the decoder now holds
 * (== target unless still catching up), or ACE_VSEQ_NONE if none. */
uint32_t ace_vseq_step(ace_vseq_t *s, uint32_t target);

#endif
