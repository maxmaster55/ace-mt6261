/* vid_seq.c - sequential decoding for inter-coded video (see vid_seq.h). */
#include "vid_seq.h"

void ace_vseq_init(ace_vseq_t *s, const ace_vseq_ops_t *ops) {
    s->ops = ops;
    s->dec_index = ACE_VSEQ_NONE;
    s->nokey_lo = 1;
    s->nokey_hi = 0;
}

static int known_nokey(const ace_vseq_t *s, uint32_t i) {
    return s->nokey_lo <= s->nokey_hi && i >= s->nokey_lo && i <= s->nokey_hi;
}

/* Remember that frames lo..hi are not keyframes. */
static void note_nokey(ace_vseq_t *s, uint32_t lo, uint32_t hi) {
    if (lo > hi) return;
    if (s->nokey_lo > s->nokey_hi || lo > s->nokey_hi + 1u || hi + 1u < s->nokey_lo) {
        s->nokey_lo = lo;
        s->nokey_hi = hi;
        return;
    }
    if (lo < s->nokey_lo) s->nokey_lo = lo;
    if (hi > s->nokey_hi) s->nokey_hi = hi;
}

/* The last keyframe in lo..hi, or ACE_VSEQ_NONE. A frame that cannot be
 * read counts as not a keyframe. */
static uint32_t find_key(ace_vseq_t *s, uint32_t lo, uint32_t hi) {
    uint32_t i = hi, key = ACE_VSEQ_NONE;
    for (;;) {
        if (known_nokey(s, i)) {
            if (s->nokey_lo <= lo) break;
            i = s->nokey_lo - 1u;
            continue;
        }
        if (s->ops->is_key(s->ops->ctx, i) > 0) {
            key = i;
            break;
        }
        if (i <= lo) break;
        i--;
    }
    note_nokey(s, key == ACE_VSEQ_NONE ? lo : key + 1u, hi);
    return key;
}

uint32_t ace_vseq_step(ace_vseq_t *s, uint32_t target) {
    uint32_t dec = s->dec_index, start;
    if (target == ACE_VSEQ_NONE || target == dec) return dec;
    int forward = dec != ACE_VSEQ_NONE && target > dec;
    if (forward && target - dec <= ACE_VSEQ_MAX_DECODES) {
        start = dec + 1u;
    } else {
        uint32_t lo = forward ? dec + 1u : (target > ACE_VSEQ_KEY_SCAN ? target - ACE_VSEQ_KEY_SCAN : 0u);
        uint32_t key = find_key(s, lo, target);
        start = key != ACE_VSEQ_NONE ? key : (forward ? dec + 1u : target);
    }
    uint32_t end = target - start >= ACE_VSEQ_MAX_DECODES ? start + ACE_VSEQ_MAX_DECODES - 1u : target;
    for (uint32_t i = start; i <= end; i++) {
        s->ops->decode(s->ops->ctx, i);   /* a failed picture is skipped: the old one stays */
        s->dec_index = i;
    }
    return s->dec_index;
}
