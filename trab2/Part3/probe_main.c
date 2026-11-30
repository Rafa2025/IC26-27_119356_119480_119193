/*
 * probe_main.c - M1 experiment tool (no entropy coding yet).
 *
 *   img_lossy_probe [options] input_img step [step ...]
 *   img_lossy_probe [options] -rows R -cols C [-bpp 16 -be|-le] input.raw step [step ...]
 *
 *   -l N         wavelet levels (default: rule from the image size)
 *   -f 97|53     filter (default 97)
 *   -c ict|none  colour transform for PPM (default ict)
 *   -R r         encoder rounding offset (default 0.4)
 *   -T theta     decoder reconstruction offset (default 0)
 *
 * For every global step: quantize all coefficients, estimate the PSNR from the
 * coefficient errors (gains x colour weights, as the rate control will), then
 * dequantize, inverse transform, round, clamp and measure the real PSNR. The
 * rate is estimated as the order-0 entropy of the quantized values per
 * component and subband (an upper bound for the context coder of M2).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dwt.h"
#include "planes.h"
#include "quant.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: img_lossy_probe [-l levels] [-f 97|53] [-c ict|none] [-R r] [-T theta]\n"
            "                       [-rows R -cols C [-bpp 8|16] [-be|-le]] input_img step [step ...]\n");
    exit(2);
}

/* Tokens for the entropy estimate: |q| < 32 is its own token; larger values
   share a token per bit length, plus (bit length - 1) raw bits. */
#define TOK_SMALL 32
#define TOK_N (2 * (TOK_SMALL + 32) + 1)

static int bitlen(uint32_t v) { int n = 0; while (v) { n++; v >>= 1; } return n; }

static double band_bits(const int32_t *q, size_t n)
{
    if (n == 0) return 0;
    static uint64_t cnt[TOK_N];
    memset(cnt, 0, sizeof cnt);
    double raw = 0;
    for (size_t i = 0; i < n; i++) {
        int32_t v = q[i];
        uint32_t a = (uint32_t)(v < 0 ? -v : v);
        int tok;
        if (a < TOK_SMALL) tok = v;
        else {
            int bl = bitlen(a);
            raw += bl - 1;
            tok = v < 0 ? -(TOK_SMALL + bl) : TOK_SMALL + bl;
        }
        cnt[tok + TOK_SMALL + 32]++;
    }
    double h = 0;
    for (int t = 0; t < TOK_N; t++)
        if (cnt[t]) h -= (double)cnt[t] * log2((double)cnt[t] / (double)n);
    return h + raw;
}

int main(int argc, char **argv)
{
    RawParams raw = {0, 0, 8, 1};
    int raw_given = 0, levels = -1, filter = FILTER_97, colour = COLOUR_ICT;
    float R = 0.4f, theta = 0.0f;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        const char *o = argv[i];
        if (!strcmp(o, "-be")) raw.big_endian = 1;
        else if (!strcmp(o, "-le")) raw.big_endian = 0;
        else if (i + 1 >= argc) usage();
        else if (!strcmp(o, "-rows")) { raw.rows = (uint32_t)atol(argv[++i]); raw_given = 1; }
        else if (!strcmp(o, "-cols")) { raw.cols = (uint32_t)atol(argv[++i]); raw_given = 1; }
        else if (!strcmp(o, "-bpp")) raw.bpp = atoi(argv[++i]);
        else if (!strcmp(o, "-l")) levels = atoi(argv[++i]);
        else if (!strcmp(o, "-f")) filter = strcmp(argv[++i], "53") ? FILTER_97 : FILTER_53;
        else if (!strcmp(o, "-c")) colour = strcmp(argv[++i], "none") ? COLOUR_ICT : COLOUR_NONE;
        else if (!strcmp(o, "-R")) R = (float)atof(argv[++i]);
        else if (!strcmp(o, "-T")) theta = (float)atof(argv[++i]);
        else usage();
    }
    if (argc - i < 2) usage();
    const char *path = argv[i++];

    Image im;
    char err[ERRLEN];
    if (img_read(path, raw_given ? &raw : NULL, &im, NULL, err)) { fprintf(stderr, "%s\n", err); return 1; }

    Planes orig;
    if (planes_from_image(&im, colour, &orig)) { fprintf(stderr, "out of memory\n"); return 1; }
    int w = orig.cols, h = orig.rows, nc = orig.nc;
    if (levels < 0) levels = default_levels(w, h);
    Layout L;
    layout_init(&L, h, w, nc, orig.colour, levels, filter);
    for (int c = 0; c < nc; c++) dwt_forward(orig.c[c], w, h, levels, filter);

    size_t npix = (size_t)w * h;
    uint64_t nsamp = (uint64_t)npix * nc;
    double peak = (double)((1u << im.bpp) - 1);
    uint16_t *out = malloc(nsamp * sizeof *out);
    int32_t *qbuf = malloc(npix * sizeof *qbuf);
    Planes rec;
    planes_alloc(&rec, h, w, nc, orig.colour, orig.maxval);

    printf("%s: %dx%d, %d comp, %d bpp, %d levels, filter %s, colour %s, R %.2f, theta %.2f\n",
           path, w, h, nc, im.bpp, levels, filter ? "5/3" : "9/7",
           orig.colour ? "ict" : "none", R, theta);
    printf("%10s %10s %10s %10s %8s\n", "step", "est PSNR", "real PSNR", "diff", "bpp");

    for (; i < argc; i++) {
        double step = atof(argv[i]);
        double se = 0, bits = 0;
        for (int c = 0; c < nc; c++) {
            for (int b = 0; b < L.nbands; b++) {
                const Band *B = &L.band[b];
                float st = (float)band_step(&L, step, c, b), inv = 1.0f / st;
                double band_se = 0;
                size_t k = 0;
                for (int y = B->y0; y < B->y0 + B->h; y++)
                    for (int x = B->x0; x < B->x0 + B->w; x++) {
                        size_t idx = (size_t)y * w + x;
                        float v = orig.c[c][idx];
                        int32_t q = quant_one(v, inv, R);
                        float r = dequant_one(q, st, theta);
                        rec.c[c][idx] = r;
                        band_se += (double)(v - r) * (v - r);
                        qbuf[k++] = q;
                    }
                se += band_se * L.gain[b] * L.weight[c];
                bits += band_bits(qbuf, k);
            }
        }
        double est = 10 * log10(peak * peak / (se / (double)nsamp));
        for (int c = 0; c < nc; c++) dwt_inverse(rec.c[c], w, h, levels, filter);
        planes_to_samples(&rec, out);
        double real = psnr_samples(im.pix, out, nsamp, im.bpp);
        printf("%10.4g %10.3f %10.3f %10.3f %8.4f\n", step, est, real, real - est, bits / (double)npix);
    }
    free(out);
    free(qbuf);
    planes_free(&orig);
    planes_free(&rec);
    img_free(&im);
    return 0;
}
