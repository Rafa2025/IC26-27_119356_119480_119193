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
| L12 | **Threads: OpenMP** for colour transform, DWT and the step search (deterministic); **one entropy-coded stream per subband** (not split for threads); output identical for any thread count | Compression first; splitting streams restarts contexts |
| L13 | **Build: `-O3`, no `-march=native`, `-ffp-contract=off`** | Same float results on any machine; no illegal-instruction risk |
| L14 | **Not done**: quality layers, progressive decoding, post-filter, per-image filter/level search, EBCOT | Not graded, or not expected to raise PSNR |
| L15 | **Straight to C** (no Python prototype); experiments through compile-time / command-line switches | Audio codec as template |

## Milestones (due 17 Dec)

| | Milestone | Done when |
|---|---|---|
| M1 | I/O, colour, DWT round trip, quantize → dequantize → PSNR (no coding), entropy estimate | DWT reconstruction error < 1e-3 on all sizes; estimated PSNR ≈ real PSNR |
| M2 | Context coder + decoder | encode → decode works on every image |
| M3 | Rate control, `-q` mapping, reconstruction offset | achieved PSNR ≥ target, within 0.1 dB |
| M4 | Experiments + benchmarks vs JPEG, JPEG 2000, JPEG XL | numbers final |
| — | Report | submitted |

## Open (experiments)

| # | Question | Experiment |
|---|---|---|
| X1 | 9/7 vs 5/3 | both on all groups, BD-rate |
| X2 | Number of levels | 3..7 on all groups |
| X3 | ICT vs per-image KLT vs none (PPM) | BD-rate on ppm natural |
| X4 | Encoder rounding offset R | 0.3..0.5 |
| X5 | Reconstruction offset | none / global / per subband |
| X6 | Contexts | none / neighbours / + parent |
| X7 | Coder adaptation | fixed shift 4, 5, 6 vs counter-based |
| X8 | P_min / P_max per bit depth | bpp at q = 1 and q = 100 per group |
