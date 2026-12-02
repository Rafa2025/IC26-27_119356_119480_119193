## BD-rate against JPEG 2000 (%, negative = fewer bits at equal PSNR)

PSNR range: 28..48 dB (raw16: 76.2..96.2), limited to what both curves cover; mean over the images of each group; (n/N) = only n of the N images overlap the reference by at least 0.5 dB.

| codec | pgm8 | ppm | palette | raw16 |
|---|---|---|---|---|
| ours | -9.3 | -16.1 | -12.3 | -9.4 |
| JPEG | +44.7 | +179.3 (10/11) | +79.8 | - |
| JPEG 444 | +44.7 | +69.0 | +69.2 | - |
| JPEG 2000 | +0.0 | +0.0 | +0.0 | +0.0 |
| JPEG XL | +0.5 | +50.4 | +33.2 | -7.2 |
| JPEG XL e9 | +1.6 | +48.9 | +32.9 | -8.7 |

## Per image: BD-rate of ours against each codec (%)

mean / worst / best over the images of the group; wins = images where ours is smaller.

| against | group | mean | worst | best | wins |
|---|---|---|---|---|---|
| JPEG | pgm8 | -37.0 | -19.8 | -46.1 | 7/7 |
| JPEG | ppm | -68.1 | -50.0 | -85.1 | 10/10 (of 11) |
| JPEG | palette | -50.5 | -27.6 | -63.3 | 24/24 |
| JPEG 444 | pgm8 | -37.0 | -19.8 | -46.1 | 7/7 |
| JPEG 444 | ppm | -47.9 | -33.1 | -58.9 | 11/11 |
| JPEG 444 | palette | -47.2 | -28.8 | -57.0 | 24/24 |
| JPEG 2000 | pgm8 | -9.3 | -5.4 | -11.7 | 7/7 |
| JPEG 2000 | ppm | -16.1 | -4.0 | -22.7 | 11/11 |
| JPEG 2000 | palette | -12.3 | -1.8 | -18.9 | 24/24 |
| JPEG 2000 | raw16 | -9.4 | -4.0 | -12.7 | 4/4 |
| JPEG XL | pgm8 | -8.8 | -1.4 | -21.6 | 7/7 |
| JPEG XL | ppm | -44.3 | -37.0 | -54.6 | 11/11 |
| JPEG XL | palette | -32.9 | -9.8 | -53.4 | 24/24 |
| JPEG XL | raw16 | -3.6 | +3.7 | -9.8 | 3/4 |
| JPEG XL e9 | pgm8 | -9.8 | -0.1 | -21.4 | 7/7 |
| JPEG XL e9 | ppm | -43.1 | -36.5 | -52.6 | 11/11 |
| JPEG XL e9 | palette | -33.0 | -10.2 | -52.3 | 24/24 |
| JPEG XL e9 | raw16 | -1.6 | +5.7 | -9.4 | 3/4 |

## Time and memory at ~38 dB (raw16: ~86 dB)

Seconds per megapixel (mean over the group), peak memory in MB (max over the group); single-threaded unless stated.

| codec | group | encode s/MP | decode s/MP | encode MB | decode MB |
|---|---|---|---|---|---|
| ours | pgm8 | 0.149 | 0.029 | 27 | 17 |
| ours | ppm | 0.472 | 0.094 | 24 | 15 |
| ours | palette | 0.378 | 0.078 | 14 | 10 |
| ours | raw16 | 0.237 | 0.052 | 92 | 57 |
| JPEG | pgm8 | 0.008 | 0.005 | 7 | 2 |
| JPEG | ppm | 0.023 | 0.014 | 5 | 2 |
| JPEG | palette | 0.016 | 0.010 | 4 | 3 |
| JPEG 444 | pgm8 | 0.008 | 0.005 | 7 | 2 |
| JPEG 444 | ppm | 0.024 | 0.014 | 6 | 3 |
| JPEG 444 | palette | 0.019 | 0.011 | 5 | 3 |
| JPEG 2000 | pgm8 | 0.087 | 0.038 | 22 | 16 |
| JPEG 2000 | ppm | 0.235 | 0.115 | 22 | 15 |
| JPEG 2000 | palette | 0.206 | 0.091 | 14 | 11 |
| JPEG 2000 | raw16 | 0.121 | 0.079 | 72 | 46 |
| JPEG XL | pgm8 | 0.365 | 0.027 | 162 | 19 |
| JPEG XL | ppm | 0.352 | 0.043 | 66 | 14 |
| JPEG XL | palette | 0.348 | 0.033 | 52 | 12 |
| JPEG XL | raw16 | 0.333 | 0.018 | 258 | 46 |
| JPEG XL e9 | pgm8 | 1.547 | 0.030 | 673 | 19 |
| JPEG XL e9 | ppm | 1.626 | 0.043 | 213 | 14 |
| JPEG XL e9 | palette | 1.557 | 0.034 | 127 | 12 |
| JPEG XL e9 | raw16 | 1.235 | 0.019 | 1123 | 46 |
| ours (default threads) | pgm8 | 0.098 | 0.028 | 27 | 17 |
| ours (default threads) | ppm | 0.324 | 0.081 | 24 | 16 |
| ours (default threads) | palette | 0.265 | 0.065 | 15 | 10 |
| ours (default threads) | raw16 | 0.156 | 0.048 | 93 | 57 |
