/* quant.c - see quant.h. */
#include "colour.h"
#include "planes.h"
#include "quant.h"

void layout_init(Layout *L, int rows, int cols, int nc, int colour, int levels, int filter)
{
    L->rows = rows;
    L->cols = cols;
    L->nc = nc;
    L->levels = levels;
    L->filter = filter;
    L->nbands = dwt_bands(cols, rows, levels, L->band);
    for (int b = 0; b < L->nbands; b++) L->gain[b] = dwt_gain(filter, L->band[b].level, L->band[b].orient);
    for (int c = 0; c < 3; c++)
        L->weight[c] = (nc == 3 && colour == COLOUR_ICT) ? colour_weight(c) : 1.0;
}

int default_levels(int w, int h)
{
    int l = 0, m = w > h ? w : h;
    while (m > LEVELS_MIN_LL && l < LEVELS_CAP && l < dwt_max_levels(w, h)) {
        m = (m + 1) / 2;
        l++;
    }
    return l;
}

void band_quant(const float *src, int32_t *dst, int w, const Band *B, float step_b, float R,
                double *rowbuf, BandStats *st)
{
    float inv = 1.0f / step_b;
    #pragma omp parallel for schedule(static)
    for (int r = 0; r < B->h; r++) {
        size_t i0 = (size_t)(B->y0 + r) * w + B->x0;
        double z = 0, n = 0, sd = 0, sd2 = 0;
        for (int x = 0; x < B->w; x++) {
            float v = src[i0 + x];
            int32_t q = quant_one(v, inv, R);
            if (dst) dst[i0 + x] = q;
            if (!q) {
                z += (double)v * v;
            } else {
                double d = (double)fabsf(v) / step_b - fabs((double)q);
                n++;
                sd += d;
                sd2 += d * d;
            }
        }
        double *o = rowbuf + 4 * (size_t)r;
        o[0] = z; o[1] = n; o[2] = sd; o[3] = sd2;
    }
    *st = (BandStats){0, 0, 0, 0};
    for (int r = 0; r < B->h; r++) {
        const double *o = rowbuf + 4 * (size_t)r;
        st->zero_se += o[0]; st->n += o[1]; st->sd += o[2]; st->sd2 += o[3];
    }
}

void band_stats_q(const float *src, const int32_t *q, int w, const Band *B, float step_b,
                  double *rowbuf, BandStats *st)
{
    #pragma omp parallel for schedule(static)
    for (int r = 0; r < B->h; r++) {
        size_t i0 = (size_t)(B->y0 + r) * w + B->x0;
        double z = 0, n = 0, sd = 0, sd2 = 0;
        for (int x = 0; x < B->w; x++) {
            float v = src[i0 + x];
            int32_t k = q[i0 + x];
            if (!k) {
                z += (double)v * v;
            } else {
                double d = (double)fabsf(v) / step_b - fabs((double)k);
                n++;
                sd += d;
                sd2 += d * d;
            }
        }
        double *o = rowbuf + 4 * (size_t)r;
        o[0] = z; o[1] = n; o[2] = sd; o[3] = sd2;
    }
    *st = (BandStats){0, 0, 0, 0};
    for (int r = 0; r < B->h; r++) {
        const double *o = rowbuf + 4 * (size_t)r;
        st->zero_se += o[0]; st->n += o[1]; st->sd += o[2]; st->sd2 += o[3];
    }
}
