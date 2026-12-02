/* planes.c - see planes.h. */
#include <math.h>
#include <stdlib.h>

#include "colour.h"
#include "planes.h"

static float mid_value(uint32_t maxval) { return (float)((maxval + 1) / 2); }

int planes_alloc(Planes *p, int rows, int cols, int nc, int colour, uint32_t maxval)
{
    size_t n = (size_t)rows * cols;
    *p = (Planes){rows, cols, nc, nc == 3 ? colour : COLOUR_NONE, {{0}}, maxval, {NULL, NULL, NULL}};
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
    if (p->colour == COLOUR_KLT) {
        klt_matrix(p->c[0], p->c[1], p->c[2], n, p->klt);
        mat_forward(p->c[0], p->c[1], p->c[2], n, (const float (*)[3])p->klt);
    }
    return 0;
}

/* clamp in float first: also turns a NaN from damaged data into 0 */
static inline uint16_t to_sample(float v, float mid, float top)
{
    return (uint16_t)lrintf(fminf(fmaxf(v + mid, 0.0f), top));
}

static void inverse_colour(Planes *p)
{
    size_t n = (size_t)p->rows * p->cols;
    if (p->colour == COLOUR_ICT) ict_inverse(p->c[0], p->c[1], p->c[2], n);
    if (p->colour == COLOUR_KLT) mat_inverse(p->c[0], p->c[1], p->c[2], n, (const float (*)[3])p->klt);
}

void planes_to_samples(Planes *p, uint16_t *out)
{
    size_t n = (size_t)p->rows * p->cols;
    int nc = p->nc;
    inverse_colour(p);
    float mid = mid_value(p->maxval), top = (float)p->maxval;
    for (int c = 0; c < nc; c++) {
        const float *src = p->c[c];
        uint16_t *dst = out + c;
        #pragma omp parallel for schedule(static)
        for (size_t i = 0; i < n; i++) dst[i * nc] = to_sample(src[i], mid, top);
    }
}

uint64_t planes_compare(Planes *p, const uint16_t *orig)
{
    int nc = p->nc, w = p->cols;
    inverse_colour(p);
    float mid = mid_value(p->maxval), top = (float)p->maxval;
    uint64_t s = 0;
    #pragma omp parallel for reduction(+ : s) schedule(static)
    for (int y = 0; y < p->rows; y++)
        for (int c = 0; c < nc; c++) {
            const float *src = p->c[c] + (size_t)y * w;
            const uint16_t *o = orig + (size_t)y * w * nc + c;
            for (int x = 0; x < w; x++) {
                int64_t d = (int64_t)to_sample(src[x], mid, top) - o[(size_t)x * nc];
                s += (uint64_t)(d * d);
            }
        }
    return s;
}

int planes_crc(const Planes *p, uint32_t *crc)
{
    int nc = p->nc, w = p->cols;
    float mid = mid_value(p->maxval), top = (float)p->maxval;
    /* the CRC is a serial chain: one row of samples at a time, in file order */
    uint8_t *row = malloc((size_t)w * nc * 2);
    uint32_t r = 0;
    if (!row) return -1;
    for (int y = 0; y < p->rows; y++) {
        for (int c = 0; c < nc; c++) {
            const float *src = p->c[c] + (size_t)y * w;
            for (int x = 0; x < w; x++) {
                uint16_t v = to_sample(src[x], mid, top);
                size_t k = 2 * ((size_t)x * nc + c);
                row[k] = (uint8_t)v;
                row[k + 1] = (uint8_t)(v >> 8);
            }
        }
        r = crc32_update(r, row, (size_t)w * nc * 2);
    }
    free(row);
    *crc = r;
    return 0;
}

double psnr_from_se(uint64_t se, uint64_t n, int bpp)
{
    if (se == 0) return INFINITY;
    double peak = (double)((1u << bpp) - 1);
    return 10.0 * log10(peak * peak / ((double)se / (double)n));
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
    /* integer sum: exact, so the same for any number of threads (a double
       reduction depends on the order, and the rate control compares this
       value with the target). 65535^2 * 2^34 samples still fits. */
    uint64_t se = 0;
    #pragma omp parallel for reduction(+ : se) schedule(static)
    for (uint64_t i = 0; i < n; i++) {
        int64_t d = (int64_t)a[i] - b[i];
        se += (uint64_t)(d * d);
    }
    if (se == 0) return INFINITY;
    double peak = (double)((1u << bpp) - 1);
    return 10.0 * log10(peak * peak / ((double)se / (double)n));
}
