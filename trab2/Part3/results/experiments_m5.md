# M5 experiments (2026-12-02)

All on the four groups at 6 target PSNRs each (`experiments.py`). A1-A12 and C1-C5 are against the M4 codec (RDOQ and mixing off); A1, A2, A5, A8 and C1-C4 ran before the rate-control secant step (R7), A1b, A2b, A12 after (it changes no BD-rate by more than 0.01). M5 is the final defaults against M4.

## M5 - All M5 decisions against the M4 codec

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| M5 defaults (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| M4 (no RDOQ, no mixing) | +2.12 | +2.06 | +2.74 | +1.85 | +2.19 |

## A1 - Rate-distortion optimised quantization (RDOQ_K = lambda multiplier)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| off (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| K 0.5 | -0.21 | -0.21 | -0.23 | -0.29 | -0.23 |
| K 1 | -1.54 | -1.58 | -2.02 | -1.14 | -1.57 |
| K 1.5 | -0.84 | -1.19 | -1.65 | -1.19 | -1.22 |
| K 2 | +1.51 | +0.73 | +0.41 | -0.68 | +0.49 |
| K 3 | +6.62 | +5.77 | +5.67 | +2.89 | +5.24 |

## A1b - RDOQ: lambda multiplier x decisions (mode 1: +-1 -> 0; 2: also 2 -> 1; 4: also whole zero blocks)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| off (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| K 0.75, mode 1 | -1.01 | -1.01 | -1.24 | -0.84 | -1.03 |
| K 0.75, mode 3 | -1.09 | -1.07 | -1.31 | -0.90 | -1.09 |
| K 0.75, mode 5 | -1.47 | -1.36 | -1.81 | -1.16 | -1.45 |
| K 0.75, mode 7 | -1.52 | -1.43 | -1.88 | -1.20 | -1.51 |
| K 1, mode 1 | -1.54 | -1.58 | -2.02 | -1.14 | -1.57 |
| K 1, mode 3 | -1.67 | -1.73 | -2.15 | -1.31 | -1.71 |
| K 1, mode 5 | -1.68 | -1.68 | -2.30 | -1.41 | -1.77 |
| K 1, mode 7 | -1.84 | -1.82 | -2.44 | -1.53 | -1.91 |
| K 1.25, mode 1 | -1.42 | -1.62 | -2.11 | -1.30 | -1.61 |
| K 1.25, mode 3 | -1.64 | -1.88 | -2.35 | -1.53 | -1.85 |
| K 1.25, mode 5 | -1.17 | -1.39 | -2.01 | -1.37 | -1.48 |
| K 1.25, mode 7 | -1.41 | -1.63 | -2.25 | -1.57 | -1.71 |

## A2 - Two-speed probability mixing (fast / slow shift)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| one estimate, shift 6 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| mix 4 / 6 | +0.41 | +0.35 | +0.32 | +0.56 | +0.41 |
| mix 4 / 7 | +0.05 | +0.02 | -0.04 | +0.09 | +0.03 |
| mix 5 / 7 | -0.09 | -0.10 | -0.12 | -0.11 | -0.11 |
| mix 4 / 8 | -0.09 | -0.11 | -0.17 | -0.14 | -0.13 |
| mix 5 / 8 | -0.19 | -0.18 | -0.21 | -0.29 | -0.22 |

## A2b - Two-speed probability mixing, slower pairs

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| one estimate, shift 6 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| mix 5 / 9 | -0.19 | -0.19 | -0.21 | -0.33 | -0.23 |
| mix 6 / 8 | -0.12 | -0.09 | -0.09 | -0.29 | -0.15 |
| mix 6 / 9 | -0.11 | -0.07 | -0.07 | -0.29 | -0.13 |

## A12 - RDOQ and mixing together

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| off (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| RDOQ K 1 mode 7 | -1.85 | -1.83 | -2.44 | -1.52 | -1.91 |
| mix 5 / 8 | -0.19 | -0.18 | -0.21 | -0.29 | -0.22 |
| both | -2.07 | -2.01 | -2.66 | -1.79 | -2.13 |

## A5 - Rounding offset of the LL band

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| same as the others, 0.30 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| R_LL 0.4 | +0.01 | -0.07 | -0.01 | +0.01 | -0.02 |
| R_LL 0.5 | +0.01 | -0.06 | -0.02 | -0.00 | -0.02 |

## A8 - Zero-block size

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 8x8 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 4x4 | +0.41 | +0.72 | +0.71 | +0.23 | +0.51 |
| 16x16 | +0.13 | -0.10 | -0.03 | -0.04 | -0.01 |

## C1 - Levels rule: low band at most N px

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 32 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 16 | +0.16 | -0.00 | +0.12 | +0.00 | +0.07 |
| 64 | +0.12 | +1.66 | +0.43 | -0.19 | +0.50 |

## C2 - Precision of the reconstruction offset theta

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 8 bits (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 6 bits | -0.01 | -0.02 | -0.03 | -0.01 | -0.02 |

## C3 - Unary bits before the Exp-Golomb escape

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 14 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 8 | -0.01 | -0.00 | -0.00 | -0.06 | -0.02 |
| 20 | +0.02 | +0.02 | +0.02 | +0.08 | +0.03 |

## C4 - Probability precision of the range coder

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 15 bits (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 12 bits | +0.02 | +0.09 | +0.10 | +0.14 | +0.08 |
| 16 bits | +0.01 | +0.01 | +0.01 | +0.06 | +0.02 |

## C5 - Rate-control stop tolerance (dB above target)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 0.03 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 0.01 | +0.01 | -0.00 | -0.00 | -0.07 | -0.02 |
| 0.05 | -0.00 | +0.00 | -0.00 | +0.00 | +0.00 |

## X7 - Probability adaptation

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| counter, final shift 6 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| counter, final shift 5 | +0.57 | +0.50 | +0.51 | +0.77 | +0.59 |
| counter, final shift 7 | -0.04 | +0.00 | +0.01 | -0.22 | -0.06 |
| fixed shift 4 | +2.42 | +2.36 | +2.35 | +2.83 | +2.49 |
| fixed shift 5 | +0.97 | +1.15 | +0.97 | +1.04 | +1.03 |
| fixed shift 6 | +1.03 | +1.50 | +1.12 | +0.60 | +1.06 |


## B2 - Cost of N independent stripes per band (own models, no context across borders; one stream still)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 1 stripe (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 2 stripes | +0.55 | +0.57 | +0.56 | +0.31 | +0.50 |
| 4 stripes | +1.51 | +1.44 | +1.31 | +0.56 | +1.21 |
| 8 stripes | +2.86 | +2.62 | +2.36 | +0.88 | +2.18 |
