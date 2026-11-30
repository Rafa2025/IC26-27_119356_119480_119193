/* coefcoder.c - see coefcoder.h. */
#include <stdlib.h>
#include <string.h>

#include "coefcoder.h"

/* Encoder and decoder run the same code: Io holds either an encoder (the bit
   to code is given) or a decoder (the bit is returned). The branch always goes
   the same way, so it costs almost nothing, and the two sides cannot differ. */
typedef struct {
    RcEnc *e;
    RcDec *d;
} Io;

static inline int io_bit(Io *io, Prob *p, int bit)
{
    if (io->e) { rc_enc_bit(io->e, p, bit); return bit; }
    return rc_dec_bit(io->d, p);
}

static inline uint32_t io_direct(Io *io, uint32_t v, int n)
{
    if (io->e) { rc_enc_direct(io->e, v, n); return v; }
    return rc_dec_direct(io->d, n);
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

/* Neighbour class from the magnitudes already known in the same band. */
static inline int nctx_of(const uint8_t *mg, int w, const Band *B, int x, int y)
{
#if CTX_FLAGS & 1
    int xl = x - B->x0, yl = y - B->y0;
    const uint8_t *p = mg + (size_t)y * w + x;
    int s = 0;
    if (xl > 0) s += 2 * p[-1];
    if (xl > 1) s += p[-2];
    if (yl > 0) {
        const uint8_t *u = p - w;
        s += 2 * u[0];
        if (xl > 0) s += u[-1];
        if (xl + 1 < B->w) s += u[1];
        if (yl > 1) s += u[-w];
    }
    return nclass(s);
#else
    (void)mg; (void)w; (void)B; (void)x; (void)y;
    return 0;
#endif
}

/* LL band: MED prediction, residual coded with set group 0. */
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
            int pc = lm && lm[i] ? 3 : 0;
            int64_t r = io_value(io, S, nctx_of(mg, w, B, x, y), pc, NULL, (int64_t)q[i] - pred);
            int64_t v = pred + r;
            if (v > QUANT_MAX || v < -QUANT_MAX) return -1;
            q[i] = (int32_t)v;
            mg[i] = cap(r < 0 ? -(uint64_t)r : (uint64_t)r);
        }
    }
    return 0;
}

/* Detail band: per row of ZB x ZB blocks, first the zero-block flags of the
   whole row, then its coefficients line by line (skipping zero blocks), so
   every neighbour above and to the left is known when a coefficient is coded. */
static int code_detail(CoefCoder *cc, Io *io, ModelSet *S, const Band *B, const Band *P,
                       int32_t *q, uint8_t *mg, const uint8_t *lm, int8_t *sg)
{
    int w = cc->L->cols;
    int bw = (B->w + CC_ZB - 1) / CC_ZB, bh = (B->h + CC_ZB - 1) / CC_ZB;
    uint8_t *blk = cc->blk;
#if !(CTX_FLAGS & 2)
    P = NULL;
#endif
    for (int by = 0; by < bh; by++) {
        if (io->d && io->d->err) return -1;
        int y0 = B->y0 + by * CC_ZB, y1 = y0 + CC_ZB < B->y0 + B->h ? y0 + CC_ZB : B->y0 + B->h;
        for (int bx = 0; bx < bw; bx++) {
#if CTX_FLAGS & 8
            int x0 = B->x0 + bx * CC_ZB, x1 = x0 + CC_ZB < B->x0 + B->w ? x0 + CC_ZB : B->x0 + B->w;
            int nz = 0;
            if (io->e)
                for (int y = y0; y < y1 && !nz; y++)
                    for (int x = x0; x < x1; x++)
                        if (q[(size_t)y * w + x]) { nz = 1; break; }
            int ctx = (bx > 0 && blk[by * bw + bx - 1]) + (by > 0 && blk[(by - 1) * bw + bx]);
            if (P) {   /* the ZB/2 x ZB/2 region of the parent band */
                int pnz = 0, h2 = CC_ZB / 2;
                int py0 = P->y0 + by * h2, px0 = P->x0 + bx * h2;
                int py1 = py0 + h2 < P->y0 + P->h ? py0 + h2 : P->y0 + P->h;
                int px1 = px0 + h2 < P->x0 + P->w ? px0 + h2 : P->x0 + P->w;
                for (int y = py0; y < py1 && !pnz; y++)
                    for (int x = px0; x < px1; x++)
                        if (mg[(size_t)y * w + x]) { pnz = 1; break; }
                ctx += 3 * pnz;
            }
            blk[by * bw + bx] = (uint8_t)io_bit(io, &S->zb[ctx], nz);
#else
            blk[by * bw + bx] = 1;
#endif
        }
        for (int y = y0; y < y1; y++) {
            int yl = y - B->y0;
            for (int x = B->x0; x < B->x0 + B->w; x++) {
                int xl = x - B->x0;
                if (!blk[by * bw + xl / CC_ZB]) continue;
                size_t i = (size_t)y * w + x;
                int pc = 0;
                if (P) {
                    int px = xl >> 1, py = yl >> 1;
                    if (px >= P->w) px = P->w - 1;
                    if (py >= P->h) py = P->h - 1;
                    int pm = mg[(size_t)(P->y0 + py) * w + P->x0 + px];
                    pc = pm > 2 ? 2 : pm;
                }
                if (lm && lm[i]) pc += 3;
                Prob *sp = NULL;
#if SIGN_CTX
                int sl = xl > 0 ? sg[i - 1] : 0, su = yl > 0 ? sg[i - w] : 0;
                sp = &S->sg[B->orient][(sl + 1) * 3 + su + 1];
#endif
                int64_t v = io_value(io, S, nctx_of(mg, w, B, x, y), pc, sp, q[i]);
                if (v > QUANT_MAX || v < -QUANT_MAX) return -1;
#if SIGN_CTX
                sg[i] = (int8_t)(v > 0) - (int8_t)(v < 0);
#else
                (void)sg;
#endif
                q[i] = (int32_t)v;
                mg[i] = cap(v < 0 ? -(uint64_t)v : (uint64_t)v);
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
        const uint8_t *lm = NULL;
#if CTX_FLAGS & 4
        if (chroma) lm = cc->mag[0];
#endif
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            if (B->w == 0 || B->h == 0) continue;
            ModelSet *S = &cc->set[chroma][band_group(B)];
            int r = B->orient == BAND_LL
                  ? code_ll(cc, io, S, B, q[c], cc->mag[c], lm)
                  : code_detail(cc, io, S, B, band_parent(L, B), q[c], cc->mag[c], lm, cc->sgn[c]);
            if (r) return -1;
            /* the band's reconstruction offset, if it has a non-zero value */
            int nz = 0;
            for (int y = B->y0; y < B->y0 + B->h && !nz; y++)
                for (int x = B->x0; x < B->x0 + B->w; x++)
                    if (q[c][(size_t)y * L->cols + x]) { nz = 1; break; }
            if (nz) cc->theta[c][b] = (int)io_direct(io, (uint32_t)(cc->theta[c][b] + 128) & 0xFF, 8) - 128;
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
    size_t n = (size_t)L->rows * L->cols;
    for (int c = 0; c < L->nc; c++)
        if (!(cc->mag[c] = calloc(n ? n : 1, 1))
            || (SIGN_CTX && !(cc->sgn[c] = calloc(n ? n : 1, 1)))) { cc_free(cc); return -1; }
    size_t nb = (size_t)((L->cols + CC_ZB - 1) / CC_ZB) * ((L->rows + CC_ZB - 1) / CC_ZB);
    if (!(cc->blk = calloc(nb ? nb : 1, 1))) { cc_free(cc); return -1; }
    return 0;
}

void cc_free(CoefCoder *cc)
{
    for (int c = 0; c < 3; c++) {
        free(cc->mag[c]);
        free(cc->sgn[c]);
        cc->mag[c] = NULL;
        cc->sgn[c] = NULL;
    }
    free(cc->blk);
    cc->blk = NULL;
}

void cc_encode(CoefCoder *cc, RcEnc *e, int32_t *const q[3])
{
    Io io = {e, NULL};
    code_all(cc, &io, q);   /* cannot fail: the encoder's values are in range */
}

int cc_decode(CoefCoder *cc, RcDec *d, int32_t *const q[3])
{
    size_t n = (size_t)cc->L->rows * cc->L->cols;
    for (int c = 0; c < cc->L->nc; c++) memset(q[c], 0, n * sizeof *q[c]);
    Io io = {NULL, d};
    return code_all(cc, &io, q) || d->err ? -1 : 0;
}
