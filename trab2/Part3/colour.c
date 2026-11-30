/* colour.c - see colour.h. */
#include <math.h>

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

/* Eigen-decomposition of a symmetric 3x3 matrix (cyclic Jacobi): on return
   a is diagonal (the eigenvalues), v holds the eigenvectors as columns. */
static void jacobi3(double a[3][3], double v[3][3])
{
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) v[i][j] = i == j;
    for (int sweep = 0; sweep < 50; sweep++) {
        double off = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; p++)
            for (int q = p + 1; q < 3; q++) {
                if (fabs(a[p][q]) < 1e-300) continue;
                double th = (a[q][q] - a[p][p]) / (2 * a[p][q]);
                double t = (th >= 0 ? 1.0 : -1.0) / (fabs(th) + sqrt(th * th + 1));
                double c = 1 / sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; k++) {      /* a = a J */
                    double kp = a[k][p], kq = a[k][q];
                    a[k][p] = c * kp - s * kq;
                    a[k][q] = s * kp + c * kq;
                }
                for (int k = 0; k < 3; k++) {      /* a = J^T a */
                    double pk = a[p][k], qk = a[q][k];
                    a[p][k] = c * pk - s * qk;
                    a[q][k] = s * pk + c * qk;
                }
                for (int k = 0; k < 3; k++) {      /* v = v J */
                    double kp = v[k][p], kq = v[k][q];
                    v[k][p] = c * kp - s * kq;
                    v[k][q] = s * kp + c * kq;
                }
            }
    }
}

void klt_matrix(const float *c0, const float *c1, const float *c2, size_t n, float m[3][3])
{
    const float *ch[3] = {c0, c1, c2};
    double mean[3] = {0, 0, 0}, cov[3][3] = {{0}};
    for (size_t i = 0; i < n; i++)               /* serial: same result for any thread count */
        for (int a = 0; a < 3; a++) mean[a] += ch[a][i];
    for (int a = 0; a < 3; a++) mean[a] /= n ? (double)n : 1.0;
    for (size_t i = 0; i < n; i++) {
        double d[3] = {ch[0][i] - mean[0], ch[1][i] - mean[1], ch[2][i] - mean[2]};
        for (int a = 0; a < 3; a++)
            for (int b = a; b < 3; b++) cov[a][b] += d[a] * d[b];
    }
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < a; b++) cov[a][b] = cov[b][a];
    double v[3][3];
    jacobi3(cov, v);
    int order[3] = {0, 1, 2};
    for (int i = 0; i < 3; i++)                  /* largest eigenvalue first */
        for (int j = i + 1; j < 3; j++)
            if (cov[order[j]][order[j]] > cov[order[i]][order[i]]) {
                int t = order[i]; order[i] = order[j]; order[j] = t;
            }
    for (int r = 0; r < 3; r++) {
        int e = order[r];
        double sum = v[0][e] + v[1][e] + v[2][e], sg = sum < 0 ? -1 : 1;
        for (int k = 0; k < 3; k++) m[r][k] = (float)(sg * v[k][e]);
    }
}

void mat_forward(float *c0, float *c1, float *c2, size_t n, const float m[3][3])
{
    #pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) {
        float x0 = c0[i], x1 = c1[i], x2 = c2[i];
        c0[i] = m[0][0] * x0 + m[0][1] * x1 + m[0][2] * x2;
        c1[i] = m[1][0] * x0 + m[1][1] * x1 + m[1][2] * x2;
        c2[i] = m[2][0] * x0 + m[2][1] * x1 + m[2][2] * x2;
    }
}

void mat_inverse(float *c0, float *c1, float *c2, size_t n, const float m[3][3])
{
    #pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) {
        float y0 = c0[i], y1 = c1[i], y2 = c2[i];
        c0[i] = m[0][0] * y0 + m[1][0] * y1 + m[2][0] * y2;
        c1[i] = m[0][1] * y0 + m[1][1] * y1 + m[2][1] * y2;
        c2[i] = m[0][2] * y0 + m[1][2] * y1 + m[2][2] * y2;
    }
}
