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
 *   c' = sign(q) * (|q| + theta) * step_b,  0 if q=0  (decoder; theta = reconstruction offset,
 *                                                    -0.5 <= theta < 0.5, one per band)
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

/* Experiment A5: rounding offset of the LL band (-1 = the same R as the
   other bands). LL values are almost never zero, so a dead zone there only
   adds error. */
#ifndef R_LL
#define R_LL (-1)
#endif
static inline float band_R(const Band *B, float R)
{
    return (R_LL >= 0 && B->orient == BAND_LL) ? (float)R_LL : R;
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

/*
 * Reconstruction offset per band (decision X5): the encoder sends, for every
 * band with a non-zero value, the code t = round(2^THETA_BITS * mean(|c|/step_b - |q|))
 * over its non-zero values (the centroid), clamped to THETA_MIN..THETA_MAX
 * (8 bits: -128..127); the decoder uses theta = t / 2^THETA_BITS.
 */
#ifndef THETA_BITS
#define THETA_BITS  8           /* experiment C: 6 / 8 */
#endif
#define THETA_SCALE (1 << THETA_BITS)
#define THETA_MIN   (-(1 << (THETA_BITS - 1)))
#define THETA_MAX   ((1 << (THETA_BITS - 1)) - 1)
#define THETA_AUTO  (-1000)     /* "choose per band" (otherwise a forced code) */

/* What quantizing one band at one step gives, for the error estimate:
   zero_se = sum of c^2 over the values quantized to 0; over the others,
   d = |c| / step_b - |q|: n, sum d, sum d^2. */
typedef struct {
    double zero_se, n, sd, sd2;
} BandStats;

/* Quantize band B of plane src (w columns) with step_b, writing the values to
   dst (NULL: only the statistics). rowbuf: 4 * B->h doubles of scratch. The
   sums are made per row, then added in a fixed order: the same result for any
   number of threads. */
void band_quant(const float *src, int32_t *dst, int w, const Band *B, float step_b, float R,
                double *rowbuf, BandStats *st);

/* The statistics of band B for values already quantized in q (after RDOQ
   changed some): the same sums as band_quant. */
void band_stats_q(const float *src, const int32_t *q, int w, const Band *B, float step_b,
                  double *rowbuf, BandStats *st);

static inline int theta_code(const BandStats *s)
{
    if (s->n == 0) return 0;
    double t = round(s->sd / s->n * THETA_SCALE);
    return t < THETA_MIN ? THETA_MIN : t > THETA_MAX ? THETA_MAX : (int)t;
}

static inline float theta_value(int code) { return (float)code / THETA_SCALE; }

/* Squared error of the band, in coefficient units, with offset theta. */
static inline double band_se(const BandStats *s, double step_b, double theta)
{
    return s->zero_se + step_b * step_b * (s->sd2 - 2 * theta * s->sd + s->n * theta * theta);
}

/* Default levels for a w x h image: split until the low band is at most
   LEVELS_MIN_LL pixels on its longer side, capped at LEVELS_CAP. */
#ifndef LEVELS_MIN_LL
#define LEVELS_MIN_LL 32        /* experiment C: 16 / 32 / 64 */
#endif
#define LEVELS_CAP    6
int default_levels(int w, int h);

#endif /* QUANT_H */
