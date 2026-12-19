#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// Thread-safe calls; independent operations may run concurrently. Callback
// copies bytes before return. Negative status means
// UTF-8 error. 0 metadata (TSV), 1 thumbnail, 2 preview, 3 export, 4 detect, 5
// fit, 6 level, 7 actual size. 2,3,7 accept 26 floats: EV, warmth, tint,
// highlights, shadows, whites, blacks, denoise, clockwise quarter turns,
// degrees, normalized x/y/w/h, row-major 3x3 color matrix, SDR mapping [0,100],
// clarity and dehaze [-100,100]. Legacy 23-float inputs default the last three
// controls to zero. 5 takes four normalized chart corners in reference order,
// starting at dark skin, and returns a version 5 profile JSON.
// V5 profiles add 3 camera-space neutral gains after the 26 base values (29
// floats total); the 3x3 slot carries the fitted correction matrix.
int studio(int op, const char *path, const float *args, size_t count,
           void (*receive)(void *, const void *, size_t), void *context);
#ifdef __cplusplus
}
#endif
