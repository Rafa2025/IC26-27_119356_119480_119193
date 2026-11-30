## X1 - Wavelet filter

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| 9/7 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 5/3 | +6.84 | +5.22 | +4.40 | +1.48 | +4.49 |
## X2 - Wavelet levels

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| rule (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| 3 levels | +1.02 | +1.17 | +3.16 | -1.20 | +1.04 |
| 4 levels | -0.00 | +0.06 | +0.36 | -0.68 | -0.07 |
| 5 levels | +0.07 | +0.09 | +0.00 | -0.27 | -0.03 |
| 6 levels | +0.22 | +0.25 | +0.13 | +0.00 | +0.15 |
| 7 levels | +0.29 | +0.37 | +0.25 | +0.04 | +0.24 |
## X6 - Contexts (CTX_FLAGS: 1 neighbours, 2 parent, 4 luma, 8 zero blocks)

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| all, 15 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| none, 0 | +20.27 | +14.23 | +14.06 | +7.78 | +14.08 |
| neighbours, 1 | +2.42 | +3.07 | +2.75 | +0.98 | +2.31 |
| + parent, 3 | +0.94 | +1.86 | +1.54 | +0.31 | +1.16 |
| + luma, 7 | +0.94 | +0.44 | +1.13 | +0.31 | +0.70 |
| all but parent, 13 | +1.14 | +0.84 | +0.98 | +0.82 | +0.94 |
## X7 - Probability adaptation

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| counter, final shift 6 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| counter, final shift 5 | +0.53 | +0.45 | +0.48 | +0.71 | +0.54 |
| counter, final shift 7 | -0.08 | -0.02 | -0.02 | -0.20 | -0.08 |
| fixed shift 4 | +2.16 | +2.06 | +2.12 | +2.54 | +2.22 |
| fixed shift 5 | +0.87 | +0.99 | +0.87 | +0.94 | +0.92 |
| fixed shift 6 | +0.87 | +1.24 | +0.96 | +0.51 | +0.89 |
## X3 - Colour transform

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | ppm | palette | mean |
|---|---|---|---|
| ICT (base) | +0.00 | +0.00 | +0.00 |
| KLT per image | -5.76 | -2.86 | -4.31 |
| none (RGB) | +14.60 | +59.26 | +36.93 |


## X4 - Encoder rounding offset R

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| R 0.40 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| R 0.30 | -0.27 | -0.47 | -0.59 | -0.07 | -0.35 |
| R 0.35 | -0.26 | -0.37 | -0.44 | -0.10 | -0.29 |
| R 0.45 | +0.56 | +0.68 | +0.80 | +0.28 | +0.58 |
| R 0.50 | +1.56 | +1.81 | +2.07 | +0.78 | +1.56 |


## X9 - Sign coding

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| direct bit (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| neighbour-sign contexts | -2.24 | -2.08 | -2.18 | -0.48 | -1.74 |

