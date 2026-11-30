/*
 * img_lossy_enc - lossy image encoder.
 *
 *   img_lossy_enc [options] -s step input.pgm|input.ppm compressed
 *   img_lossy_enc [options] -s step -rows R -cols C [-bpp 8|16] [-be|-le] input.raw compressed
 *
 * M2: the global quantization step is given directly (-s). M3 replaces it by
 * -q quality (rate control on the PSNR).
 *
 *   -l N         wavelet levels (default: from the image size)
 *   -f 97|53     wavelet filter (default 97)
 *   -c ict|none  colour transform for PPM images (default ict)
 *   -R r         encoder rounding offset, 0..0.5 (default 0.4)
 *   -T theta     decoder reconstruction offset, 0..1 (default 0)
 *   -v           print size, bpp and PSNR of the decoded image
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dwt.h"
#include "lossy.h"
#include "planes.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: img_lossy_enc [options] -s step input.pgm|input.ppm compressed\n"
            "       img_lossy_enc [options] -s step -rows R -cols C [-bpp 8|16] [-be|-le] input.raw compressed\n"
            "  -s step       global quantization step (> 0)\n"
            "  -l levels     wavelet levels (default: from the image size)\n"
            "  -f 97|53      wavelet filter (default 97)\n"
            "  -c ict|none   colour transform for PPM images (default ict)\n"
            "  -R r          encoder rounding offset, 0..0.5 (default 0.4)\n"
            "  -T theta      decoder reconstruction offset, 0..1 (default 0)\n"
            "  -v            print size, bpp and PSNR\n");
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
    RawParams raw = {0, 0, 8, 1};
    int raw_given = 0, endian_given = 0, verbose = 0, step_given = 0;
    LossyParams p;
    lossy_defaults(&p);
    const char *in = NULL, *out = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "-s") && more) p.step = real(argv[++i]), step_given = 1;
        else if (!strcmp(a, "-l") && more) p.levels = (int)num(argv[++i], 0);
        else if (!strcmp(a, "-f") && more) {
            const char *v = argv[++i];
            p.filter = !strcmp(v, "97") ? FILTER_97 : !strcmp(v, "53") ? FILTER_53 : -1;
            if (p.filter < 0) usage();
        }
        else if (!strcmp(a, "-c") && more) {
            const char *v = argv[++i];
            p.colour = !strcmp(v, "ict") ? COLOUR_ICT : !strcmp(v, "none") ? COLOUR_NONE : -1;
            if (p.colour < 0) usage();
        }
        else if (!strcmp(a, "-R") && more) p.R = (float)real(argv[++i]);
        else if (!strcmp(a, "-T") && more) p.theta = (float)real(argv[++i]);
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
    if (!in || !out || !step_given) usage();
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
    LossyStats st;
    int rc = lossy_encode(&im, &p, f, verbose ? &st : NULL, err);
    if (fclose(f) != 0 && !rc) rc = -1, snprintf(err, ERRLEN, "write error");
    if (rc) {
        fprintf(stderr, "%s: %s\n", out, err);
        remove(out);
    } else if (verbose) {
        printf("%s: %ux%u, %d levels, step %g: %llu bytes, %.4f bpp, PSNR %.4f dB\n", in, im.cols, im.rows,
               st.levels, (double)(float)p.step, (unsigned long long)st.bytes, st.bpp, st.psnr);
    }
    img_free(&im);
    return rc ? 1 : 0;
}
