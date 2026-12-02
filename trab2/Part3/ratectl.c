/* ratectl.c - see ratectl.h. */
#include <math.h>
#include <stdio.h>

#include "ratectl.h"

#define SEARCH_ROUNDS 40     /* estimate passes per search (typically 3-6 are used) */
#define SEARCH_TOL    0.005  /* dB above the (corrected) target that ends a search */
#define VERIFY_TRIES  20
#define VERIFY_SHRINK 0.995
#define CORRECT_ROUNDS 5      /* real decodes to correct the estimate's bias */
#ifndef CLOSE_DB
#define CLOSE_DB       0.03   /* stop when the real PSNR is in [target, target + this) (experiment C) */
#endif
#define FINAL_ROUNDS   4      /* real-decode bisection when still above target + CLOSE_DB */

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
    if (rc->estimates) ++*rc->estimates;
    const Layout *L = rc->L;
    double se = 0;
    for (int c = 0; c < L->nc; c++)
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            if (B->w == 0 || B->h == 0) continue;
            float st = (float)band_step(L, step, c, b);
            BandStats s;
            band_quant(rc->coef[c], NULL, L->cols, B, st, band_R(B, rc->R), rc->rowbuf, &s);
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

/* A step whose estimate is in [db, db + SEARCH_TOL), starting from guess:
   PSNR falls by about 20 dB per decade of step, which gives the first move;
   then regula falsi on log(step) inside the bracket, with a bisection every
   third round so it cannot stall. If the estimate never comes that close (a
   flat or jumping curve), the largest step seen with estimate >= db. */
static double search(const RateCtl *rc, double db, double guess)
{
    double s = guess > 0 ? guess : sqrt(12.0 * rc->peak * rc->peak / pow(10.0, db / 10.0));
    s = clampd(s, rc->min_step, rc->max_step);
    double lo = 0, flo = 0, hi = INFINITY, fhi = 0;    /* est(lo) >= db > est(hi) */
    for (int i = 0; i < SEARCH_ROUNDS; i++) {
        double f = ratectl_estimate(rc, s) - db;
        if (f >= 0) {
            if (f < SEARCH_TOL) return s;
            if (s > lo) { lo = s; flo = f; }
        } else if (s < hi) { hi = s; fhi = f; }
        double ns;
        if (lo > 0 && isfinite(hi)) {
            if (hi / lo < 1 + 1e-5) break;
            double a = log(lo), b = log(hi);
            ns = isfinite(flo) ? exp(a + (b - a) * flo / (flo - fhi)) : 0;
            if (i % 3 == 2 || !(ns > lo && ns < hi)) ns = sqrt(lo * hi);
        } else if (lo > 0) {                   /* only above the target: larger step */
            if (lo >= rc->max_step) return lo;
            ns = isfinite(flo) ? lo * pow(10.0, flo / 20.0) * 1.05 : lo * 8;
        } else {                               /* only below: smaller step */
            if (hi <= rc->min_step) return hi;
            ns = hi * pow(10.0, fhi / 20.0) / 1.05;
        }
        s = clampd(ns, rc->min_step, rc->max_step);
    }
    return lo > 0 ? lo : clampd(hi, rc->min_step, rc->max_step);
}

double ratectl_find_step(const RateCtl *rc, double *achieved_db)
{
    const double db = rc->target_db;
    double best = 0, best_db = 0;       /* largest step that reached db for real */
    double fail = INFINITY;             /* smallest step above best that did not */
    double step = 0, real = 0, bias = 0;
    double pstep = 0, preal = 0;        /* the real point before (step, real) */

    /* Search on the estimate, measure the real PSNR, correct the estimate by
       the difference seen at that step, search again. From the third trial on,
       when the bias changes with the step (it does with RDOQ, which the
       estimate does not model), a secant on the last two real points, aimed
       a third of CLOSE_DB above the target, gets there in one step instead
       of creeping up from below. */
    for (int i = 0; i < CORRECT_ROUNDS; i++) {
        double s = 0;
        if (i >= 2 && pstep > 0 && pstep != step && preal != real) {
            double slope = (real - preal) / (log(step) - log(pstep));   /* dB per unit of log step, < 0 */
            if (slope < 0 && isfinite(slope))
                s = exp(log(step) + (db + CLOSE_DB / 3 - real) / slope);
        }
        if (s > 0) s = to_float(clampd(s, rc->min_step, rc->max_step), rc->min_step);
        else s = to_float(search(rc, db - bias, step), rc->min_step);
        if (i > 0 && s == step) break;
        pstep = step;
        preal = real;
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
