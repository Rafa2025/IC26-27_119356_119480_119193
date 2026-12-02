/* coefcoder.c - see coefcoder.h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "coefcoder.h"

/* Encoder and decoder run the same code: Io holds either an encoder (the bit
   to code is given) or a decoder (the bit is returned). The branch always goes
   the same way, so it costs almost nothing, and the two sides cannot differ. */
typedef struct {
    RcEnc *e;
    RcDec *d;
    int dry;      /* RDOQ dry run: only adapt the models (e is a dummy) */
} Io;

static inline int io_bit(Io *io, Prob *p, int bit)
{
    if (io->dry) { rc_prob_update(p, bit); return bit; }
    if (io->e) { rc_enc_bit(io->e, p, bit); return bit; }
    return rc_dec_bit(io->d, p);
}

static inline uint32_t io_direct(Io *io, uint32_t v, int n)
{
    if (io->dry) return v;
    if (io->e) { rc_enc_direct(io->e, v, n); return v; }
    return rc_dec_direct(io->d, n);
}

/* Cost in bits of coding `bit` with P(0) = p / RC_PROB_ONE (RDOQ). */
#define COST_BITS 12
static float cost0[1 << COST_BITS];
static int cost_ready;

static void cost_init(void)
{
    if (cost_ready) return;
    for (int i = 0; i < (1 << COST_BITS); i++)
        cost0[i] = (float)-log2((i + 0.5) / (1 << COST_BITS));
    cost_ready = 1;
}

static inline float bit_cost(uint32_t p, int bit)
{
    uint32_t i = p >> (RC_PROB_BITS - COST_BITS);
    return cost0[bit ? (1u << COST_BITS) - 1 - i : i];
}

/* m (weighted neighbour magnitude sum) -> class 0..7 */
static const uint8_t NCLASS[15] = {0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 6, 6, 6, 6, 6};
static inline int nclass(int m) { return m >= 15 ? 7 : NCLASS[m]; }

static inline uint8_t cap(uint64_t a) { return a > CC_MAG_CAP ? CC_MAG_CAP : (uint8_t)a; }

/*
 * Code one value v (encoder) or return the decoded one. See coefcoder.h for
 * the binarization. |v| <= 2^32 + 13 by construction of the escape code.
 */
static int64_t io_value(Io *io, ModelSet *S, int nc, int pc, Prob *sp, int64_t v)
{
    uint64_t a = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
    if (!io_bit(io, &S->z[nc][pc], a != 0)) return 0;
    int neg = sp ? io_bit(io, sp, v < 0) : (int)io_direct(io, v < 0, 1);
    uint64_t m = 1;
    for (int i = 0; i < CC_NUNARY; i++) {
        if (!io_bit(io, &S->u[nc][i], a > m)) goto done;
        m++;
    }
    {   /* m == CC_ESCAPE: Exp-Golomb of n = a - CC_ESCAPE + 1 >= 1 */
        uint64_t n = a - CC_ESCAPE + 1;
        int k = io->e ? 63 - __builtin_clzll(n) : 0, i = 0;
        while (i < CC_EG_MAX && io_bit(io, &S->eg[i], i < k)) i++;
        k = i;
        uint32_t low = io_direct(io, (uint32_t)(n & ((1ull << k) - 1)), k);
        m = ((1ull << k) | low) + CC_ESCAPE - 1;
    }
done:
    return neg ? -(int64_t)m : (int64_t)m;
}

/* Model set group of a band: 0 = LL, then level 1, 2, >= 3. */
static int band_group(const Band *B)
{
    if (B->orient == BAND_LL) return 0;
    return B->level >= 3 ? 3 : B->level;
}

/* Parent: same orientation, one level coarser (NULL for the coarsest level). */
static const Band *band_parent(const Layout *L, const Band *B)
{
    for (int b = 1; b < L->nbands; b++) {
        const Band *P = &L->band[b];
        if (P->orient == B->orient && P->level == B->level + 1)
            return P->w > 0 && P->h > 0 ? P : NULL;
    }
    return NULL;
}

/* Capped magnitude of a quantized value (the contexts' unit). */
static inline int mq(int32_t v) { return v > CC_MAG_CAP ? CC_MAG_CAP : v < -CC_MAG_CAP ? CC_MAG_CAP : v < 0 ? -v : v; }
static inline int sgn(int32_t v) { return (v > 0) - (v < 0); }

/* Neighbour class of position p (xl, yl inside a band bw wide, rows `stride`
   apart), from the values already coded: read straight from the quantized
   values (detail bands; not yet coded = 0 on both sides) or from the LL
   band's residual magnitudes. */
#define NCTX_BODY(GET)                                          \
    int s = 0;                                                  \
    if (xl > 0) s += 2 * GET(p[-1]);                            \
    if (xl > 1) s += GET(p[-2]);                                \
    if (yl > 0) {                                               \
        s += 2 * GET(p[-stride]);                               \
        if (xl > 0) s += GET(p[-stride - 1]);                   \
        if (xl + 1 < bw) s += GET(p[-stride + 1]);              \
        if (yl > 1) s += GET(p[-2 * stride]);                   \
    }                                                           \
    return nclass(s);

static inline int nctx_q(const int32_t *p, size_t stride, int xl, int yl, int bw)
{
#if CTX_FLAGS & 1
    NCTX_BODY(mq)
#else
    (void)p; (void)stride; (void)xl; (void)yl; (void)bw;
    return 0;
#endif
}

#define ID(v) (v)
static inline int nctx_u8(const uint8_t *p, size_t stride, int xl, int yl, int bw)
{
#if CTX_FLAGS & 1
    NCTX_BODY(ID)
#else
    (void)p; (void)stride; (void)xl; (void)yl; (void)bw;
    return 0;
#endif
}

/* B2 experiment: stripe of block row by in a band of bh block rows, and the
   first block row of stripe k. */
static inline int stripe_of(int by, int bh) { return (int)((long)by * STRIPES / bh); }
static inline int stripe_start(int k, int bh) { return (int)(((long)k * bh + STRIPES - 1) / STRIPES); }

/* LL band: MED prediction, residual coded with set group 0. mg: this
   component's residual magnitudes (B->w x B->h), lm: the luma component's, or NULL. */
static int code_ll(CoefCoder *cc, Io *io, ModelSet *S, const Band *B, int32_t *q,
                   uint8_t *mg, const uint8_t *lm)
{
    int w = cc->L->cols;
    for (int y = B->y0; y < B->y0 + B->h; y++) {
        if (io->d && io->d->err) return -1;
        for (int x = B->x0; x < B->x0 + B->w; x++) {
            size_t i = (size_t)y * w + x;
            int64_t pred;
            if (y == B->y0) pred = x == B->x0 ? 0 : q[i - 1];
            else if (x == B->x0) pred = q[i - w];
            else {
                int64_t a = q[i - 1], b = q[i - w], c = q[i - w - 1];
                int64_t mx = a > b ? a : b, mn = a < b ? a : b;
                pred = c >= mx ? mn : c <= mn ? mx : a + b - c;
            }
            size_t j = (size_t)(y - B->y0) * B->w + (x - B->x0);
            int pc = lm && lm[j] ? 3 : 0;
            int64_t r = io_value(io, S, nctx_u8(mg + j, B->w, x - B->x0, y - B->y0, B->w), pc, NULL,
                                 (int64_t)q[i] - pred);
            int64_t v = pred + r;
            if (v > QUANT_MAX || v < -QUANT_MAX) return -1;
            q[i] = (int32_t)v;
            mg[j] = cap(r < 0 ? -(uint64_t)r : (uint64_t)r);
        }
    }
    return 0;
}

/* RDOQ of a whole zero block (mode 4): if it holds only values +-1, compare
   the error of zeroing them all with the bits of coding the block (its flag,
   each value's zero flag, sign and first unary bit, with the neighbour class
   of an empty neighbourhood) against one "empty" flag. */
static void rdo_block(CoefCoder *cc, ModelSet *S, const Band *P, int32_t *q,
                      const Band *B, int x0, int x1, int y0, int y1, int zctx, int *nz)
{
    int w = cc->L->cols;
    double dd = 0, bits = bit_cost(S->zb[zctx].p, 1) - bit_cost(S->zb[zctx].p, 0);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            size_t i = (size_t)y * w + x;
            int pc = 0;
            if (P) {
                int px = (x - B->x0) >> 1, py = (y - B->y0) >> 1;
                if (px >= P->w) px = P->w - 1;
                if (py >= P->h) py = P->h - 1;
                int pm = mq(q[(size_t)(P->y0 + py) * w + P->x0 + px]);
                pc = pm > 2 ? 2 : pm;
            }
            if (cc->rdo_lum && cc->rdo_lum[i]) pc += 3;
            if (q[i] > 1 || q[i] < -1) return;
            if (!q[i]) { bits += bit_cost(S->z[0][pc].p, 0); continue; }
            float u = fabsf(cc->rdo_cur[i]) * cc->rdo_inv, e = u - cc->rdo_t1;
            dd += (double)u * u - (double)e * e;
            bits += bit_cost(S->z[0][pc].p, 1) + 1.0 + bit_cost(S->u[0][0].p, 0);
        }
    if (dd < cc->rdo_lambda * bits) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) q[(size_t)y * w + x] = 0;
        *nz = 0;
    }
}

/* Detail band: per row of ZB x ZB blocks, first the zero-block flags of the
   whole row, then its coefficients line by line (skipping zero blocks), so
   every neighbour above and to the left is known when a coefficient is coded.
   All contexts read the quantized values: q of this component (neighbours,
   signs, the parent band) and lq of the luma component (chroma only, else
   NULL). Positions not coded yet are 0 in the decoder; the encoder only reads
   positions already coded, so both see the same values. */
static int code_detail(CoefCoder *cc, Io *io, ModelSet *S0, const Band *B, const Band *P,
                       int32_t *q, const int32_t *lq)
{
    int w = cc->L->cols;
    int bw = (B->w + CC_ZB - 1) / CC_ZB, bh = (B->h + CC_ZB - 1) / CC_ZB;
    uint8_t *blk = cc->blk;
#if !(CTX_FLAGS & 2)
    P = NULL;
#endif
    int pbh = P ? (P->h + CC_ZB - 1) / CC_ZB : 1;
    for (int by = 0; by < bh; by++) {
        if (io->d && io->d->err) return -1;
        int k = stripe_of(by, bh);
        ModelSet *S = S0 + (size_t)k * (sizeof cc->set[0] / sizeof(ModelSet));   /* this stripe's models */
        int sby = stripe_start(k, bh);                  /* first block row of the stripe */
        int sy0 = B->y0 + sby * CC_ZB;                  /* its first pixel row */
        int y0 = B->y0 + by * CC_ZB, y1 = y0 + CC_ZB < B->y0 + B->h ? y0 + CC_ZB : B->y0 + B->h;
        for (int bx = 0; bx < bw; bx++) {
#if CTX_FLAGS & 8
            int x0 = B->x0 + bx * CC_ZB, x1 = x0 + CC_ZB < B->x0 + B->w ? x0 + CC_ZB : B->x0 + B->w;
            int nz = 0;
            if (io->e)
                for (int y = y0; y < y1 && !nz; y++)
                    for (int x = x0; x < x1; x++)
                        if (q[(size_t)y * w + x]) { nz = 1; break; }
            int ctx = (bx > 0 && blk[by * bw + bx - 1]) + (by > sby && blk[(by - 1) * bw + bx]);
            if (P) {   /* the ZB/2 x ZB/2 region of the parent band */
                int pnz = 0, h2 = CC_ZB / 2;
                int py0 = P->y0 + by * h2, px0 = P->x0 + bx * h2;
                int py1 = py0 + h2 < P->y0 + P->h ? py0 + h2 : P->y0 + P->h;
                int px1 = px0 + h2 < P->x0 + P->w ? px0 + h2 : P->x0 + P->w;
                for (int y = py0; y < py1 && !pnz; y++) {
                    if (STRIPES > 1 && stripe_of((y - P->y0) / CC_ZB, pbh) != k) continue;
                    for (int x = px0; x < px1; x++)
                        if (q[(size_t)y * w + x]) { pnz = 1; break; }
                }
                ctx += 3 * pnz;
            }
            if ((RDOQ_MODE & 4) && cc->rdo_lambda > 0 && nz) rdo_block(cc, S, P, q, B, x0, x1, y0, y1, ctx, &nz);
            blk[by * bw + bx] = (uint8_t)io_bit(io, &S->zb[ctx], nz);
#else
            blk[by * bw + bx] = 1;
#endif
        }
        for (int y = y0; y < y1; y++) {
            int yl = y - B->y0, ys = y - sy0;           /* ys: row inside the stripe */
            for (int x = B->x0; x < B->x0 + B->w; x++) {
                int xl = x - B->x0;
                if (!blk[by * bw + xl / CC_ZB]) continue;
                size_t i = (size_t)y * w + x;
                int pc = 0;
                if (P) {
                    int px = xl >> 1, py = yl >> 1;
                    if (px >= P->w) px = P->w - 1;
                    if (py >= P->h) py = P->h - 1;
                    int pm = (STRIPES > 1 && stripe_of(py / CC_ZB, pbh) != k)
                           ? 0 : mq(q[(size_t)(P->y0 + py) * w + P->x0 + px]);
                    pc = pm > 2 ? 2 : pm;
                }
                if (lq && lq[i]) pc += 3;
                Prob *sp = NULL;
#if SIGN_CTX
                int sl = xl > 0 ? sgn(q[i - 1]) : 0, su = ys > 0 ? sgn(q[i - w]) : 0;
                sp = &S->sg[B->orient][(sl + 1) * 3 + su + 1];
#endif
                int nctx = nctx_q(q + i, (size_t)w, xl, ys, B->w);
                if (cc->rdo_lambda > 0 && (q[i] == 1 || q[i] == -1)) {
                    float u = fabsf(cc->rdo_cur[i]) * cc->rdo_inv, e = u - cc->rdo_t1;
                    double dd = (double)u * u - (double)e * e;     /* error added by 0, in step^2 */
                    double bits = bit_cost(S->z[nctx][pc].p, 1) - bit_cost(S->z[nctx][pc].p, 0)
                                + (sp ? bit_cost(sp->p, q[i] < 0) : 1.0) + bit_cost(S->u[nctx][0].p, 0);
                    if (dd < cc->rdo_lambda * bits) q[i] = 0;
                } else if ((RDOQ_MODE & 2) && cc->rdo_lambda > 0 && (q[i] == 2 || q[i] == -2)) {
                    float u = fabsf(cc->rdo_cur[i]) * cc->rdo_inv;
                    float e1 = u - cc->rdo_t1, e2 = e1 - 1.0f;
                    double dd = (double)e1 * e1 - (double)e2 * e2;     /* error added by |q| 2 -> 1 */
                    double bits = bit_cost(S->u[nctx][0].p, 1) + bit_cost(S->u[nctx][1].p, 0)
                                - bit_cost(S->u[nctx][0].p, 0);
                    if (dd < cc->rdo_lambda * bits) q[i] = q[i] > 0 ? 1 : -1;
                }
                int64_t v = io_value(io, S, nctx, pc, sp, q[i]);
                if (v > QUANT_MAX || v < -QUANT_MAX) return -1;
                q[i] = (int32_t)v;
            }
        }
    }
    return 0;
}

static int code_all(CoefCoder *cc, Io *io, int32_t *const q[3])
{
    const Layout *L = cc->L;
    for (int c = 0; c < L->nc; c++) {
        int chroma = c > 0;
        const uint8_t *llm = NULL;      /* luma: LL residual magnitudes, quantized values */
        const int32_t *lq = NULL;
#if CTX_FLAGS & 4
        if (chroma) { llm = cc->llmag[0]; lq = q[0]; }
#endif
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            if (B->w == 0 || B->h == 0) continue;
            ModelSet *S = &cc->set[0][chroma][band_group(B)];   /* stripe 0; code_detail picks its stripe */
            if (cc->rdo_lambda > 0) {
                cc->rdo_lum = lq;
                cc->rdo_cur = cc->rdo_coef[c];
                cc->rdo_inv = 1.0f / cc->rdo_step[c][b];
                cc->rdo_t1 = 1.0f + theta_value(cc->theta[c][b]);
            }
            int r = B->orient == BAND_LL
                  ? code_ll(cc, io, S, B, q[c], cc->llmag[c], llm)
                  : code_detail(cc, io, S, B, band_parent(L, B), q[c], lq);
            if (r) return -1;
            /* the band's reconstruction offset, if it has a non-zero value */
            int nz = 0;
            for (int y = B->y0; y < B->y0 + B->h && !nz; y++)
                for (int x = B->x0; x < B->x0 + B->w; x++)
                    if (q[c][(size_t)y * L->cols + x]) { nz = 1; break; }
            if (nz) cc->theta[c][b] = (int)io_direct(io, (uint32_t)(cc->theta[c][b] - THETA_MIN) & (THETA_SCALE - 1),
                                                     THETA_BITS) + THETA_MIN;
            else cc->theta[c][b] = 0;
        }
    }
    return 0;
}

int cc_init(CoefCoder *cc, const Layout *L)
{
    memset(cc, 0, sizeof *cc);
    cc->L = L;
    /* ModelSet holds only Prob arrays, so the sets are one array of Prob */
    rc_prob_init((Prob *)cc->set, sizeof cc->set / sizeof(Prob));
    size_t n = (size_t)L->band[0].w * L->band[0].h;     /* the LL band */
    for (int c = 0; c < L->nc; c++)
        if (!(cc->llmag[c] = calloc(n ? n : 1, 1))) { cc_free(cc); return -1; }
    size_t nb = (size_t)((L->cols + CC_ZB - 1) / CC_ZB) * ((L->rows + CC_ZB - 1) / CC_ZB);
    if (!(cc->blk = calloc(nb ? nb : 1, 1))) { cc_free(cc); return -1; }
    return 0;
}

void cc_free(CoefCoder *cc)
{
    for (int c = 0; c < 3; c++) {
        free(cc->llmag[c]);
        cc->llmag[c] = NULL;
    }
    free(cc->blk);
    cc->blk = NULL;
}

/* Back to the state after cc_init: models at 1/2, nothing decoded. */
static void cc_reset(CoefCoder *cc)
{
    rc_prob_init((Prob *)cc->set, sizeof cc->set / sizeof(Prob));
    size_t n = (size_t)cc->L->band[0].w * cc->L->band[0].h;
    for (int c = 0; c < cc->L->nc; c++) memset(cc->llmag[c], 0, n);
}

void cc_encode(CoefCoder *cc, RcEnc *e, int32_t *const q[3])
{
    if (cc->dirty) cc_reset(cc);
    cc->dirty = 1;
    Io io = {e, NULL, 0};
    code_all(cc, &io, q);   /* cannot fail: the encoder's values are in range */
}

int cc_rdoq(CoefCoder *cc, int32_t *const q[3], float *const coef[3],
            const float step[3][3 * DWT_MAX_LEVELS + 1], double k)
{
    static RcEnc dummy;         /* never used: io.e only marks the encoder side */
    RcEnc *e = &dummy;
    cost_init();
    if (cc->dirty) cc_reset(cc);
    cc->dirty = 1;
    cc->rdo_lambda = k * 2 * log(2.0) / 12;
    cc->rdo_coef = coef;
    cc->rdo_step = step;
    Io io = {e, NULL, 1};
    code_all(cc, &io, q);
    cc->rdo_lambda = 0;
    return 0;
}

int cc_decode(CoefCoder *cc, RcDec *d, int32_t *const q[3])
{
    size_t n = (size_t)cc->L->rows * cc->L->cols;
    for (int c = 0; c < cc->L->nc; c++) memset(q[c], 0, n * sizeof *q[c]);
    Io io = {NULL, d, 0};
    return code_all(cc, &io, q) || d->err ? -1 : 0;
}
