/*
 * img_lossy_dec - lossy image decoder.
 *
 *   img_lossy_dec compressed output
 *
 * The output has the format of the original (RAW with its byte order, PGM or
 * PPM). On any error the output file is not left behind.
 */
#include <stdio.h>
#include <stdlib.h>

#include "lossy.h"

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: img_lossy_dec compressed output\n");
        return 2;
    }
    lossy_default_threads();
    char err[ERRLEN];
    size_t n;
    uint8_t *data = read_all(argv[1], &n, err);
    if (!data) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    Image im;
    int rc = lossy_decode(data, n, &im, err);
    free(data);
    if (rc) {
        fprintf(stderr, "%s: %s\n", argv[1], err);
        return 1;
    }
    rc = img_write(argv[2], &im, NULL, err);   /* removes the file on error */
    img_free(&im);
    if (rc) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    return 0;
}
