/* lossy.c - see lossy.h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "coefcoder.h"
#include "dwt.h"
#include "lossy.h"
#include "planes.h"
#include "quant.h"

#define VERSION 1

void lossy_defaults(LossyParams *p)
{
    *p = (LossyParams){1.0, 0.4f, 0.0f, -1, FILTER_97, COLOUR_ICT};
}

static int fail(char *err, const char *msg)
{
    snprintf(err, ERRLEN, "%s", msg);
    return -1;
}

/* ------------------------- quantize / reconstruct ------------------------ */
/* Shared by the encoder (to report the PSNR it will decode to) and the
   decoder: the same code on the same values gives the same image. */

static void quantize(const Layout *L, Planes *P, double step, float R, int32_t *q[3])
{
    int w = L->cols;
    for (int c = 0; c < L->nc; c++)
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            float inv = 1.0f / (float)band_step(L, step, c, b);
            const float *src = P->c[c];
            int32_t *dst = q[c];
            #pragma omp parallel for schedule(static)
            for (int y = B->y0; y < B->y0 + B->h; y++)
                for (int x = B->x0; x < B->x0 + B->w; x++) {
                    size_t i = (size_t)y * w + x;
                    dst[i] = quant_one(src[i], inv, R);
                }
        }
}

static void reconstruct(const Layout *L, int32_t *const q[3], double step, float theta, Planes *rec)
{
    int w = L->cols;
    for (int c = 0; c < L->nc; c++) {
        for (int b = 0; b < L->nbands; b++) {
            const Band *B = &L->band[b];
            float st = (float)band_step(L, step, c, b);
            const int32_t *src = q[c];
            float *dst = rec->c[c];
            #pragma omp parallel for schedule(static)
            for (int y = B->y0; y < B->y0 + B->h; y++)
                for (int x = B->x0; x < B->x0 + B->w; x++) {
                    size_t i = (size_t)y * w + x;
                    dst[i] = dequant_one(src[i], st, theta);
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

int lossy_encode(const Image *im, const LossyParams *p, FILE *f, LossyStats *st, char *err)
{
    int rc = -1;
    Planes P = {0}, rec = {0};
    int32_t *q[3] = {NULL, NULL, NULL};
    CoefCoder cc = {0};
    uint16_t *out = NULL;
    RcEnc *e = NULL;

    if (!(p->step > 0) || !isfinite(p->step) || p->step > 1e30) return fail(err, "invalid step");
    if (!(p->theta >= 0 && p->theta < 1)) return fail(err, "theta must be in [0, 1)");
    if (!(p->R >= 0 && p->R <= 0.5f)) return fail(err, "R must be in [0, 0.5]");
    if (im->rows > (1u << 24) || im->cols > (1u << 24)) return fail(err, "image too large");

    int w = (int)im->cols, h = (int)im->rows, nc = im->channels;
    int levels = p->levels < 0 ? default_levels(w, h) : p->levels;
    if (levels > dwt_max_levels(w, h)) return fail(err, "too many wavelet levels for this image size");
    /* the decoder only knows the step as a float32: use exactly that */
    float step = (float)p->step;

    if (planes_from_image(im, p->colour, &P)) goto oom;
    Layout L;
    int colour = P.colour;   /* COLOUR_NONE for grayscale */
    layout_init(&L, h, w, nc, colour, levels, p->filter);
    for (int c = 0; c < nc; c++) dwt_forward(P.c[c], w, h, levels, p->filter);

    size_t npix = (size_t)w * h;
    if (alloc_q(q, nc, npix)) goto oom;
    quantize(&L, &P, step, p->R, q);
    planes_free(&P);

    /* the image the decoder will produce: its PSNR and CRC */
    uint64_t ns = (uint64_t)npix * nc;
    if (planes_alloc(&rec, h, w, nc, colour, im->maxval)) goto oom;
    if (!(out = malloc(ns * sizeof *out))) goto oom;
    reconstruct(&L, q, step, p->theta, &rec);
    planes_to_samples(&rec, out);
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
    put_f32(hdr + 24, step);
    put_f32(hdr + 28, p->theta);
    put_u32(hdr + 32, samples_crc(out, ns));
    if (fwrite(hdr, 1, sizeof hdr, f) != sizeof hdr) { fail(err, "write error"); goto done; }

    if (cc_init(&cc, &L)) goto oom;
    if (!(e = malloc(sizeof *e))) goto oom;
    rc_enc_init(e, f);
    cc_encode(&cc, e, q);
    if (rc_enc_finish(e)) { fail(err, "write error"); goto done; }

    if (st) {
        st->bytes = LOSSY_HEADER + rc_enc_bytes(e);
        st->bpp = 8.0 * (double)st->bytes / (double)npix;
        st->levels = levels;
        st->psnr = psnr_samples(im->pix, out, ns, im->bpp);
    }
    rc = 0;
    goto done;
oom:
    fail(err, "out of memory");
done:
    free(e);
    free(out);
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
    float step = get_f32(data + 24), theta = get_f32(data + 28);
    uint32_t crc = get_u32(data + 32);

    if (kind != KIND_RAW && kind != KIND_PGM && kind != KIND_PPM) return fail(err, "damaged header (kind)");
    if (bpp != 8 && bpp != 16) return fail(err, "damaged header (bpp)");
    if (be > 1 || (kind != KIND_RAW && !be)) return fail(err, "damaged header (byte order)");
    if (nc != (kind == KIND_PPM ? 3 : 1)) return fail(err, "damaged header (channels)");
    if (colour != COLOUR_NONE && (colour != COLOUR_ICT || nc != 3)) return fail(err, "damaged header (colour)");
    if (filter != FILTER_97 && filter != FILTER_53) return fail(err, "damaged header (filter)");
    if (rows == 0 || cols == 0 || rows > (1u << 24) || cols > (1u << 24)) return fail(err, "damaged header (size)");
    if (levels > dwt_max_levels((int)cols, (int)rows)) return fail(err, "damaged header (levels)");
    if (maxval == 0 || maxval > (bpp == 8 ? 255u : 65535u)
        || (kind == KIND_RAW && maxval != (1u << bpp) - 1)
        || (kind != KIND_RAW && (bpp == 8) != (maxval < 256)))
        return fail(err, "damaged header (maxval)");
    if (!(step > 0) || !isfinite(step) || !(theta >= 0 && theta < 1)) return fail(err, "damaged header (step)");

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
    rc_dec_init(&d, data + LOSSY_HEADER, n - LOSSY_HEADER);
    if (cc_decode(&cc, &d, q) || rc_dec_finish(&d)) { fail(err, "damaged or truncated compressed data"); goto done; }
    cc_free(&cc);

    if (planes_alloc(&rec, h, w, nc, colour, maxval)) goto oom;
    reconstruct(&L, q, step, theta, &rec);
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
