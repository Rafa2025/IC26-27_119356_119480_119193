/*
 * img_lossy_enc - lossy image encoder.
 *
 *   img_lossy_enc [-q quality] [options] input.pgm|input.ppm compressed
 *   img_lossy_enc [-q quality] [options] -rows R -cols C [-bpp 8|16] [-be|-le] input.raw compressed
 *
 *   -q quality   1..100 (default 75): the target PSNR, from P_min (q = 1) to
 *                10 log10(12 peak^2) - 9 dB (q = 100; 8-bit: 49.9 dB). The
 *                encoder finds the largest step that reaches it.
 *   -p dB        target PSNR given directly (experiments, R-D curves)
 *   -s step      fixed global step, no rate control (experiments)
 *   -l N         wavelet levels (default: from the image size)
 *   -f 97|53     wavelet filter (default 97)
 *   -c klt|ict|none  colour transform for PPM images (default klt, per image; ict = JPEG 2000 YCbCr)
 *   -R r         encoder rounding offset, 0..0.5 (default 0.3)
 *   -T theta     force one reconstruction offset, -0.5..0.5, for every band
 *                (default: the centroid of each band, sent in the file)
 *   -v           print size, bpp and PSNR of the decoded image
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dwt.h"
#include "lossy.h"
#include "planes.h"
#include "quant.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: img_lossy_enc [-q quality] [options] input.pgm|input.ppm compressed\n"
            "       img_lossy_enc [-q quality] [options] -rows R -cols C [-bpp 8|16] [-be|-le] input.raw compressed\n"
            "  -q quality    1..100 (default %d)\n"
            "  -p dB         target PSNR instead of -q\n"
            "  -s step       fixed global quantization step instead of -q (no rate control)\n"
            "  -l levels     wavelet levels (default: from the image size)\n"
            "  -f 97|53      wavelet filter (default 97)\n"
            "  -c klt|ict|none  colour transform for PPM images (default klt: per image)\n"
            "  -R r          encoder rounding offset, 0..0.5 (default 0.3)\n"
            "  -T theta      force the reconstruction offset, -0.5..0.5 (default: per band)\n"
            "  -v            print size, bpp and PSNR\n", QUALITY_DEFAULT);
    exit(2);
}

static long num(const char *s, long lo)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < lo) usage();
    return v;
}

static double real(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    if (*s == '\0' || *end != '\0') usage();
    return v;
}

int main(int argc, char **argv)
{
    lossy_default_threads();
    RawParams raw = {0, 0, 8, 1};
    int raw_given = 0, endian_given = 0, verbose = 0, modes = 0;
    long quality = QUALITY_DEFAULT;
    LossyParams p;
    lossy_defaults(&p);
    const char *in = NULL, *out = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "-q") && more) quality = num(argv[++i], 1), modes++;
        else if (!strcmp(a, "-p") && more) {
            p.target_db = real(argv[++i]), modes++;
            if (!(p.target_db > 0) || !isfinite(p.target_db)) usage();
        }
        else if (!strcmp(a, "-s") && more) {
            p.step = real(argv[++i]), modes++;
            if (!(p.step > 0)) usage();
        }
        else if (!strcmp(a, "-l") && more) p.levels = (int)num(argv[++i], 0);
        else if (!strcmp(a, "-f") && more) {
            const char *v = argv[++i];
            p.filter = !strcmp(v, "97") ? FILTER_97 : !strcmp(v, "53") ? FILTER_53 : -1;
            if (p.filter < 0) usage();
        }
        else if (!strcmp(a, "-c") && more) {
            const char *v = argv[++i];
            p.colour = !strcmp(v, "ict") ? COLOUR_ICT : !strcmp(v, "klt") ? COLOUR_KLT
                     : !strcmp(v, "none") ? COLOUR_NONE : -1;
            if (p.colour < 0) usage();
        }
        else if (!strcmp(a, "-R") && more) p.R = (float)real(argv[++i]);
        else if (!strcmp(a, "-T") && more) {
            double t = real(argv[++i]);
            if (!(t >= -0.5 && t < 0.5)) usage();
            p.theta = (int)lrint(t * THETA_SCALE);
            if (p.theta > THETA_MAX) p.theta = THETA_MAX;
        }
        else if (!strcmp(a, "-v")) verbose = 1;
        else if (!strcmp(a, "-rows") && more) raw.rows = (uint32_t)num(argv[++i], 1), raw_given = 1;
        else if (!strcmp(a, "-cols") && more) raw.cols = (uint32_t)num(argv[++i], 1), raw_given = 1;
        else if (!strcmp(a, "-bpp") && more) raw.bpp = (int)num(argv[++i], 1), raw_given = 1;
        else if (!strcmp(a, "-be")) raw.big_endian = 1, raw_given = endian_given = 1;
        else if (!strcmp(a, "-le")) raw.big_endian = 0, raw_given = endian_given = 1;
        else if (a[0] == '-' && a[1] != '\0') usage();
        else if (!in) in = a;
        else if (!out) out = a;
        else usage();
    }
    if (!in || !out || modes > 1 || quality > 100) usage();
    if (endian_given && raw.bpp != 16)
        fprintf(stderr, "warning: -be/-le only matter for 16 bpp RAW images\n");

    char err[ERRLEN];
    Image im;
    if (img_read(in, raw_given ? &raw : NULL, &im, NULL, err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    FILE *f = fopen(out, "wb");
    if (!f) {
        fprintf(stderr, "%s: cannot create file\n", out);
        img_free(&im);
        return 1;
    }
    if (p.step <= 0 && p.target_db <= 0) p.target_db = lossy_quality_db((int)quality, im.bpp);
    LossyStats st;
    int rc = lossy_encode(&im, &p, f, verbose ? &st : NULL, err);
    if (fclose(f) != 0 && !rc) rc = -1, snprintf(err, ERRLEN, "write error");
    if (rc) {
        fprintf(stderr, "%s: %s\n", out, err);
        remove(out);
    } else if (verbose) {
        if (p.step <= 0) printf("target %.4f dB, ", p.target_db);
        printf("%s: %ux%u, %d levels, step %.6g (est %.3f dB, %d estimates, %d decodes): %llu bytes, %.4f bpp, PSNR %.4f dB\n",
               in, im.cols, im.rows, st.levels, st.step, st.est_db, st.estimates, st.decodes,
               (unsigned long long)st.bytes, st.bpp, st.psnr);
    }
    img_free(&im);
    return rc ? 1 : 0;
}
