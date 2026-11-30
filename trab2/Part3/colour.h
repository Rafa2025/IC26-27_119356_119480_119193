/*
 * colour.h - irreversible colour transform (ICT, the YCbCr of JPEG 2000).
 *
 *   Y  =  0.299   R + 0.587   G + 0.114   B
 *   Cb = -0.16875 R - 0.33126 G + 0.5     B
 *   Cr =  0.5     R - 0.41869 G - 0.08131 B
 *
 *   R = Y + 1.402 Cr,  G = Y - 0.34413 Cb - 0.71414 Cr,  B = Y + 1.772 Cb
 *
 * The ICT is not orthonormal: an error e in one component becomes e times the
 * matching column of the inverse matrix in (R, G, B). Its squared norm,
 * colour_weight(c), converts a component's squared error into RGB squared error,
 * so the rate control can work on the error that PSNR measures.
 */
#ifndef COLOUR_H
#define COLOUR_H

#include <stddef.h>

/* In place on three planes of n samples (R,G,B -> Y,Cb,Cr and back). */
void ict_forward(float *c0, float *c1, float *c2, size_t n);
void ict_inverse(float *c0, float *c1, float *c2, size_t n);

/* Squared norm of column c of the inverse matrix (Y 3.000, Cb 3.258, Cr 2.476). */
double colour_weight(int c);

/*
 * KLT (experiment X3): a per-image orthonormal transform. Row i of m is the
 * eigenvector of the RGB covariance with the i-th largest eigenvalue (3x3
 * Jacobi), sign chosen so that its components sum to >= 0. Orthonormal, so the
 * colour weights are all 1; the inverse is the transpose.
 */
void klt_matrix(const float *c0, const float *c1, const float *c2, size_t n, float m[3][3]);
void mat_forward(float *c0, float *c1, float *c2, size_t n, const float m[3][3]);   /* y = m x   */
void mat_inverse(float *c0, float *c1, float *c2, size_t n, const float m[3][3]);   /* x = m^T y */

#endif /* COLOUR_H */
