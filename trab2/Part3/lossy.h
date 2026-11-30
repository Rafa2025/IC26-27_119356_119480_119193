/*
 * lossy.h - the lossy codec: image <-> compressed file.
 *
 * FILE FORMAT (all integers little-endian)
 *   0  "IC3W"          magic
 *   4  u8  version     1
 *   5  u8  kind        KIND_RAW / KIND_PGM / KIND_PPM (the output is written in the same format)
 *   6  u8  bpp         8 or 16
 *   7  u8  big_endian  byte order of 16-bit RAW samples
 *   8  u8  channels    1 or 3
 *   9  u8  colour      COLOUR_NONE / COLOUR_ICT
 *  10  u8  filter      FILTER_97 / FILTER_53
 *  11  u8  levels      wavelet levels
 *  12  u32 rows
 *  16  u32 cols
 *  20  u32 maxval
 *  24  f32 step        global quantization step
 *  28  f32 theta       reconstruction offset
 *  32  u32 crc         CRC-32 of the decoded samples (each as 2 little-endian bytes):
 *                      the encoder computes it on the image it rebuilt itself, the
 *                      decoder checks it, so any damage that changes the output is caught
 *  36  range-coder stream of all coefficients (coefcoder.h), to the end of the file
 *
 * The PNM header of the output is generated ("P5"/"P6", size, maxval):
 * comments of the original are not kept.
 */
#ifndef LOSSY_H
#define LOSSY_H

#include <stdint.h>
#include <stdio.h>

#include "imgfile.h"

#define LOSSY_HEADER 36

typedef struct {
    double step;       /* global quantization step (> 0) */
    float  R;          /* encoder rounding offset (dead zone) */
    float  theta;      /* decoder reconstruction offset */
    int    levels;     /* -1 = default for the image size */
    int    filter;     /* FILTER_97 / FILTER_53 */
    int    colour;     /* COLOUR_ICT / COLOUR_NONE (colour images only) */
} LossyParams;

typedef struct {
    uint64_t bytes;    /* size of the compressed file */
    double   bpp;      /* bits per pixel (8 * bytes / (rows * cols)) */
    double   psnr;     /* of the decoded image, as img_cmp computes it */
    int      levels;
} LossyStats;

void lossy_defaults(LossyParams *p);

/* Compress im into f. st may be NULL. Returns 0 or -1 (err filled). */
int lossy_encode(const Image *im, const LossyParams *p, FILE *f, LossyStats *st, char *err);

/* Decode a whole compressed file. Returns 0 or -1 (err filled); im is then
   ready for img_write. */
int lossy_decode(const uint8_t *data, size_t n, Image *im, char *err);

#endif /* LOSSY_H */
