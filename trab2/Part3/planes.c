/* planes.c - see planes.h. */
#include <math.h>
#include <stdlib.h>

#include "colour.h"
#include "planes.h"

static float mid_value(uint32_t maxval) { return (float)((maxval + 1) / 2); }

int planes_alloc(Planes *p, int rows, int cols, int nc, int colour, uint32_t maxval)
{
    size_t n = (size_t)rows * cols;
    *p = (Planes){rows, cols, nc, nc == 3 ? colour : COLOUR_NONE, maxval, {NULL, NULL, NULL}};
    for (int c = 0; c < nc; c++) {
        p->c[c] = calloc(n ? n : 1, sizeof(float));
        if (!p->c[c]) { planes_free(p); return -1; }
    }
    return 0;
}

int planes_from_image(const Image *im, int colour, Planes *p)
{
    if (planes_alloc(p, (int)im->rows, (int)im->cols, im->channels, colour, im->maxval)) return -1;
    size_t n = (size_t)im->rows * im->cols;
    int nc = im->channels;
    float mid = mid_value(im->maxval);
    for (int c = 0; c < nc; c++) {
        float *dst = p->c[c];
        const uint16_t *src = im->pix + c;
        #pragma omp parallel for schedule(static)
        for (size_t i = 0; i < n; i++) dst[i] = (float)src[i * nc] - mid;
    }
    if (p->colour == COLOUR_ICT) ict_forward(p->c[0], p->c[1], p->c[2], n);
    return 0;
}

void planes_to_samples(Planes *p, uint16_t *out)
{
    size_t n = (size_t)p->rows * p->cols;
    int nc = p->nc;
    if (p->colour == COLOUR_ICT) ict_inverse(p->c[0], p->c[1], p->c[2], n);
    float mid = mid_value(p->maxval), top = (float)p->maxval;
    for (int c = 0; c < nc; c++) {
        const float *src = p->c[c];
        uint16_t *dst = out + c;
        #pragma omp parallel for schedule(static)
        for (size_t i = 0; i < n; i++) {
            /* clamp in float first: also turns a NaN from damaged data into 0 */
            float v = fminf(fmaxf(src[i] + mid, 0.0f), top);
            dst[i * nc] = (uint16_t)lrintf(v);
        }
    }
}

void planes_free(Planes *p)
{
    for (int c = 0; c < 3; c++) {
        free(p->c[c]);
        p->c[c] = NULL;
    }
}

double psnr_samples(const uint16_t *a, const uint16_t *b, uint64_t n, int bpp)
{
    double se = 0;
    #pragma omp parallel for reduction(+ : se) schedule(static)
    for (uint64_t i = 0; i < n; i++) {
        double d = (double)a[i] - b[i];
        se += d * d;
    }
    if (se == 0) return INFINITY;
    double peak = (double)((1u << bpp) - 1);
    return 10.0 * log10(peak * peak / (se / (double)n));
}
