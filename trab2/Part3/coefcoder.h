/*
 * coefcoder.h - context-adaptive coding of the quantized wavelet coefficients.
 *
 * The only file that knows the statistics of the coefficients. Order:
 * component by component, subband by subband from coarse to fine (LL first),
 * so the parent of every detail coefficient and, for Cb/Cr, the luma
 * coefficient at the same position are already known to the decoder.
 *
 * LL band: each value q is predicted from its decoded neighbours with the MED
 * predictor (as in JPEG-LS) and the residual q - pred is coded.
 *
 * Detail bands: the band is cut into ZB x ZB blocks, coded in raster order.
 * Each block first gets one "all zero?" flag (context: left block, upper block,
 * and the 2x2-times-smaller region of the parent band). Non-zero blocks code
 * their coefficients in raster order.
 *
 * A value v (coefficient or LL residual) is binarized as in the audio codec:
 *   1. v == 0 ?                   model Z[set][nctx][pctx]
 *   2. sign                       model SG[set][orientation][signs of L, U] (LL: direct bit)
 *   3. |v| > 1 ? ... |v| > 14 ?   model U[set][nctx][i]  (unary, stops at "no")
 *   4. |v| >= 15: |v| - 15        Exp-Golomb: prefix model EG[set][i], suffix direct
 *
 * Contexts, from values already decoded (so no side information):
 *   nctx  class of m = 2|L| + 2|U| + |UL| + |UR| + |L2| + |U2| (neighbours in
 *         the same band; anything not decoded yet counts as 0), 8 classes
 *         0, 1, 2, 3-4, 5-6, 7-9, 10-14, 15+;
 *   pctx  parent magnitude class (0, 1, 2+), plus 3 if this is a chroma
 *         component and the luma coefficient at the same position is non-zero.
 * Model sets: (luma | chroma) x (LL | level 1 | level 2 | level >= 3).
 *
 * After each band that has a non-zero value, its reconstruction offset code
 * (quant.h, -128..127) follows as 8 direct bits; empty bands send nothing.
 *
 * Encoder and decoder share the context code and keep the same "magnitudes
 * decoded so far" planes, so they cannot drift apart.
 */
#ifndef COEFCODER_H
#define COEFCODER_H

#include <stdint.h>

#include "quant.h"
#include "rangecoder.h"

/* Compile-time experiment switches (decision X6): bit 0 neighbours, bit 1 parent,
   bit 2 luma for chroma, bit 3 zero-block flags. */
#ifndef CTX_FLAGS
#define CTX_FLAGS 15
#endif

/* Experiment X9: 1 = code the sign of detail coefficients with a model chosen
   by the signs of the left and upper neighbours (3 x 3) and the band
   orientation (default: -1.7% BD-rate); 0 = direct bit. */
#ifndef SIGN_CTX
#define SIGN_CTX 1
#endif

#define CC_NCTX    8
#define CC_PCTX    6
#define CC_NUNARY  14
#define CC_ESCAPE  15
#define CC_EG_MAX  31
#define CC_ZB      8      /* zero-block size */
#define CC_MAG_CAP 15

typedef struct {
    Prob z[CC_NCTX][CC_PCTX];
    Prob u[CC_NCTX][CC_NUNARY];
    Prob eg[CC_EG_MAX + 1];
    Prob zb[8];
    Prob sg[4][9];
} ModelSet;

typedef struct {
    const Layout *L;
    ModelSet set[2][4];
    uint8_t *mag[3];      /* per component, rows x cols: capped |value| decoded so far */
    uint8_t *blk;         /* zero-block flags of the current band */
    int8_t *sgn[3];       /* SIGN_CTX: sign (-1, 0, 1) of each value decoded so far */
    int theta[3][3 * DWT_MAX_LEVELS + 1];   /* offset code per component and band
                                               (encoder: input; decoder: output, 0 if empty) */
} CoefCoder;

int  cc_init(CoefCoder *cc, const Layout *L);   /* 0, or -1 if out of memory */
void cc_free(CoefCoder *cc);

/* q[c] are full planes (rows x cols, Mallat layout) of quantized values. */
void cc_encode(CoefCoder *cc, RcEnc *e, int32_t *const q[3]);

/* Fills q[c]. Returns 0, or -1 if the data cannot come from the encoder; the
   caller also checks d->err (truncated stream). */
int  cc_decode(CoefCoder *cc, RcDec *d, int32_t *const q[3]);

#endif /* COEFCODER_H */
