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
 *   9  u8  colour      COLOUR_NONE / COLOUR_ICT / COLOUR_KLT (then 36 bytes of matrix follow)
 *  10  u8  filter      FILTER_97 / FILTER_53
 *  11  u8  levels      wavelet levels
 *  12  u32 rows
 *  16  u32 cols
 *  20  u32 maxval
 *  24  f32 step        global quantization step
 *  28  u32 crc         CRC-32 of the decoded samples (each as 2 little-endian bytes):
 *                      the encoder computes it on the image it rebuilt itself, the
 *                      decoder checks it, so any damage that changes the output is caught
 *  32  range-coder stream of all coefficients and of the per-band
 *      reconstruction offsets (coefcoder.h), to the end of the file
 *
 * The PNM header of the output is generated ("P5"/"P6", size, maxval):
 * comments of the original are not kept.
 */
#ifndef LOSSY_H
#define LOSSY_H

#include <stdint.h>
#include <stdio.h>

#include "imgfile.h"

#define LOSSY_HEADER 32
#define KLT_BYTES    36     /* COLOUR_KLT only: the 3x3 matrix as float32, row by row, after the header */

/* Quality 1..100 -> target PSNR (decision L10), linear in dB between
   P_min = 28 + 20 log10(peak / 255) at q = 1 and P_max = 10 log10(12 peak^2) - 9
   at q = 100. 8 bits: 28.0 .. 49.9 dB; 16 bits: 76.2 .. 98.1 dB. */
#define QUALITY_DEFAULT 75
double lossy_quality_db(int quality, int bpp);

typedef struct {
    double step;       /* > 0: use this global step (no rate control) */
    double target_db;  /* otherwise: smallest file with PSNR >= target_db */
    float  R;          /* encoder rounding offset (dead zone) */
    int    theta;      /* THETA_AUTO (per-band centroid) or a forced offset code (quant.h) */
    int    levels;     /* -1 = default for the image size */
    int    filter;     /* FILTER_97 / FILTER_53 */
    int    colour;     /* COLOUR_ICT / COLOUR_KLT / COLOUR_NONE (colour images only) */
} LossyParams;

typedef struct {
    uint64_t bytes;    /* size of the compressed file */
    double   bpp;      /* bits per pixel (8 * bytes / (rows * cols)) */
    double   psnr;     /* of the decoded image, as img_cmp computes it */
    double   step;     /* global step used */
    double   est_db;   /* PSNR estimated from the coefficients at that step */
    int      levels;
    int      decodes;  /* real reconstructions made by the rate control */
    int      estimates;/* coefficient-domain estimates made by the rate control */
} LossyStats;

void lossy_defaults(LossyParams *p);

/* Use at most LOSSY_THREADS threads unless OMP_NUM_THREADS is set (decision
   T1: on the 16-core hybrid test machine 4 threads are fastest; more only
   wait for the slow cores and spin). Same output for any thread count. */
#define LOSSY_THREADS 4
void lossy_default_threads(void);

/* Compress im into f. st may be NULL. Returns 0 or -1 (err filled). */
int lossy_encode(const Image *im, const LossyParams *p, FILE *f, LossyStats *st, char *err);

/* Decode a whole compressed file. Returns 0 or -1 (err filled); im is then
   ready for img_write. */
int lossy_decode(const uint8_t *data, size_t n, Image *im, char *err);

#endif /* LOSSY_H */
