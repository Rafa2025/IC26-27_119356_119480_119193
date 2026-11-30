/* lossy.c - see lossy.h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef _OPENMP
#include <omp.h>
#endif

#include "coefcoder.h"
#include "dwt.h"
#include "lossy.h"
#include "planes.h"
#include "quant.h"
#include "ratectl.h"

#define VERSION 1

void lossy_defaults(LossyParams *p)
{
    *p = (LossyParams){0, 0, 0.3f, THETA_AUTO, -1, FILTER_97, COLOUR_KLT};
}

void lossy_default_threads(void)
{
#ifdef _OPENMP
    if (!getenv("OMP_NUM_THREADS")) {
        int n = omp_get_num_procs();
        omp_set_num_threads(n < LOSSY_THREADS ? n : LOSSY_THREADS);
    }
#endif
}

static int fail(char *err, const char *msg)
{
    snprintf(err, ERRLEN, "%s", msg);
    return -1;
}

/* ------------------------- quantize / reconstruct ------------------------ */
/* Shared by the encoder (to measure the image the decoder will produce) and
   the decoder: the same code on the same values gives the same image. */

/* Quantize every band at this step; theta[c][b] gets the offset code
   (forced, or the band's centroid). */
static void quantize(const Layout *L, float *const coef[3], double step, float R, int theta_mode,
                     int32_t *q[3], int theta[3][3 * DWT_MAX_LEVELS + 1], double *rowbuf)
{
    for (int c = 0; c < L->nc; c++)
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            BandStats s;
            band_quant(coef[c], q[c], L->cols, B, (float)band_step(L, step, c, b), R, rowbuf, &s);
            theta[c][b] = theta_mode == THETA_AUTO ? theta_code(&s) : theta_mode;
        }
}

static void reconstruct(const Layout *L, int32_t *const q[3], double step,
                        const int theta[3][3 * DWT_MAX_LEVELS + 1], Planes *rec)
{
    int w = L->cols;
    for (int c = 0; c < L->nc; c++) {
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            float st = (float)band_step(L, step, c, b), th = theta_value(theta[c][b]);
            const int32_t *src = q[c];
            float *dst = rec->c[c];
            #pragma omp parallel for schedule(static)
            for (int y = B->y0; y < B->y0 + B->h; y++)
                for (int x = B->x0; x < B->x0 + B->w; x++) {
                    size_t i = (size_t)y * w + x;
                    dst[i] = dequant_one(src[i], st, th);
                }
        }
        dwt_inverse(rec->c[c], L->cols, L->rows, L->levels, L->filter);
    }
}

static int alloc_q(int32_t *q[3], int nc, size_t n)
{
    q[0] = q[1] = q[2] = NULL;
    for (int c = 0; c < nc; c++)
        if (!(q[c] = malloc((n ? n : 1) * sizeof *q[c]))) return -1;
    return 0;
}

static void free_q(int32_t *q[3])
{
    for (int c = 0; c < 3; c++) free(q[c]);
}

/* -------------------------------- header -------------------------------- */

static void put_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_f32(uint8_t *p, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    put_u32(p, v);
}

static float get_f32(const uint8_t *p)
{
    uint32_t v = get_u32(p);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* CRC-32 of the decoded samples, each as 2 little-endian bytes (any host). */
static uint32_t samples_crc(const uint16_t *s, uint64_t n)
{
    enum { CHUNK = 1 << 15 };
    uint8_t buf[2 * CHUNK];
    uint32_t crc = 0;
    for (uint64_t i = 0; i < n; i += CHUNK) {
        size_t k = (size_t)(n - i < CHUNK ? n - i : CHUNK);
        for (size_t j = 0; j < k; j++) {
            buf[2 * j] = (uint8_t)s[i + j];
            buf[2 * j + 1] = (uint8_t)(s[i + j] >> 8);
        }
        crc = crc32_update(crc, buf, 2 * k);
    }
    return crc;
}

/* -------------------------------- encoder ------------------------------- */

/* P_min at q = 1 for 8 bits (decision X8): q = 1 gives ~0.1-0.2 bpp (median
   over the 8-bit groups). Other depths keep the same error relative to the
   peak, like P_max: + 20 log10(peak / 255) (16 bits: 76.2 dB, which matches
   the raw16 measurements). */
#define PMIN_8 28.0

double lossy_quality_db(int quality, int bpp)
{
    double peak = (double)((1u << bpp) - 1);
    double pmax = 10 * log10(12 * peak * peak) - 9;
    double pmin = PMIN_8 + 20 * log10(peak / 255);
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    return pmin + (pmax - pmin) * (quality - 1) / 99.0;
}

/* Everything one trial step needs; the last trial's result stays in q, theta, out. */
typedef struct {
    const Image *im;
    const Layout *L;
    float *const *coef;
    float R;
    int theta_mode;
    int32_t **q;
    int (*theta)[3 * DWT_MAX_LEVELS + 1];
    Planes *rec;
    uint16_t *out;
    double *rowbuf;
    double last_step;
    int decodes;
} Trial;

/* Quantize at this step and rebuild the image exactly as the decoder will. */
static double trial_psnr(void *ctx, double step)
{
    Trial *t = ctx;
    quantize(t->L, t->coef, step, t->R, t->theta_mode, t->q, t->theta, t->rowbuf);
    reconstruct(t->L, t->q, step, (const int (*)[3 * DWT_MAX_LEVELS + 1])t->theta, t->rec);
    planes_to_samples(t->rec, t->out);
    t->last_step = step;
    t->decodes++;
    return psnr_samples(t->im->pix, t->out, (uint64_t)t->L->rows * t->L->cols * t->L->nc, t->im->bpp);
}

int lossy_encode(const Image *im, const LossyParams *p, FILE *f, LossyStats *st, char *err)
{
    int rc = -1;
    Planes P = {0}, rec = {0};
    int32_t *q[3] = {NULL, NULL, NULL};
    CoefCoder cc = {0};
    uint16_t *out = NULL;
    double *rowbuf = NULL;
    RcEnc *e = NULL;

    int fixed = p->step > 0;
    if (fixed ? !isfinite(p->step) || p->step > 1e30 : !(p->target_db > 0) || !isfinite(p->target_db))
        return fail(err, fixed ? "invalid step" : "invalid target PSNR");
    if (p->theta != THETA_AUTO && (p->theta < -128 || p->theta > 127)) return fail(err, "theta must be in [-0.5, 0.5)");
    if (!(p->R >= 0 && p->R <= 0.5f)) return fail(err, "R must be in [0, 0.5]");
    if (im->rows > (1u << 24) || im->cols > (1u << 24)) return fail(err, "image too large");

    int w = (int)im->cols, h = (int)im->rows, nc = im->channels;
    int levels = p->levels < 0 ? default_levels(w, h) : p->levels;
    if (levels > dwt_max_levels(w, h)) return fail(err, "too many wavelet levels for this image size");

    if (planes_from_image(im, p->colour, &P)) goto oom;
    Layout L;
    int colour = P.colour;   /* COLOUR_NONE for grayscale */
    layout_init(&L, h, w, nc, colour, levels, p->filter);
    for (int c = 0; c < nc; c++) dwt_forward(P.c[c], w, h, levels, p->filter);

    size_t npix = (size_t)w * h;
    uint64_t ns = (uint64_t)npix * nc;
    if (alloc_q(q, nc, npix)) goto oom;
    if (planes_alloc(&rec, h, w, nc, colour, im->maxval)) goto oom;
    memcpy(rec.klt, P.klt, sizeof rec.klt);
    float klt[3][3];
    memcpy(klt, P.klt, sizeof klt);
    if (!(out = malloc(ns * sizeof *out))) goto oom;
    if (!(rowbuf = malloc(4 * (size_t)h * sizeof *rowbuf))) goto oom;
    if (cc_init(&cc, &L)) goto oom;

    Trial t = {im, &L, P.c, p->R, p->theta, q, cc.theta, &rec, out, rowbuf, 0, 0};
    RateCtl rcl = {&L, P.c, p->R, p->theta, (double)((1u << im->bpp) - 1), p->target_db,
                   0, 0, rowbuf, trial_psnr, &t, NULL};
    int estimates = 0;
    rcl.estimates = &estimates;
    rcl.min_step = rcl.peak * 1e-6;
    rcl.max_step = rcl.peak * 64;
    double step, psnr;
    if (fixed) {
        step = (float)p->step;      /* the decoder only knows the step as a float32 */
        psnr = trial_psnr(&t, step);
    } else {
        step = ratectl_find_step(&rcl, &psnr);
        if (t.last_step != step) psnr = trial_psnr(&t, step);   /* leave q, theta, out at this step */
        if (psnr < p->target_db)
            fprintf(stderr, "warning: target %.2f dB not reached, got %.2f dB\n", p->target_db, psnr);
    }
    double est = st ? ratectl_estimate(&rcl, step) : 0;
    planes_free(&P);
    planes_free(&rec);

    uint8_t hdr[LOSSY_HEADER];
    memcpy(hdr, "IC3W", 4);
    hdr[4] = VERSION;
    hdr[5] = (uint8_t)im->kind;
    hdr[6] = (uint8_t)im->bpp;
    hdr[7] = (uint8_t)im->big_endian;
    hdr[8] = (uint8_t)nc;
    hdr[9] = (uint8_t)colour;
    hdr[10] = (uint8_t)p->filter;
    hdr[11] = (uint8_t)levels;
    put_u32(hdr + 12, im->rows);
    put_u32(hdr + 16, im->cols);
    put_u32(hdr + 20, im->maxval);
    put_f32(hdr + 24, (float)step);
    put_u32(hdr + 28, samples_crc(out, ns));
    if (fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr) { fail(err, "write error"); goto done; }
    if (colour == COLOUR_KLT) {
        uint8_t mb[KLT_BYTES];
        for (int k = 0; k < 9; k++) put_f32(mb + 4 * k, klt[k / 3][k % 3]);
        if (fwrite(mb, 1, sizeof mb, f) != sizeof mb) { fail(err, "write error"); goto done; }
    }

    if (!(e = malloc(sizeof *e))) goto oom;
    rc_enc_init(e, f);
    cc_encode(&cc, e, q);
    if (rc_enc_finish(e)) { fail(err, "write error"); goto done; }

    if (st) {
        st->bytes = LOSSY_HEADER + (colour == COLOUR_KLT ? KLT_BYTES : 0) + rc_enc_bytes(e);
        st->bpp = 8.0 * (double)st->bytes / (double)npix;
        st->psnr = psnr;
        st->step = step;
        st->est_db = est;
        st->levels = levels;
        st->decodes = t.decodes;
        st->estimates = estimates - 1;   /* not the one for the report */
    }
    rc = 0;
    goto done;
oom:
    fail(err, "out of memory");
done:
    free(e);
    free(out);
    free(rowbuf);
    cc_free(&cc);
    free_q(q);
    planes_free(&P);
    planes_free(&rec);
    return rc;
}

/* -------------------------------- decoder ------------------------------- */

int lossy_decode(const uint8_t *data, size_t n, Image *im, char *err)
{
    memset(im, 0, sizeof *im);
    if (n < LOSSY_HEADER || memcmp(data, "IC3W", 4)) return fail(err, "not a compressed image (bad magic)");
    if (data[4] != VERSION) return fail(err, "unsupported version");
    int kind = data[5], bpp = data[6], be = data[7], nc = data[8];
    int colour = data[9], filter = data[10], levels = data[11];
    uint32_t rows = get_u32(data + 12), cols = get_u32(data + 16), maxval = get_u32(data + 20);
    float step = get_f32(data + 24);
    uint32_t crc = get_u32(data + 28);

    if (kind != KIND_RAW && kind != KIND_PGM && kind != KIND_PPM) return fail(err, "damaged header (kind)");
    if (bpp != 8 && bpp != 16) return fail(err, "damaged header (bpp)");
    if (be > 1 || (kind != KIND_RAW && !be)) return fail(err, "damaged header (byte order)");
    if (nc != (kind == KIND_PPM ? 3 : 1)) return fail(err, "damaged header (channels)");
    if (colour != COLOUR_NONE && ((colour != COLOUR_ICT && colour != COLOUR_KLT) || nc != 3))
        return fail(err, "damaged header (colour)");
    size_t off = LOSSY_HEADER;
    float klt[3][3] = {{0}};
    if (colour == COLOUR_KLT) {
        if (n < LOSSY_HEADER + KLT_BYTES) return fail(err, "damaged header (colour matrix)");
        for (int k = 0; k < 9; k++) {
            klt[k / 3][k % 3] = get_f32(data + LOSSY_HEADER + 4 * k);
            if (!isfinite(klt[k / 3][k % 3]) || fabsf(klt[k / 3][k % 3]) > 1.001f)
                return fail(err, "damaged header (colour matrix)");
        }
        off += KLT_BYTES;
    }
    if (filter != FILTER_97 && filter != FILTER_53) return fail(err, "damaged header (filter)");
    if (rows == 0 || cols == 0 || rows > (1u << 24) || cols > (1u << 24)) return fail(err, "damaged header (size)");
    if (levels > dwt_max_levels((int)cols, (int)rows)) return fail(err, "damaged header (levels)");
    if (maxval == 0 || maxval > (bpp == 8 ? 255u : 65535u)
        || (kind == KIND_RAW && maxval != (1u << bpp) - 1)
        || (kind != KIND_RAW && (bpp == 8) != (maxval < 256)))
        return fail(err, "damaged header (maxval)");
    if (!(step > 0) || !isfinite(step)) return fail(err, "damaged header (step)");

    int rc = -1;
    int w = (int)cols, h = (int)rows;
    size_t npix = (size_t)w * h;
    Planes rec = {0};
    int32_t *q[3] = {NULL, NULL, NULL};
    CoefCoder cc = {0};
    RcDec d;
    Layout L;
    layout_init(&L, h, w, nc, colour, levels, filter);

    if (alloc_q(q, nc, npix) || cc_init(&cc, &L)) goto oom;
    rc_dec_init(&d, data + off, n - off);
    if (cc_decode(&cc, &d, q) || rc_dec_finish(&d)) { fail(err, "damaged or truncated compressed data"); goto done; }
    if (planes_alloc(&rec, h, w, nc, colour, maxval)) goto oom;
    memcpy(rec.klt, klt, sizeof klt);
    reconstruct(&L, q, step, (const int (*)[3 * DWT_MAX_LEVELS + 1])cc.theta, &rec);
    cc_free(&cc);
    free_q(q);
    q[0] = q[1] = q[2] = NULL;

    im->kind = kind;
    im->rows = rows;
    im->cols = cols;
    im->channels = nc;
    im->bpp = bpp;
    im->big_endian = be;
    im->maxval = maxval;
    if (!(im->pix = malloc(npix * nc * sizeof *im->pix))) goto oom;
    planes_to_samples(&rec, im->pix);
    if (samples_crc(im->pix, (uint64_t)npix * nc) != crc) {
        fail(err, "CRC mismatch, the compressed file is damaged");
        goto done;
    }
    /* header and trailer are never NULL (as img_read leaves them): img_write
       hands them to fwrite even when empty */
    char buf[64];
    int len = kind == KIND_RAW ? 0
            : snprintf(buf, sizeof buf, "P%c\n%u %u\n%u\n", kind == KIND_PPM ? '6' : '5', cols, rows, maxval);
    if (!(im->header = malloc(len ? (size_t)len : 1)) || !(im->trailer = malloc(1))) goto oom;
    memcpy(im->header, buf, (size_t)len);
    im->header_len = (size_t)len;
    rc = 0;
    goto done;
oom:
    fail(err, "out of memory");
done:
    if (rc) img_free(im);
    cc_free(&cc);
    free_q(q);
    planes_free(&rec);
    return rc;
}
