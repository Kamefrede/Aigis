#ifndef P3REPLAY_PNG_H
#define P3REPLAY_PNG_H

#include <stdint.h>

/* The display ignores alpha (PS2 CRTC; the Linux shot is alpha 255): the file's alpha is 255 whatever the pixels hold. */
int png_write_opaque(const char *path, const uint8_t *rgba, uint32_t width, uint32_t height, uint32_t strideBytes);

#endif
