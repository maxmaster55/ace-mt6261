#ifndef ACE_JPEG_H
#define ACE_JPEG_H

/* Software (TJpgDec) baseline JPEG -> RGB565 decoder for MJPEG video frames.
 *
 * Portable: no OS calls, no allocation. The caller supplies the work pool
 * (ACE_JPEG_POOL_SIZE bytes, heap-allocated on the phone) and the output
 * buffer. Frames without a DHT segment (AVI "MJPG" as written by many
 * hardware encoders) are decoded with the standard JPEG Annex K tables,
 * which is what the MJPEG/AVI1 convention mandates. */

#include <stdint.h>

/* TJpgDec work pool: 1 KB stream buffer + Huffman/quant tables + 10 KB of
 * fast-decode LUTs (JD_FASTDECODE=2) + MCU/IDCT buffers. 16 KB leaves margin
 * for 4:2:0 / 4:2:2 / 4:4:4 sampling with two Huffman table sets. */
#define ACE_JPEG_POOL_SIZE (16u * 1024u)

typedef struct {
    uint16_t width;   /* full-resolution image size from SOF */
    uint16_t height;
} ace_jpeg_info_t;

/* Parse headers only. Returns 0 on success, <0 on error. */
int ace_jpeg_probe(void *pool, uint32_t pool_size,
                   const uint8_t *jpg, uint32_t len, ace_jpeg_info_t *info);

/* Smallest TJpgDec descale shift (0..3) such that the scaled image fits in
 * max_px pixels; 3 (1/8) if even that does not fit. */
uint8_t ace_jpeg_pick_scale(uint16_t w, uint16_t h, uint32_t max_px);

/* Decode `jpg` at 1/(1<<scale) into dst (row-major RGB565, stride = out_w).
 * dst must hold at least ace_jpeg_scaled_dim(w,scale)*ace_jpeg_scaled_dim(h,scale)
 * pixels; dst_px is checked. On success writes the decoded size and returns 0. */
int ace_jpeg_decode(void *pool, uint32_t pool_size,
                    const uint8_t *jpg, uint32_t len, uint8_t scale,
                    uint16_t *dst, uint32_t dst_px,
                    uint16_t *out_w, uint16_t *out_h);

/* Output dimension TJpgDec produces for an input dimension at a descale shift
 * (it truncates: edge MCUs are clipped with (w - x) >> scale). */
static inline uint16_t ace_jpeg_scaled_dim(uint16_t d, uint8_t scale) {
    return (uint16_t)(d >> scale);
}

#endif
