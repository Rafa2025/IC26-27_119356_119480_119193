## X3 - Colour transform

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | ppm | palette | mean |
|---|---|---|---|
| KLT per image (base) | +0.00 | +0.00 | +0.00 |
| ICT | +6.44 | +3.11 | +4.78 |
| none (RGB) | +20.98 | +63.43 | +42.21 |


## X4 - Encoder rounding offset R

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| R 0.40 (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| R 0.15 | +0.75 | +0.66 | +0.25 | +0.55 | +0.55 |
| R 0.20 | +0.33 | +0.24 | -0.10 | +0.25 | +0.18 |
| R 0.25 | +0.00 | -0.06 | -0.34 | +0.04 | -0.09 |
| R 0.30 | -0.20 | -0.30 | -0.43 | -0.07 | -0.25 |
| R 0.35 | -0.23 | -0.28 | -0.35 | -0.10 | -0.24 |
| R 0.45 | +0.52 | +0.54 | +0.71 | +0.29 | +0.52 |
| R 0.50 | +1.47 | +1.56 | +1.88 | +0.78 | +1.42 |


## X9 - Sign coding

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| neighbour-sign contexts (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| direct bit | +2.30 | +2.08 | +2.22 | +0.49 | +1.77 |


## M4 - All M4 decisions against the M3 codec

BD-rate against the first row (%, negative = smaller files at equal PSNR); mean over the images of each group.

| variant | pgm8 | ppm | palette | raw16 | mean |
|---|---|---|---|---|---|
| M4 defaults (base) | +0.00 | +0.00 | +0.00 | +0.00 | +0.00 |
| M3 (ICT, direct sign, R 0.4) | +2.30 | +8.70 | +5.42 | +0.49 | +4.23 |

