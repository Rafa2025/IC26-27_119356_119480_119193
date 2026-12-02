/*
 * planes.h - image samples <-> float component planes.
 *
 * Forward: samples (uint16, interleaved) -> level shift (subtract the middle of
 * the range) -> ICT for colour images -> one float plane per component.
 * Backward: the reverse, then round to the nearest integer and clamp to
 * [0, maxval]. Images are read and written by Part 2's imgfile.c.
 */
#ifndef PLANES_H
#define PLANES_H

#include <stdint.h>

#include "imgfile.h"

enum { COLOUR_NONE = 0, COLOUR_ICT = 1, COLOUR_KLT = 2 };

typedef struct {
    int rows, cols;
    int nc;            /* components: 1 or 3 */
    int colour;        /* COLOUR_NONE, COLOUR_ICT or COLOUR_KLT */
    float klt[3][3];   /* COLOUR_KLT: the forward matrix (colour.h) */
    uint32_t maxval;   /* largest sample value of the output */
    float *c[3];       /* nc planes of rows * cols floats */
} Planes;

/* Returns 0, or -1 if out of memory. colour is ignored for 1-component images. */
int planes_from_image(const Image *im, int colour, Planes *p);

/* Allocate empty planes (all zero). Returns 0 or -1. */
int planes_alloc(Planes *p, int rows, int cols, int nc, int colour, uint32_t maxval);

/* Inverse colour + level shift, round and clamp into out (rows*cols*nc samples,
   interleaved). The planes are modified (the colour transform is undone in place). */
void planes_to_samples(Planes *p, uint16_t *out);

void planes_free(Planes *p);

/* Compare the planes with the original samples without making the decoded
   image (decision B1): undo the colour transform in place, then return the
   sum of squared differences of the rounded, clamped samples (integer: the
   same for any thread count). */
uint64_t planes_compare(Planes *p, const uint16_t *orig);

/* After planes_compare: *crc = CRC-32 of the rounded, clamped samples (as
   lossy.h defines it), one row at a time. Returns 0, or -1 if out of memory. */
int planes_crc(const Planes *p, uint32_t *crc);

/* PSNR from a sum of squared errors over n samples (img_cmp's definition). */
double psnr_from_se(uint64_t se, uint64_t n, int bpp);

/* PSNR as img_cmp computes it: peak = 2^bpp - 1, one MSE over all samples.
   Returns INFINITY when the images are equal. */
double psnr_samples(const uint16_t *a, const uint16_t *b, uint64_t n, int bpp);

#endif /* PLANES_H */
