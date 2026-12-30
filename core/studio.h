#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// Thread-safe calls; independent operations may run concurrently. Callback
// copies bytes before return. Negative status means
// UTF-8 error. 0 metadata (TSV), 1 thumbnail, 2 preview, 3 export, 4 detect, 5
// fit, 6 level, 7 actual size, 8 auto (same arguments as preview, returns JSON
// {"values":[EV, warmth, tint],"ccmnet":bool,"zeroec":bool}).
// 2,3,7,8 accept 28 base floats: EV, warmth, tint,
// highlights, shadows, whites, blacks, denoise, clockwise quarter turns,
// degrees, normalized x/y/w/h, row-major 3x3 color matrix, HDR+ strength [0,100],
// clarity and dehaze [-100,100], saturation and vibrance [-100,100]. Legacy
// 23- and 26-float inputs default the newer controls to zero. 5 takes four
// normalized chart corners in reference order, starting at dark skin, and
// returns a version 5 profile JSON. V5 profiles add 3 camera-space neutral
// gains after the 28 base values (31 floats total); the 3x3 slot carries the
// fitted correction matrix. Legacy 29-float V5 inputs with 26 base values are
// accepted with zero saturation and vibrance.
// Op 9 returns only the embedded preview (empty if unavailable).
// Op 10 returns a JPEG up to 512 px for the Android grid. No arguments use
// the embedded preview with RAW fallback, otherwise use op 2 settings.
// Op 11 renders a 3200 px maximum zoom preview with op 2 settings.
// Desktop adds a 32nd float to the 31-value layout for ops 2/3/6/7/8.
// Optional floats 33/34 specify HDR+ compression [1,16] and local contrast
// [0,100], defaulting to 4 and 50.
// Mask bits 1/2/4/8/16 enable signed baseline, profile curve, WB
// normalization, AHD and single-plane WarpRectilinear. Legacy calls use 0.
int studio(int op, const char *path, const float *args, size_t count,
           void (*receive)(void *, const void *, size_t), void *context);
// Render directly into an encoder. RGB8 is valid only during the callback.
typedef void (*StudioPixels)(void *, const unsigned char *, int, int, size_t);
int studio_export(const char *path, const float *args, size_t count,
                  int percent, int longest, StudioPixels encode,
                  void (*error)(void *, const void *, size_t), void *context);
#ifdef __cplusplus
}
#endif
