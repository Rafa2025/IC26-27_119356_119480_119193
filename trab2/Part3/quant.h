/*
 * quant.h - one global quantization step, weighted per subband and component.
 *
 *   step of (component c, subband b) = step / sqrt(G_b * w_c)
 *
 * G_b = dwt_gain of the subband, w_c = colour weight (1 for grayscale). A unit
 * of quantization error then costs the same image (RGB) squared error in every
 * subband and component: the image version of "one step for every coefficient"
 * of the audio codec, where the transform was orthonormal.
 *
 *   q  = sign(c) * floor(|c| / step_b + R)           (encoder; R < 0.5 = dead zone)
 *   c' = sign(q) * (|q| + theta) * step_b,  0 if q=0  (decoder; theta = reconstruction offset)
 */
#ifndef QUANT_H
#define QUANT_H

#include <math.h>
#include <stdint.h>

#include "dwt.h"

#define QUANT_MAX (1 << 30)

typedef struct {
    int rows, cols, nc;
    int levels, filter;
    int nbands;
    Band band[3 * DWT_MAX_LEVELS + 1];
    double gain[3 * DWT_MAX_LEVELS + 1];   /* dwt_gain of each band */
    double weight[3];                      /* colour weight of each component */
} Layout;

void layout_init(Layout *L, int rows, int cols, int nc, int colour, int levels, int filter);

/* Step of component c, band b, for the global step. */
static inline double band_step(const Layout *L, double step, int c, int b)
{
    return step / sqrt(L->gain[b] * L->weight[c]);
}

static inline int32_t quant_one(float v, float inv_step, float r)
{
    float a = floorf(fabsf(v) * inv_step + r);
    if (a > (float)QUANT_MAX) a = (float)QUANT_MAX;
    return v < 0 ? -(int32_t)a : (int32_t)a;
}

static inline float dequant_one(int32_t q, float step, float theta)
{
    if (q == 0) return 0.0f;
    return q > 0 ? ((float)q + theta) * step : ((float)q - theta) * step;
}

/* Default levels for a w x h image: split until the low band is at most
   LEVELS_MIN_LL pixels on its longer side, capped at LEVELS_CAP. */
#define LEVELS_MIN_LL 32
#define LEVELS_CAP    6
int default_levels(int w, int h);

#endif /* QUANT_H */
