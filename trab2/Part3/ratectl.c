/* ratectl.c - see ratectl.h. */
#include <math.h>
#include <stdio.h>

#include "ratectl.h"

#define BISECT_ROUNDS 24
#define VERIFY_TRIES  20
#define VERIFY_SHRINK 0.995
#define CORRECT_ROUNDS 5      /* real decodes to correct the estimate's bias */
#define CLOSE_DB       0.03
#define FINAL_ROUNDS   4      /* real-decode bisection when still above target + CLOSE_DB */   /* stop when the real PSNR is in [target, target + this) */

/*
 * Mean of round(e)^2 for e ~ N(0, s2): the error left after the decoder
 * rounds its output to integers, when the samples are integers and the
 * error before rounding has variance s2 (from the audio codec). For large s2
 * this is s2 + 1/12; for s2 << 1 it goes to 0 (rounding snaps back to the
 * original integer).
 */
static double rounded_var(double s2)
{
    if (s2 <= 0) return 0;
    if (s2 > 64) return s2 + 1.0 / 12;
    const double sd = sqrt(2.0 * s2);
    double v = 0;
    for (int k = 1; k < 64; k++) {
        double p = erfc((k - 0.5) / sd) - erfc((k + 0.5) / sd);   /* P(|round(e)| = k) */
        v += (double)k * k * p;
        if (p < 1e-12) break;
    }
    return v;
}

double ratectl_estimate(const RateCtl *rc, double step)
{
    const Layout *L = rc->L;
    double se = 0;
    for (int c = 0; c < L->nc; c++)
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            if (B->w == 0 || B->h == 0) continue;
            float st = (float)band_step(L, step, c, b);
            BandStats s;
            band_quant(rc->coef[c], NULL, L->cols, B, st, rc->R, rc->rowbuf, &s);
            int t = rc->theta == THETA_AUTO ? theta_code(&s) : rc->theta;
            se += L->gain[b] * L->weight[c] * band_se(&s, st, theta_value(t));
        }
    double n = (double)L->rows * L->cols * L->nc;
    double mse = rounded_var(se / n);
    return mse <= 0 ? INFINITY : 10 * log10(rc->peak * rc->peak / mse);
}

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Round to the float32 the file will hold, without going below min_step. */
static double to_float(double s, double min_step)
{
    float f = (float)s;
    if ((double)f < min_step) f = nextafterf((float)min_step, INFINITY);
    return f;
}

/* Largest step whose estimate reaches db (bracket, then bisect on log step). */
static double search(const RateCtl *rc, double db)
{
    double s0 = sqrt(12.0 * rc->peak * rc->peak / pow(10.0, db / 10.0));
    s0 = clampd(s0, rc->min_step, rc->max_step);
    double lo = clampd(s0 / 8, rc->min_step, rc->max_step);
    double hi = clampd(s0 * 8, rc->min_step, rc->max_step);
    while (ratectl_estimate(rc, lo) < db && lo > rc->min_step) {
        hi = lo;
        lo = clampd(lo / 8, rc->min_step, rc->max_step);
    }
    while (ratectl_estimate(rc, hi) >= db && hi < rc->max_step) {
        lo = hi;
        hi = clampd(hi * 8, rc->min_step, rc->max_step);
    }
    if (ratectl_estimate(rc, hi) >= db) return hi;       /* even the largest step is enough */
    if (ratectl_estimate(rc, lo) < db) return lo;        /* the smallest step is not enough */
    for (int i = 0; i < BISECT_ROUNDS; i++) {
        double mid = sqrt(lo * hi);
        if (ratectl_estimate(rc, mid) >= db) lo = mid; else hi = mid;
    }
    return lo;
}

double ratectl_find_step(const RateCtl *rc, double *achieved_db)
{
    const double db = rc->target_db;
    double best = 0, best_db = 0;       /* largest step that reached db for real */
    double fail = INFINITY;             /* smallest step above best that did not */
    double step = 0, real = 0, bias = 0;

    /* Search on the estimate, measure the real PSNR, correct the estimate by
       the difference seen at that step, search again. */
    for (int i = 0; i < CORRECT_ROUNDS; i++) {
        double s = to_float(search(rc, db - bias), rc->min_step);
        if (i > 0 && s == step) break;
        step = s;
        real = rc->real_psnr(rc->ctx, step);
        if (real >= db && step > best) { best = step; best_db = real; }
        if (real < db && step < fail) fail = step;
        if (real >= db && real < db + CLOSE_DB) break;
        bias = real - ratectl_estimate(rc, step);
        if (!isfinite(bias)) break;
    }
    /* Still far above the target (the PSNR jumps with the step, or the bias
       changes with it): bisect between best and fail with real decodes. */
    for (int i = 0; i < FINAL_ROUNDS && best > 0 && best_db >= db + CLOSE_DB && isfinite(fail); i++) {
        double mid = to_float(sqrt(best * fail), rc->min_step);
        if (mid <= best || mid >= fail) break;
        double r = rc->real_psnr(rc->ctx, mid);
        if (r >= db) { best = mid; best_db = r; } else fail = mid;
    }
    if (best > 0) {
        *achieved_db = best_db;
        return best;
    }

    /* Never reached: shrink by the miss (PSNR ~ -20 log10 step), at least 0.5%. */
    for (int i = 0; i < VERIFY_TRIES && real < db && step > rc->min_step; i++) {
        double f = fmin(VERIFY_SHRINK, pow(10.0, (real - db) / 20.0) * VERIFY_SHRINK);
        step = to_float(fmax(step * f, rc->min_step), rc->min_step);
        real = rc->real_psnr(rc->ctx, step);
    }
    *achieved_db = real;
    return step;
}
