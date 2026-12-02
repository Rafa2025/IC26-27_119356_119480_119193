/* dwt.c - see dwt.h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "dwt.h"

/* A lifting scheme: steps alternate predict (odd samples from their two even
   neighbours) and update (even samples from their two odd neighbours), then
   the even (low) samples are scaled by klo and the odd (high) ones by khi. */
typedef struct {
    int nsteps;
    float c[4];
    float klo, khi;
} Lifting;

#define SQRT2 1.41421356237309505f
#define K97   1.230174104914001f

static const Lifting LIFT[2] = {
    [FILTER_97] = {4, {-1.586134342059924f, -0.052980118572961f, 0.882911075530934f,
                       0.443506852043971f}, SQRT2 / K97, K97 / SQRT2},
    [FILTER_53] = {2, {-0.5f, 0.25f, 0.0f, 0.0f}, SQRT2, 1.0f / SQRT2},
};

/* Columns are transformed in strips of this many columns: the lifting steps
   then run along whole rows of the strip, which is cache friendly. */
#define STRIP 32

/* ------------------------------------------------------------------ */
/* 1-D lifting on one contiguous line                                  */
/* ------------------------------------------------------------------ */

/* Mirror rules (whole-sample symmetric extension): x[-1] = x[1], x[n] = x[n-2]. */
static void lift_line(float *x, int n, const Lifting *L, int inverse)
{
    if (n < 2) return;
    if (inverse)
        for (int i = 0; i < n; i++) x[i] /= (i & 1) ? L->khi : L->klo;
    for (int k = 0; k < L->nsteps; k++) {
        int s = inverse ? L->nsteps - 1 - k : k;
        float c = inverse ? -L->c[s] : L->c[s];
        if ((s & 1) == 0) {                         /* predict odd samples */
            for (int i = 1; i < n; i += 2) {
                float r = (i + 1 < n) ? x[i + 1] : x[i - 1];
                x[i] += c * (x[i - 1] + r);
            }
        } else {                                    /* update even samples */
            for (int i = 0; i < n; i += 2) {
                float l = (i > 0) ? x[i - 1] : x[i + 1];
                float r = (i + 1 < n) ? x[i + 1] : x[i - 1];
                x[i] += c * (l + r);
            }
        }
    }
    if (!inverse)
        for (int i = 0; i < n; i++) x[i] *= (i & 1) ? L->khi : L->klo;
}

/* Interleaved (s0 d0 s1 d1 ...) <-> split (s0 s1 ... d0 d1 ...). */
static void split_line(float *x, int n, float *tmp)
{
    int ns = (n + 1) / 2;
    for (int i = 0; i < n; i++) tmp[(i & 1) ? ns + i / 2 : i / 2] = x[i];
    memcpy(x, tmp, (size_t)n * sizeof *x);
}

static void merge_line(float *x, int n, float *tmp)
{
    int ns = (n + 1) / 2;
    for (int i = 0; i < n; i++) tmp[i] = x[(i & 1) ? ns + i / 2 : i / 2];
    memcpy(x, tmp, (size_t)n * sizeof *x);
}

/* ------------------------------------------------------------------ */
/* The same lifting along columns, on a strip of columns [x0, x1)      */
/* ------------------------------------------------------------------ */

static void lift_cols(float *a, int stride, int n, int x0, int x1, const Lifting *L, int inverse)
{
    if (n < 2) return;
#define ROW(i) (a + (size_t)(i) * stride)
    if (inverse)
        for (int i = 0; i < n; i++) {
            float k = 1.0f / ((i & 1) ? L->khi : L->klo);
            float *p = ROW(i);
            for (int x = x0; x < x1; x++) p[x] *= k;
        }
    for (int k = 0; k < L->nsteps; k++) {
        int s = inverse ? L->nsteps - 1 - k : k;
        float c = inverse ? -L->c[s] : L->c[s];
        if ((s & 1) == 0) {
            for (int i = 1; i < n; i += 2) {
                float *p = ROW(i), *l = ROW(i - 1), *r = ROW((i + 1 < n) ? i + 1 : i - 1);
                for (int x = x0; x < x1; x++) p[x] += c * (l[x] + r[x]);
            }
        } else {
            for (int i = 0; i < n; i += 2) {
                float *p = ROW(i);
                float *l = ROW((i > 0) ? i - 1 : i + 1), *r = ROW((i + 1 < n) ? i + 1 : i - 1);
                for (int x = x0; x < x1; x++) p[x] += c * (l[x] + r[x]);
            }
        }
    }
    if (!inverse)
        for (int i = 0; i < n; i++) {
            float k = (i & 1) ? L->khi : L->klo;
            float *p = ROW(i);
            for (int x = x0; x < x1; x++) p[x] *= k;
        }
#undef ROW
}

/* Reorder the rows of a strip: interleaved <-> low rows first. tmp holds n x (x1-x0). */
static void split_cols(float *a, int stride, int n, int x0, int x1, float *tmp, int merge)
{
    int ns = (n + 1) / 2, sw = x1 - x0;
    for (int i = 0; i < n; i++) {
        int j = (i & 1) ? ns + i / 2 : i / 2;        /* split position of row i */
        const float *src = a + (size_t)(merge ? j : i) * stride + x0;
        memcpy(tmp + (size_t)(merge ? i : j) * sw, src, (size_t)sw * sizeof *tmp);
    }
    for (int i = 0; i < n; i++)
        memcpy(a + (size_t)i * stride + x0, tmp + (size_t)i * sw, (size_t)sw * sizeof *tmp);
}

/* ------------------------------------------------------------------ */
/* 2-D                                                                 */
/* ------------------------------------------------------------------ */

static void rows_pass(float *a, int stride, int cw, int ch, const Lifting *L, int inverse)
{
    if (cw < 2) return;
    #pragma omp parallel
    {
        float *tmp = malloc((size_t)cw * sizeof *tmp);
        #pragma omp for schedule(static)
        for (int y = 0; y < ch; y++) {
            float *line = a + (size_t)y * stride;
            if (inverse) { merge_line(line, cw, tmp); lift_line(line, cw, L, 1); }
            else         { lift_line(line, cw, L, 0); split_line(line, cw, tmp); }
        }
        free(tmp);
    }
}

static void cols_pass(float *a, int stride, int cw, int ch, const Lifting *L, int inverse)
{
    if (ch < 2) return;
    int nstrips = (cw + STRIP - 1) / STRIP;
    #pragma omp parallel
    {
        float *tmp = malloc((size_t)ch * STRIP * sizeof *tmp);
        #pragma omp for schedule(static)
        for (int s = 0; s < nstrips; s++) {
            int x0 = s * STRIP, x1 = x0 + STRIP < cw ? x0 + STRIP : cw;
            if (inverse) { split_cols(a, stride, ch, x0, x1, tmp, 1); lift_cols(a, stride, ch, x0, x1, L, 1); }
            else         { lift_cols(a, stride, ch, x0, x1, L, 0); split_cols(a, stride, ch, x0, x1, tmp, 0); }
        }
        free(tmp);
    }
}

void dwt_forward(float *a, int w, int h, int levels, int filter)
{
    const Lifting *L = &LIFT[filter];
    int cw = w, ch = h;
    for (int l = 0; l < levels; l++) {
        rows_pass(a, w, cw, ch, L, 0);
        cols_pass(a, w, cw, ch, L, 0);
        cw = (cw + 1) / 2;
        ch = (ch + 1) / 2;
    }
}

void dwt_inverse(float *a, int w, int h, int levels, int filter)
{
    const Lifting *L = &LIFT[filter];
    int cws[DWT_MAX_LEVELS + 1], chs[DWT_MAX_LEVELS + 1];
    cws[0] = w;
    chs[0] = h;
    for (int l = 1; l <= levels; l++) {
        cws[l] = (cws[l - 1] + 1) / 2;
        chs[l] = (chs[l - 1] + 1) / 2;
    }
    for (int l = levels - 1; l >= 0; l--) {
        cols_pass(a, w, cws[l], chs[l], L, 1);
        rows_pass(a, w, cws[l], chs[l], L, 1);
    }
}

int dwt_max_levels(int w, int h)
{
    int l = 0;
    while ((w > 1 || h > 1) && l < DWT_MAX_LEVELS) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        l++;
    }
    return l;
}

int dwt_bands(int w, int h, int levels, Band *out)
{
    int W[DWT_MAX_LEVELS + 1], H[DWT_MAX_LEVELS + 1], n = 0;
    W[0] = w;
    H[0] = h;
    for (int l = 1; l <= levels; l++) {
        W[l] = (W[l - 1] + 1) / 2;
        H[l] = (H[l - 1] + 1) / 2;
    }
    out[n++] = (Band){0, 0, W[levels], H[levels], levels, BAND_LL};
    for (int l = levels; l >= 1; l--) {
        int lw = W[l], lh = H[l], hw = W[l - 1] - W[l], hh = H[l - 1] - H[l];
        out[n++] = (Band){lw, 0, hw, lh, l, BAND_HL};
        out[n++] = (Band){0, lh, lw, hh, l, BAND_LH};
        out[n++] = (Band){lw, lh, hw, hh, l, BAND_HH};
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* Synthesis gains                                                     */
/* ------------------------------------------------------------------ */

/* g1[filter][level][0 = low, 1 = high]: energy of the 1-D synthesis basis of a
   coefficient in the low band after `level` splits, or in the high band of
   split `level`. 2-D gains are products (separable). They are constants:
   computing them took ~20 ms per run (an inverse transform of a 2^18-sample
   impulse for every filter, level and band), most of the time of a small
   image, so the table below holds the values dwt_gain_measured() computes
   (test_dwt checks that they are equal). */
static const double G1[2][DWT_MAX_LEVELS + 1][2] = {
    {   /* FILTER_97 */
        {1, 1},
        {0.98295347261611576, 1.0404358640388296},
        {1.0306019454050588, 0.96721553352080747},
        {1.0520921981404239, 1.0396272725601101},
        {1.0584722374323174, 1.0751199372861198},
        {1.0601527899993182, 1.0858397486132754},
        {1.060579442804376, 1.088677214564755},
        {1.0606864081045293, 1.0893984401513424},
        {1.0607130883216702, 1.0895794969106423},
        {1.0607196249758206, 1.0896247121351024},
        {1.0607211480383256, 1.0896359110333844},
        {1.0607214270261311, 1.0896385851946324},
        {1.0607213820201247, 1.0896391418739408},
    },
    {   /* FILTER_53 */
        {1, 1},
        {0.74999997432859367, 1.4374998875762004},
        {0.6875, 0.921875},
        {0.67187501585682508, 0.79296882213342301},
        {0.66796878632158174, 0.76074229716323827},
        {0.66699223240730743, 0.75268567732821157},
        {0.66674809863616469, 0.75067154447971318},
        {0.66668707204654187, 0.75016802823469708},
        {0.66667182719834539, 0.75004216579585004},
        {0.66666802163510508, 0.75001070701107475},
        {0.66666708216705839, 0.750002851882698},
        {0.66666685861229069, 0.75000090179248502},
        {0.66666681495159386, 0.75000042410961942},
    },
};

/* How the table was made: an impulse in the middle of the band of a long
   signal (so the borders do not matter), inverse transformed. */
#define GAIN_N (1 << 18)

static void inverse_1d(float *x, int n, int levels, const Lifting *L, float *tmp)
{
    int ns[DWT_MAX_LEVELS + 1];
    ns[0] = n;
    for (int l = 1; l <= levels; l++) ns[l] = (ns[l - 1] + 1) / 2;
    for (int l = levels - 1; l >= 0; l--) {
        merge_line(x, ns[l], tmp);
        lift_line(x, ns[l], L, 1);
    }
}

double dwt_gain_measured(int filter, int level, int hi)
{
    if (level == 0) return 1.0;     /* no transform (the LL band of 0 levels) */
    const Lifting *L = &LIFT[filter];
    float *x = calloc((size_t)GAIN_N, sizeof *x), *tmp = malloc((size_t)GAIN_N * sizeof *tmp);
    if (!x || !tmp) abort();
    int lo_len = GAIN_N >> level;                  /* GAIN_N is a power of two */
    /* low band of split `level` starts at 0, its high band at lo_len */
    x[(hi ? lo_len : 0) + lo_len / 2] = 1.0f;
    inverse_1d(x, GAIN_N, level, L, tmp);
    double e = 0;
    for (int i = 0; i < GAIN_N; i++) e += (double)x[i] * x[i];
    free(x);
    free(tmp);
    return e;
}

double dwt_gain(int filter, int level, int orient)
{
    int hh = (orient == BAND_HL || orient == BAND_HH);   /* high horizontally */
    int hv = (orient == BAND_LH || orient == BAND_HH);   /* high vertically */
    return G1[filter][level][hh] * G1[filter][level][hv];
}
