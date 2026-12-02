/*
 * dwt.h - 2-D discrete wavelet transform by lifting (float), any image size.
 *
 * Filters: CDF 9/7 (the codec's choice) and LeGall 5/3 (kept for comparison).
 * Each 1-D step splits n samples into ceil(n/2) low-pass and floor(n/2)
 * high-pass coefficients, with whole-sample symmetric extension at both ends;
 * a length-1 signal is left as it is. The 2-D transform filters the rows, then
 * the columns, and repeats on the low-low band (Mallat layout, in place):
 *
 *   +----+----+---------+
 *   | LL | HL |         |      HL = high horizontally, low vertically
 *   +----+----+   HL1   |      LH = low horizontally, high vertically
 *   | LH | HH |         |      HH = high in both
 *   +----+----+---------+      level 1 = finest
 *   |   LH1   |   HH1   |
 *   +---------+---------+
 *
 * Scaling: 9/7 uses low *= sqrt(2)/K, high *= K/sqrt(2), and 5/3 low *= sqrt(2),
 * high *= 1/sqrt(2), so both are close to orthonormal. They are not exactly
 * orthonormal, so the energy of every subband's synthesis basis (dwt_gain) is
 * measured once and used to weight quantization errors.
 */
#ifndef DWT_H
#define DWT_H

enum { FILTER_97 = 0, FILTER_53 = 1 };
enum { BAND_LL = 0, BAND_HL = 1, BAND_LH = 2, BAND_HH = 3 };

#define DWT_MAX_LEVELS 12

typedef struct {
    int x0, y0, w, h;   /* position and size in the coefficient plane */
    int level;          /* 1 = finest; the LL band has level = number of levels */
    int orient;         /* BAND_LL, BAND_HL, BAND_LH or BAND_HH */
} Band;

/* Forward / inverse transform of the w x h plane a (row stride = w). */
void dwt_forward(float *a, int w, int h, int levels, int filter);
void dwt_inverse(float *a, int w, int h, int levels, int filter);

/* Largest number of levels that still splits both dimensions (or one, if the
   other is 1), capped at DWT_MAX_LEVELS. */
int dwt_max_levels(int w, int h);

/* Subbands in coding order, coarse to fine: LL, then HL, LH, HH of the coarsest
   level down to level 1. Fills out (3 * levels + 1 entries) and returns the count.
   Bands with zero width or height are included (with w or h = 0). */
int dwt_bands(int w, int h, int levels, Band *out);

/* Synthesis energy of one coefficient of subband (level, orient): the squared
   error a unit error in that coefficient causes in the image. */
double dwt_gain(int filter, int level, int orient);

/* The 1-D gain the table of dwt_gain holds (hi: 0 low band, 1 high band),
   measured again (slow; for test_dwt). */
double dwt_gain_measured(int filter, int level, int hi);

#endif /* DWT_H */
