# Part 3 – Lossy image codec: decision log

Every decision, the options considered and the reason.
Status: **decided** (agreed), **open** (to be settled by an experiment).
Rate is in bits per pixel (bpp) = compressed bits / (rows × cols); for PPM a pixel
is the three channels together. Distortion is PSNR as computed by `Part1/img_cmp.py`.

Image groups (as in Part 2): `pgm8` (7 grayscale 8-bit), `ppm natural` (11 colour
photos), `palette` (23 Kodak `.256` + `arial.ppm`, reported separately), `raw16`
(4 grayscale 16-bit RAW).

---

## Decided (2026-11-30)

| # | Decision | Reason |
|---|---|---|
| L1 | **Architecture: the audio codec's strategy applied to images** – wavelet transform, one global quantization step weighted per subband, one-pass context-adaptive coding of the quantized coefficients, rate control by a step search. **No EBCOT / bitplanes / PCRD.** | Grading is bpp vs PSNR, speed and memory; EBCOT mainly buys embedding (truncation, layers), which is not graded. A non-embedded context coder matches JPEG 2000 on PSNR with far less code and time, and reuses tested parts of the audio codec (ranked 1st). |
| L2 | **Reuse our own code**: Part 2 `imgfile.c` (RAW / PGM / PPM, 8 / 16 bpp, byte order) compiled from `../Part2`, and the trab1 adaptive binary range coder | Tested code; "from scratch" means no external libraries |
| L3 | **PSNR definition = `img_cmp`**: peak = 2^bpp − 1, one MSE over all samples (all channels together) | The tool we report with; the target and the measurement must agree |
| L4 | **Colour (PPM): ICT** (JPEG 2000 YCbCr), no subsampling, **component weights** = squared norm of each column of the inverse matrix (Y 3.000, Cb 3.258, Cr 2.476), so the rate control works on real RGB error. Grayscale / RAW: no transform | ICT is not orthonormal; without weights the step search would optimise the wrong error |
| L5 | **Transform: CDF 9/7, float lifting**, symmetric extension, any size (odd, 1-pixel). 5/3 is implemented only to be measured once | 9/7 is the PSNR choice for natural images; the 5/3 run decides if it ever wins (then reconsider) |
| L6 | **Levels: rule from the image size** (fixed in code), justified by an experiment | No per-image search; cheap |
| L7 | **Quantization: one global step Δ**, per subband Δ_b = Δ / sqrt(G_b · w_c) (G_b = synthesis energy of the subband, w_c = colour weight). Encoder rounding offset R (dead zone, start 0.4 as in audio); decoder reconstruction offset (centroid) | Every coefficient then costs the same MSE per unit of step, the image analogue of "one step + Parseval" in the audio codec |
| L8 | **Coefficient coding: one pass per coefficient**, binarized as zero flag / sign / unary magnitude / Exp-Golomb escape (as in audio). Contexts from already-coded neighbours in the same subband **and the parent coefficient** in the coarser subband; cheap skipping of all-zero regions | One pass instead of ~3 per bitplane; inter-scale context is what makes wavelet coders competitive |
| L9 | **Entropy coder adaptation: fixed shift and counter-based (adaptive rate) both implemented**, compile-time switch, keep the better (experiment) | Counter-based learns faster from a cold start; measure it |
| L10 | **`-q` → target PSNR**, linear in dB between P_min and P_max. P_max = rounding ceiling − 9 dB, ceiling = 10·log10(12 · peak²) (8-bit: ≈ 50 dB, RMS error ≈ 0.8: visually perfect but never near lossless). P_min per bit depth chosen on the dataset so that q = 1 gives ≈ 0.1–0.2 bpp; the 16-bit range is measured on raw16 before it is fixed | Same q behaves sensibly for 8 and 16 bit; q = 100 never approaches lossless |
| L11 | **Rate control: bisection on Δ** with the coefficient-domain error estimate (gains × colour weights), **the output-rounding correction from the audio codec, and a mandatory real-decode check** from the start | The audio codec missed high targets by up to 0.33 dB without these |
| L12 | **Threads: OpenMP** for colour transform, DWT, quantization and the step search (deterministic); **one entropy-coded stream for the whole image** (changed in M2 from "one per subband": with one coder the models of a set carry over from band to band and from Y to Cb/Cr, and the format has no per-band lengths); the coefficient coder is serial; output identical for any thread count | Compression first; splitting streams restarts contexts. Entropy coding is a small part of the time (encode ≈ 0.1–0.2 s for 512×768) |
| L13 | **Build: `-O3`, no `-march=native`, `-ffp-contract=off`** | Same float results on any machine; no illegal-instruction risk |
| L14 | **Not done**: quality layers, progressive decoding, post-filter, per-image filter/level search, EBCOT | Not graded, or not expected to raise PSNR |
| L15 | **Straight to C** (no Python prototype); experiments through compile-time / command-line switches | Audio codec as template |

## Milestones (due 17 Dec)

| | Milestone | Done when |
|---|---|---|
| M1 | I/O, colour, DWT round trip, quantize → dequantize → PSNR (no coding), entropy estimate | DWT reconstruction error < 1e-3 on all sizes; estimated PSNR ≈ real PSNR |
| M2 | Context coder + decoder | encode → decode works on every image (**done**: `test_roundtrip.py`, also under sanitizers) |
| M3 | Rate control, `-q` mapping, reconstruction offset | achieved PSNR ≥ target, within 0.1 dB (**done**: never below, ≤ 0.03 dB above on 168 runs; see M3 below) |
| M4 | Experiments + benchmarks vs JPEG, JPEG 2000, JPEG XL | numbers final |
| — | Report | submitted |

## Open (experiments)

| # | Question | Experiment |
|---|---|---|
| X1 | 9/7 vs 5/3 | both on all groups, BD-rate |
| X2 | Number of levels | 3..7 on all groups |
| X3 | ICT vs per-image KLT vs none (PPM) | BD-rate on ppm natural |
| X4 | Encoder rounding offset R | 0.3..0.5 |
| X6 | Contexts | none / neighbours / + parent / + luma for chroma / zero blocks (`-DCTX_FLAGS=`, bits 0–3) |
| X7 | Coder adaptation | fixed shift 4, 5, 6 vs counter-based (`-DADAPT_COUNTER=`, `-DPROB_SHIFT=`) |
| X9 | Sign coding | direct bit (now) vs context from neighbour signs |

## M2 – coefficient coder and file format (2026-11-30)

| # | Decision | Reason |
|---|---|---|
| C1 | **Order**: Y, then Cb, Cr; inside a component, LL then detail bands coarse → fine | Parent and luma are known when a coefficient is coded |
| C2 | **LL band**: MED prediction (JPEG-LS) from decoded LL values, residual coded with its own model set | LL values are large and smooth; the residual is small |
| C3 | **Binarization** (audio codec): zero flag, sign (direct bit), unary `|v|>1 … >14`, Exp-Golomb of `|v|−15` (adaptive prefix, direct suffix) | Tested design; the escape keeps any value codable |
| C4 | **Contexts** (no side information): neighbours m = 2|L|+2|U|+|UL|+|UR|+|L2|+|U2| (magnitudes capped at 15) → 8 classes; parent magnitude 0/1/2+; for Cb/Cr +3 if the luma coefficient at the same position is non-zero. Zero flag uses neighbours × parent/luma; unary bits use neighbours. Model sets: (luma, chroma) × (LL, level 1, level 2, level ≥ 3) | Standard wavelet-coder contexts (neighbours + parent) |
| C5 | **Zero blocks**: 8×8 blocks per band, one flag each (context: left block, upper block, parent 4×4 region non-zero); per row of blocks, flags first, then the coefficients line by line | Cheap skipping of the many empty high-band regions while keeping raster order for the neighbour context |
| C6 | **Format**: 32-byte header (magic `IC3W`, version, kind, bpp, byte order, channels, colour, filter, levels, rows, cols, maxval, step as float32, CRC-32), then the range-coder stream (coefficients + per-band θ, M3). The encoder quantizes with the float32 step it stores | The decoder rebuilds exactly the image the encoder measured |
| C7 | **Output format = input format** (RAW keeps its byte order, PNM header regenerated without comments) | Assignment; comments carry no image data |
| C8 | **Decoder robustness**: every header field validated, the stream must be consumed exactly, no output file on error | As in Part 2 |
| C9 | **Range coder: 15-bit probabilities** (audio codec: 11) | Most coefficients are zero: an 11-bit model cannot code a near-certain bit for less than ~0.02 bit; 15-bit gets ~0.001 |
| C10 | **CRC-32 of the decoded samples** in the header: the encoder computes it on the image it rebuilt itself, the decoder checks it before writing | Without it ~4 % of random bit flips (mostly in step / θ) decoded silently to a different image; now every damage that changes the output is rejected. Cost: 4 bytes, one pass over the samples. It also checks encoder/decoder agreement end to end |

First numbers (M2, `-s` step, no rate control, θ = 0):
- Real rate ≈ 22 % below the order-0 estimate of M1 (Lena 0.51 vs 0.65 bpp at the same step).
- Lena gray: 37.49 dB at 16798 bytes; OpenJPEG 9/7 (`-I`): 37.41 dB at 16780 bytes.
- Peppers colour: ≈ 32.84 dB at 0.99 bpp; OpenJPEG 32.95 dB. Level with JPEG 2000 before any M3 tuning.

## M3 – rate control, `-q`, reconstruction offset (2026-11-30)

| # | Decision | Reason |
|---|---|---|
| R1 | **Reconstruction offset (X5, settled): one θ per band and component**, the centroid mean(|c|/Δ_b − |q|) of its non-zero values, 8 bits (θ = t/256, −0.5 ≤ θ < 0.5), sent in the range-coder stream after the band, only for bands with a non-zero value. `-T` forces one θ for all bands (experiments) | Measured at fixed step (coefficient domain), gain over θ = 0: global θ ≤ 0.01 dB (R = 0.4 already puts the bin midpoint near the centroid); per band +0.03…0.07 dB; per band × {|q| = 1, ≥ 2} only +0.01 more for twice the side information. Real file: Lena step 16, +0.03 dB at the same size |
| R2 | **Rate control** (`ratectl.c`): search on the coefficient-domain estimate (with per-band θ and the audio codec's output-rounding correction), then **bias correction with real decodes**: bias = real − estimate at the tried step, search again for target − bias; stop within 0.03 dB above target (≤ 5 decodes); if still above, ≤ 4 real-decode bisections; if never reached, shrink by the miss | The estimate's error depends on the image (ICT, clipping, non-orthogonal 9/7: −0.45…+0.4 dB). The audio codec's "shrink 0.5% / grow" took up to 21 decodes and overshot colour images by up to 0.48 dB (wasted rate) |
| R3 | **All sums in a fixed order** (per row, then added serially) | Output byte-identical for 1, 3, 16 threads (checked), as L12 requires |
| R4 | **`-q` mapping (X8, settled)**: P(q) linear from P_min = 28 + 20·log10(peak/255) to P_max = 10·log10(12·peak²) − 9. 8-bit 28.0…49.9 dB, 16-bit 76.2…98.1 dB. Default q = 75. `-p dB` (target directly) and `-s step` (no rate control) for experiments | One rule for every depth (same error relative to the peak, like P_max). P_min = 28: median q = 1 rate pgm8 0.10, ppm 0.22, Kodak 0.13 bpp (goal 0.1–0.2). 16 bits: three of the four raw16 images (mostly empty sky) only reach 0.1 bpp at 77–83 dB, so 76.2 fits; ERIS (high dynamic range) is the outlier |

Rate control on all images (q = 1, 25, 50, 75, 100 and targets 28/35/42/49.9 dB): never below the target, mean 0.006 dB above, max 0.05; 2–3 real decodes on average.

Median bpp per q:

| q | pgm8 | ppm natural | Kodak | raw16 |
|---|---|---|---|---|
| 1 | 0.10 | 0.22 | 0.13 | 0.56 |
| 25 | 0.25 | 0.95 | 0.51 | 1.34 |
| 50 | 0.79 | 3.55 | 1.90 | 2.30 |
| 75 | 1.70 | 6.57 | 4.37 | 3.28 |
| 100 | 2.77 | 9.72 | 7.38 | 4.29 |

Time / memory (16 threads): peppers 512² colour 0.18–0.40 s encode, 0.06–0.08 s decode, 16 MB; 4200×2154 16-bit ≈ 1.1 s encode, 0.3 s decode, 150 MB.
