/*
 * test_dwt.c - checks for dwt.c and colour.c.
 *
 *   1. forward + inverse = identity (max error < 1e-3) for both filters, all
 *      level counts, and sizes that include 1 x 1, 1 x N, N x 1 and odd sizes;
 *   2. the subband gains: a unit coefficient in the middle of a 2-D subband,
 *      inverse transformed, has the energy dwt_gain() predicts (within 1%);
 *   3. dwt_bands tiles the plane exactly;
 *   4. ICT forward + inverse = identity, and colour_weight() matches the energy
 *      a unit component error causes in R, G, B.
 * Prints the gain table, which shows how far each filter is from orthonormal.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "colour.h"
#include "dwt.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static float urand(void)
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (float)((double)(rng >> 11) / (double)(1ull << 53) * 512.0 - 256.0);
}

static void test_roundtrip(int w, int h)
{
    size_t n = (size_t)w * h;
    float *a = malloc(n * sizeof *a), *orig = malloc(n * sizeof *orig);
    for (size_t i = 0; i < n; i++) orig[i] = urand();
    int maxl = dwt_max_levels(w, h);
    for (int f = 0; f <= 1; f++) {
        for (int levels = 0; levels <= maxl; levels++) {
            memcpy(a, orig, n * sizeof *a);
            dwt_forward(a, w, h, levels, f);
            dwt_inverse(a, w, h, levels, f);
            float err = 0;
            for (size_t i = 0; i < n; i++) err = fmaxf(err, fabsf(a[i] - orig[i]));
            CHECK(err < 1e-3f, "%s %dx%d levels %d: max error %g", f ? "5/3" : "9/7", w, h, levels, err);
        }
    }
    free(a);
    free(orig);
}

static void test_bands(int w, int h, int levels)
{
    Band b[3 * DWT_MAX_LEVELS + 1];
    int nb = dwt_bands(w, h, levels, b);
    CHECK(nb == 3 * levels + 1, "band count %d", nb);
    unsigned char *seen = calloc((size_t)w * h, 1);
    for (int k = 0; k < nb; k++)
        for (int y = b[k].y0; y < b[k].y0 + b[k].h; y++)
            for (int x = b[k].x0; x < b[k].x0 + b[k].w; x++) seen[(size_t)y * w + x]++;
    int bad = 0;
    for (size_t i = 0; i < (size_t)w * h; i++) bad += seen[i] != 1;
    CHECK(bad == 0, "bands of %dx%d (%d levels) do not tile the plane (%d bad)", w, h, levels, bad);
    free(seen);
}

/* 2-D impulse in the middle of each band of a 512x512 plane, 4 levels. */
static void test_gains(int f)
{
    const int w = 512, h = 512, levels = 4;
    Band b[3 * DWT_MAX_LEVELS + 1];
    int nb = dwt_bands(w, h, levels, b);
    float *a = malloc((size_t)w * h * sizeof *a);
    for (int k = 0; k < nb; k++) {
        memset(a, 0, (size_t)w * h * sizeof *a);
        a[(size_t)(b[k].y0 + b[k].h / 2) * w + b[k].x0 + b[k].w / 2] = 1.0f;
        dwt_inverse(a, w, h, levels, f);
        double e = 0;
        for (size_t i = 0; i < (size_t)w * h; i++) e += (double)a[i] * a[i];
        double g = dwt_gain(f, b[k].level, b[k].orient);
        CHECK(fabs(e / g - 1) < 0.01, "%s band %d (level %d orient %d): energy %g, gain %g",
              f ? "5/3" : "9/7", k, b[k].level, b[k].orient, e, g);
    }
    free(a);
}

static void test_colour(void)
{
    enum { N = 1000 };
    float r[N], g[N], bl[N], r0[N], g0[N], b0[N];
    for (int i = 0; i < N; i++) r0[i] = r[i] = urand(), g0[i] = g[i] = urand(), b0[i] = bl[i] = urand();
    ict_forward(r, g, bl, N);
    ict_inverse(r, g, bl, N);
    float err = 0;
    for (int i = 0; i < N; i++)
        err = fmaxf(err, fmaxf(fabsf(r[i] - r0[i]), fmaxf(fabsf(g[i] - g0[i]), fabsf(bl[i] - b0[i]))));
    CHECK(err < 1e-2f, "ICT round trip error %g", err);   /* the rounded constants are not an exact inverse */
    for (int c = 0; c < 3; c++) {
        float y[1] = {0}, cb[1] = {0}, cr[1] = {0};
        (c == 0 ? y : c == 1 ? cb : cr)[0] = 1.0f;
        ict_inverse(y, cb, cr, 1);
        double e = (double)y[0] * y[0] + (double)cb[0] * cb[0] + (double)cr[0] * cr[0];
        CHECK(fabs(e - colour_weight(c)) < 1e-4, "colour weight %d: %g vs %g", c, e, colour_weight(c));
    }
}

int main(void)
{
    static const int sizes[][2] = {{1, 1}, {1, 7}, {7, 1}, {2, 2}, {3, 5}, {13, 17}, {33, 64},
                                   {64, 33}, {255, 257}, {512, 512}, {1, 300}, {300, 2}};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        test_roundtrip(sizes[i][0], sizes[i][1]);
        int maxl = dwt_max_levels(sizes[i][0], sizes[i][1]);
        for (int l = 0; l <= maxl; l++) test_bands(sizes[i][0], sizes[i][1], l);
    }
    test_gains(FILTER_97);
    test_gains(FILTER_53);
    test_colour();

    printf("synthesis gains (1.0 = orthonormal)\n%-5s %5s %8s %8s %8s %8s\n", "", "level", "LL", "HL/LH", "HH", "");
    for (int f = 0; f <= 1; f++)
        for (int l = 1; l <= 5; l++)
            printf("%-5s %5d %8.4f %8.4f %8.4f\n", f ? "5/3" : "9/7", l, dwt_gain(f, l, BAND_LL),
                   dwt_gain(f, l, BAND_HL), dwt_gain(f, l, BAND_HH));

    if (failures) { printf("test_dwt: %d FAILED\n", failures); return 1; }
    printf("test_dwt: all passed\n");
    return 0;
}
