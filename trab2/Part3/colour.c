/* colour.c - see colour.h. */
#include "colour.h"

/* Inverse matrix: rows R, G, B; columns Y, Cb, Cr. */
static const double INV[3][3] = {
    {1.0, 0.0, 1.402},
    {1.0, -0.34413, -0.71414},
    {1.0, 1.772, 0.0},
};

void ict_forward(float *c0, float *c1, float *c2, size_t n)
{
    #pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) {
        float r = c0[i], g = c1[i], b = c2[i];
        c0[i] = 0.299f * r + 0.587f * g + 0.114f * b;
        c1[i] = -0.16875f * r - 0.33126f * g + 0.5f * b;
        c2[i] = 0.5f * r - 0.41869f * g - 0.08131f * b;
    }
}

void ict_inverse(float *c0, float *c1, float *c2, size_t n)
{
    #pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) {
        float y = c0[i], cb = c1[i], cr = c2[i];
        c0[i] = y + 1.402f * cr;
        c1[i] = y - 0.34413f * cb - 0.71414f * cr;
        c2[i] = y + 1.772f * cb;
    }
}

double colour_weight(int c)
{
    return INV[0][c] * INV[0][c] + INV[1][c] * INV[1][c] + INV[2][c] * INV[2][c];
}
