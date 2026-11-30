## BD-rate against JPEG 2000 (%, negative = fewer bits at equal PSNR)

PSNR range: 28..48 dB (raw16: 76.2..96.2), limited to what both curves cover; mean over the images of each group; (n/N) = only n of the N images overlap the reference by at least 0.5 dB.

| codec | pgm8 | ppm | palette | raw16 |
|---|---|---|---|---|
| ours | -7.5 | -14.2 | -9.9 | -8.2 |
| JPEG | +44.7 | +179.3 (10/11) | +79.8 | - |
| JPEG 444 | +44.7 | +69.0 | +69.2 | - |
| JPEG 2000 | +0.0 | +0.0 | +0.0 | +0.0 |
| JPEG XL | +0.5 | +50.4 | +33.2 | -7.2 |

## Time and memory at ~38 dB (raw16: ~86 dB)

Seconds per megapixel (mean over the group), peak memory in MB (max over the group); single-threaded unless stated.

| codec | group | encode s/MP | decode s/MP | encode MB | decode MB |
|---|---|---|---|---|---|
| ours | pgm8 | 0.154 | 0.085 | 43 | 26 |
| ours | ppm | 0.458 | 0.170 | 40 | 23 |
| ours | palette | 0.374 | 0.118 | 23 | 14 |
| ours | raw16 | 0.125 | 0.053 | 141 | 92 |
| JPEG | pgm8 | 0.008 | 0.005 | 7 | 2 |
| JPEG | ppm | 0.021 | 0.013 | 5 | 2 |
| JPEG | palette | 0.015 | 0.009 | 4 | 2 |
| JPEG 444 | pgm8 | 0.007 | 0.004 | 7 | 2 |
| JPEG 444 | ppm | 0.022 | 0.013 | 7 | 2 |
| JPEG 444 | palette | 0.017 | 0.010 | 5 | 2 |
| JPEG 2000 | pgm8 | 0.082 | 0.036 | 22 | 16 |
| JPEG 2000 | ppm | 0.227 | 0.112 | 22 | 15 |
| JPEG 2000 | palette | 0.195 | 0.087 | 14 | 11 |
| JPEG 2000 | raw16 | 0.116 | 0.076 | 71 | 46 |
| JPEG XL | pgm8 | 0.346 | 0.026 | 161 | 19 |
| JPEG XL | ppm | 0.344 | 0.040 | 66 | 14 |
| JPEG XL | palette | 0.336 | 0.031 | 52 | 12 |
| JPEG XL | raw16 | 0.332 | 0.018 | 258 | 46 |
| ours (default threads) | pgm8 | 0.106 | 0.080 | 43 | 27 |
| ours (default threads) | ppm | 0.276 | 0.163 | 40 | 24 |
| ours (default threads) | palette | 0.217 | 0.111 | 23 | 14 |
| ours (default threads) | raw16 | 0.070 | 0.050 | 143 | 94 |
