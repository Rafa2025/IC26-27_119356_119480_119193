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
 * (quant.h, THETA_MIN..THETA_MAX) follows as THETA_BITS direct bits; empty
 * bands send nothing.
 *
 * Encoder and decoder share the context code. The contexts of the detail
 * bands read the quantized values directly (the decoder's are 0 until
 * decoded; the encoder only looks at positions already coded), so no extra
 * planes are needed (decision B1); the LL band keeps its residual
 * magnitudes in a buffer of its own size.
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
#ifndef CC_NUNARY
#define CC_NUNARY  14     /* unary bits before the escape (experiment C: 8 / 14 / 20) */
#endif
#define CC_ESCAPE  (CC_NUNARY + 1)
#define CC_EG_MAX  31
#ifndef CC_ZB
#define CC_ZB      8      /* zero-block size (experiment A8: 4 / 8 / 16) */
#endif
#define CC_MAG_CAP 15

typedef struct {
    Prob z[CC_NCTX][CC_PCTX];
    Prob u[CC_NCTX][CC_NUNARY];
    Prob eg[CC_EG_MAX + 1];
    Prob zb[8];
    Prob sg[4][9];
} ModelSet;

/* Experiment A1: rate-distortion optimised quantization. Before coding, a dry
   run of the coder (same contexts, same adapting models, no output) decides
   for every value +-1 of a detail band whether it is cheaper as 0: it becomes 0
   when the error added, (u^2 - (u - 1 - theta)^2) * step^2 with u = |c| / step_b,
   is smaller than lambda times the bits saved (zero flag, sign, first unary
   bit), lambda = RDOQ_K * (2 ln 2 / 12) * step^2 (the high-rate slope of
   D(R) at D = step^2 / 12). Greedy, in coding order, so later contexts see the
   decisions. RDOQ_K = 0: off. Default K = 1, mode 7 (experiments A1, A1b:
   -1.9 % BD-rate; costs encoder time, the decoder is unchanged). */
#ifndef RDOQ_K
#define RDOQ_K 1
#endif
/* RDOQ decisions (bits): 1 = +-1 -> 0; 2 = also |q| = 2 -> 1; 4 = also a whole
   zero block (blocks holding only +-1 values: all of them -> 0, saving the
   block's zero flags as well). */
#ifndef RDOQ_MODE
#define RDOQ_MODE 7
#endif

/* Experiment B2 (cost of parallel decoding): every detail band is cut into
   STRIPES horizontal stripes of whole zero-block rows; each stripe has its own
   models and no context reads across a stripe border (neighbours above,
   signs, zero-block flags, the parent), as N independent streams would.
   Still one stream (the format is unchanged): this only measures the bits.
   1 = off. */
#ifndef STRIPES
#define STRIPES 1
#endif

typedef struct {
    const Layout *L;
    ModelSet set[STRIPES][2][4];
    uint8_t *llmag[3];    /* per component: capped |residual| of the LL band (the
                             detail bands' contexts read the quantized values) */
    uint8_t *blk;         /* zero-block flags of the current band */
    int theta[3][3 * DWT_MAX_LEVELS + 1];   /* offset code per component and band
                                               (encoder: input; decoder: output, 0 if empty) */
    int dirty;                              /* models / planes used since cc_init */
    /* RDOQ dry run only (rdo_lambda > 0) */
    double rdo_lambda;
    float *const *rdo_coef;                 /* transformed planes */
    const float (*rdo_step)[3 * DWT_MAX_LEVELS + 1];
    const float *rdo_cur;                   /* plane of the component being coded */
    const int32_t *rdo_lum;                 /* luma quantized values (chroma), or NULL */
    float rdo_inv, rdo_t1;                  /* 1 / step_b and 1 + theta of the band */
} CoefCoder;

int  cc_init(CoefCoder *cc, const Layout *L);   /* 0, or -1 if out of memory */
void cc_free(CoefCoder *cc);

/* q[c] are full planes (rows x cols, Mallat layout) of quantized values. */
void cc_encode(CoefCoder *cc, RcEnc *e, int32_t *const q[3]);

/* RDOQ (see RDOQ_K): change values +-1 of q to 0 where that is cheaper.
   step[c][b] = band steps, theta = the offset codes before the decisions
   (the caller recomputes them afterwards). Leaves the coder ready for cc_encode. */
int  cc_rdoq(CoefCoder *cc, int32_t *const q[3], float *const coef[3],
             const float step[3][3 * DWT_MAX_LEVELS + 1], double k);

/* Fills q[c]. Returns 0, or -1 if the data cannot come from the encoder; the
   caller also checks d->err (truncated stream). */
int  cc_decode(CoefCoder *cc, RcDec *d, int32_t *const q[3]);

#endif /* COEFCODER_H */
