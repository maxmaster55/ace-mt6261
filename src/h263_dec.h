#ifndef ACE_H263_DEC_H
#define ACE_H263_DEC_H

/* Clean-room H.263 baseline video decoder (ITU-T H.263 without optional
 * annexes, the format 3GP camera phones record), written from the
 * specification for this player. Output is YUV 4:2:0 in the decoder's own
 * frame buffers.
 *
 * Supported: sub-QCIF, QCIF and CIF pictures, I and P pictures, GOB headers,
 * stuffing, CPM (sub-bitstream indicators are parsed and ignored).
 * Refused (h263_peek/h263_dec_decode return H263_ERR_UNSUPPORTED, so the
 * stock player can take the file): PLUSPTYPE (H.263v2), Annex D/E/F/G
 * (unrestricted MVs, arithmetic coding, advanced prediction, PB frames), and
 * pictures larger than CIF.
 *
 * Portable: no OS calls, no allocation; the caller provides one memory block
 * of h263_dec_mem_size() bytes. */

#include <stdint.h>
#include "zoom_blit.h"   /* ace_yuv_frame_t */

#define H263_MAX_W 352
#define H263_MAX_H 288

#define H263_OK              0
#define H263_ERR_SYNTAX     -1   /* not an H.263 picture / corrupt start */
#define H263_ERR_UNSUPPORTED -2  /* valid H.263 using an option we do not decode */
#define H263_ERR_SIZE       -3   /* picture size differs from the decoder's */
#define H263_ERR_DATA       -4   /* corrupt macroblock data (rest concealed) */

typedef struct {
    uint16_t width;
    uint16_t height;
    uint8_t intra;      /* 1 = I picture (decodable without a reference) */
} h263_pic_info_t;

typedef struct h263_dec h263_dec_t;

/* Parse the picture header only. Returns H263_OK or an error code above. */
int h263_peek(const uint8_t *buf, uint32_t len, h263_pic_info_t *info);

/* Bytes of the memory block a decoder for w x h pictures needs (0 if the
 * size is not a supported H.263 picture size). */
uint32_t h263_dec_mem_size(uint16_t w, uint16_t h);

/* Initialise a decoder in `mem` (4-byte aligned, h263_dec_mem_size bytes).
 * Both frames start mid-gray, so a P picture decoded without its I picture
 * shows gray where nothing has been coded yet. Returns NULL on bad args. */
h263_dec_t *h263_dec_init(void *mem, uint32_t mem_size, uint16_t w, uint16_t h);

/* Decode one picture. On H263_OK or H263_ERR_DATA the new picture is
 * available through h263_dec_frame() (corrupt macroblocks are copied from
 * the previous picture). On other errors the previous picture is kept. */
int h263_dec_decode(h263_dec_t *d, const uint8_t *buf, uint32_t len);

/* The most recently decoded picture (pixel aspect 12:11, as every H.263
 * picture format). */
void h263_dec_frame(const h263_dec_t *d, ace_yuv_frame_t *out);

#endif
