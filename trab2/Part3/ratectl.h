/*
 * ratectl.h - find the largest global step that reaches a target PSNR
 * (the audio codec's rate control, decision L11).
 *
 *  1. first guess from the uniform-noise model: every unit of step costs the
 *     same image error (quant.h), so MSE ~ step^2 / 12 and
 *         s0 = sqrt(12 * peak^2 / 10^(P/10))
 *  2. search on the estimate: PSNR falls ~20 dB per decade of step, which
 *     gives the next step until the target is bracketed, then regula falsi on
 *     log(step) (bisection every third round); stop when the estimate is in
 *     [target, target + 0.005 dB). Typically 3-6 estimates. The PSNR of each
 *     candidate is estimated from the coefficients, no inverse transform:
 *         SE = sum over components c and bands b of G_b * w_c * band_se
 *     with the per-band reconstruction offset the encoder will send, and
 *     corrected for the decoder's rounding of its output to integers
 *  3. round the step to float32 (what the file stores) and measure the real
 *     PSNR with the caller's reconstruction (the decoder's own code). The
 *     estimate's error depends on the image (colour transform, clipping,
 *     non-orthogonal filter: up to ~0.5 dB), so: bias = real - estimate at
 *     that step, search again (from the last step) for target - bias, measure again; at most 5
 *     real decodes, stop when the real PSNR is within 0.03 dB above the
 *     target. The largest step that reached the target wins; if it is still
 *     more than 0.03 dB above (the PSNR jumps with the step), up to 4 real
 *     decodes bisect between it and the smallest larger step that missed.
 *  4. if none did: shrink by the miss (PSNR ~ -20 log10 step), at least 0.5%,
 *     up to 20 more real decodes.
 */
#ifndef RATECTL_H
#define RATECTL_H

#include "quant.h"

typedef double (*RealPsnrFn)(void *ctx, double step);

typedef struct {
    const Layout *L;
    float *const *coef;      /* nc transformed planes */
    float R;                 /* encoder rounding offset */
    int theta;               /* THETA_AUTO or a forced code */
    double peak;             /* 2^bpp - 1 */
    double target_db;
    double min_step, max_step;
    double *rowbuf;          /* 4 * rows doubles of scratch */
    RealPsnrFn real_psnr;
    void *ctx;
    int *estimates;          /* if not NULL: counts the estimate passes */
} RateCtl;

/* PSNR estimated from the coefficients at this step. */
double ratectl_estimate(const RateCtl *rc, double step);

/* Returns the step (a float32 value) and the PSNR measured on the real
   reconstruction. The last call of real_psnr is NOT necessarily for the
   returned step. */
double ratectl_find_step(const RateCtl *rc, double *achieved_db);

#endif /* RATECTL_H */
