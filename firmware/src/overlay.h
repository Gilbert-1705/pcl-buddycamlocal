/* The pairing code, drawn into a picture before it is encoded.
 *
 * Works on an NV12 frame (YUV420SP: a Y plane, then interleaved UV at half
 * resolution): white digits on a black box in the top left corner, sized
 * to the picture. Pure memory work, tested on the host. */
#ifndef BCL_OVERLAY_H
#define BCL_OVERLAY_H

#include <stdint.h>

/* text: digits and spaces only, at most 16 characters; others are skipped.
 * uv may be NULL (then only brightness changes). */
void overlay_text(uint8_t *y, uint8_t *uv, int width, int height, int stride, const char *text);

#endif
