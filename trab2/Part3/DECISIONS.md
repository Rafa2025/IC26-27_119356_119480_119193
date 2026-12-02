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
| L4 | ~~ICT~~ → **changed in M4 to a per-image KLT** (X3: −6.4 % ppm, −3.1 % palette against ICT). Originally: **Colour (PPM): ICT** (JPEG 2000 YCbCr), no subsampling, **component weights** = squared norm of each column of the inverse matrix (Y 3.000, Cb 3.258, Cr 2.476), so the rate control works on real RGB error. Grayscale / RAW: no transform | ICT is not orthonormal; without weights the step search would optimise the wrong error |
| L5 | **Transform: CDF 9/7, float lifting**, symmetric extension, any size (odd, 1-pixel). 5/3 is implemented only to be measured once | 9/7 is the PSNR choice for natural images; the 5/3 run decides if it ever wins (then reconsider) |
| L6 | **Levels: rule from the image size** (fixed in code), justified by an experiment | No per-image search; cheap |
| L7 | **Quantization: one global step Δ**, per subband Δ_b = Δ / sqrt(G_b · w_c) (G_b = synthesis energy of the subband, w_c = colour weight). Encoder rounding offset R (dead zone, start 0.4 as in audio; **M4: 0.30**, X4); decoder reconstruction offset (centroid) | Every coefficient then costs the same MSE per unit of step, the image analogue of "one step + Parseval" in the audio codec |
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
| M4 | Experiments + benchmarks vs JPEG, JPEG 2000, JPEG XL | numbers final (**done**: see M4 below, `results/`) |
| M5 | Improvements (RDOQ, mixing), parameter sweeps, fuzzing, stronger opponents | kept only what the benchmark justifies (**done**: see M5 below) |
| — | Report | submitted |

## Experiments

All settled in M4 (section M4 below, `experiments.py`).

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

## M4 – experiments (2026-11-30)

`python3 experiments.py ../ImageFiles all`: every variant encodes every image at
the same target PSNRs (28, 32, …, 48 dB; raw16 + 48.16) with the rate control,
and is compared with the defaults by BD-rate (Bjøntegaard, cubic fit of log
rate against PSNR; negative = fewer bits at equal PSNR), mean per group.
Groups: pgm8 (7), ppm natural (11), palette (23 Kodak `.256` + arial, all ≤ 256
colours), raw16 (4). Two rounds: the first against the M3 codec, then the
winners became the defaults and X3, X4, X9 were run again on top of them
(numbers below are from the second round where there is one).

| # | Question | Result (BD-rate, mean of the four groups unless noted) | Decision |
|---|---|---|---|
| X1 | 9/7 vs 5/3 | 5/3: +6.8 pgm8, +5.2 ppm, +4.4 palette, +1.5 raw16 (+4.5 %) | **9/7** (L5 confirmed) |
| X2 | Levels | fixed 3: +1.0 %; 4: −0.07; 5: −0.03; 6: +0.15; 7: +0.24. Only raw16 likes fewer levels (3: −1.2 %, 4 images) | **keep the rule** (≤ 32 px low band, ≤ 6 levels): within 0.1 % of the best fixed choice (L6 confirmed) |
| X3 | Colour (ppm, palette) | ICT: +6.4 ppm, +3.1 palette; no transform: +21 ppm, +63 palette (against KLT) | **per-image KLT** (L4 changed). PSNR is measured in RGB, where an orthonormal transform needs no weights and the per-image axes decorrelate better than the fixed YCbCr. Cost: 36 bytes of matrix |
| X4 | Rounding offset R | 0.15: +0.55; 0.20: +0.18; 0.25: −0.09; **0.30: −0.25**; 0.35: −0.24; 0.45: +0.52; 0.50: +1.42 (against 0.40) | **R = 0.30**: flat optimum 0.30–0.35, 0.30 best on the colour groups. The per-band θ (R1) moves the reconstruction to the centroid, so a wider dead zone costs little distortion |
| X6 | Contexts | none: +14.1 %; neighbours only: +2.3; + parent: +1.2; + luma: +0.7 (= no zero blocks); all but parent: +0.9 | **all four** (CTX_FLAGS 15) |
| X7 | Adaptation | counter, final shift 5: +0.54; 7: −0.08; fixed shift 4: +2.2, 5: +0.92, 6: +0.89 | **counter, final shift 6** (L9; shift 7 is within noise) |
| X9 | Sign coding | direct bit: +2.3 pgm8, +2.1 ppm, +2.2 palette, +0.5 raw16 (+1.8 %) against contexts | **neighbour-sign contexts** (SIGN_CTX 1) |

All M4 changes together against the M3 codec (KLT, sign contexts; before R):
−2.3 % pgm8, −8.7 % ppm, −5.4 % palette, −0.5 % raw16. R = 0.30 adds ≈ −0.25 %.

Bug found by the new KLT tests: images with both sides ≤ 32 px (0 wavelet
levels) decoded to flat grey: the gain table had no entry for level 0 (read
as 0, so the step was infinite). Fixed (gain 1); `test_dwt` checks level 0 and
the round-trip test now also requires PSNR ≥ 35 dB for steps ≤ 4 on 8-bit
data. No dataset image is that small, so the experiments are unaffected.

## M4 – speed (2026-11-30)

| # | Decision | Reason |
|---|---|---|
| T1 | **At most 4 threads by default** (`LOSSY_THREADS`; `OMP_NUM_THREADS` overrides) | Test machine: Core Ultra 7 255H, 16 cores, hybrid (P / E / low-power E). Peppers encode: 1 thread 0.30 s, 16 threads 0.28 s, 4 threads 0.13 s; 4 MP raw16: 1.06 / 1.12 / 0.54 s. With 16, each small parallel region waits for the slowest cores and idle threads spin through the serial entropy coding. Output identical for any count (R3) |
| R5 | **Rate-control search: secant instead of bisection.** PSNR falls ~20 dB per decade of step: that gives the next step until the target is bracketed, then regula falsi on log(step) (bisection every third round), stop within 0.005 dB of the (bias-corrected) target; each correction round starts from the last step | 24-round bisections (×5 corrections) made ~30–150 coefficient passes; now 7–23. Peppers 38 dB: 0.28 s → 0.06 s (4 threads). Accuracy unchanged: 230 runs, never below target, mean 0.006 dB above, max 0.03 |
| R6 | **PSNR of the real decode summed in integers** | A double OpenMP reduction depends on the thread count; the rate control compares it with the target |

## M4 – benchmark against the JPEG family (2026-11-30)

`python3 benchmark.py ../ImageFiles` (tables: `results/benchmark.md`; every R-D
point: `results/bench_points.csv`). All codecs decoded back and measured with
the `img_cmp` PSNR. JPEG = libjpeg-turbo 2.1.5 `cjpeg -optimize` (4:2:0 default,
and 4:4:4); JPEG 2000 = OpenJPEG 2.5.4 `opj_compress -I` (9/7) at 13 rates;
JPEG XL = libjxl 0.11.1 `cjxl -d` (effort 7; on 16 bits distances down to 0.01,
since its lossy mode saturates near 84 dB). Ours: `-p` 26…50 dB.

BD-rate against JPEG 2000 (%, negative = fewer bits at equal PSNR, 28–48 dB;
raw16 76–96 dB):

| codec | pgm8 | ppm | palette | raw16 |
|---|---|---|---|---|
| **ours** | **−7.5** | **−14.2** | **−9.9** | **−8.2** |
| JPEG XL | +0.5 | +50.4 | +33.2 | −7.2 |
| JPEG 4:4:4 | +44.7 | +69.0 | +69.2 | – |
| JPEG 4:2:0 | +44.7 | +179.3 (10/11 images) | +79.8 | – |

Best rate–distortion on every group. JPEG XL optimises perceptual quality (XYB),
not RGB PSNR, which explains its colour numbers; on raw16 its curve only
reaches ~84 dB, so its BD-rate there covers the lower part of the range only.

Time (s per megapixel, single thread, at ~38 dB) and peak memory:

| codec | encode pgm8 / ppm / raw16 | decode pgm8 / ppm / raw16 | memory (enc, MB, ppm / raw16) |
|---|---|---|---|
| ours | 0.15 / 0.46 / 0.13 | 0.09 / 0.17 / 0.05 | 40 / 141 |
| ours, 4 threads (default) | 0.11 / 0.28 / 0.07 | 0.08 / 0.16 / 0.05 | 40 / 143 |
| JPEG 2000 | 0.08 / 0.23 / 0.12 | 0.04 / 0.11 / 0.08 | 22 / 71 |
| JPEG XL | 0.35 / 0.34 / 0.33 | 0.03 / 0.04 / 0.02 | 66 / 258 |
| JPEG | 0.01 / 0.02 / – | 0.01 / 0.01 / – | 5 / – |

Our encoder costs about 2× JPEG 2000 single-threaded (the rate control's real
decodes and estimates), about the same as JPEG XL; the decoder is ~1.5× JPEG
2000, dominated by the serial context decoding (one stream, L12). Memory ≈ 16
bytes per sample at encode (coefficients, quantized values, reconstruction,
output), 2× JPEG 2000, below JPEG XL.

## M5 – improvements, sweeps and checks (2026-12-02)

Same method as M4 (`experiments.py`, BD-rate, four groups, 6 targets each;
tables in `results/experiments_m5.md`). Every change is a compile-time switch
whose old value reproduces the M4 files byte for byte.

| # | Question | Result (BD-rate against M4, mean of the four groups) | Decision |
|---|---|---|---|
| A1 | **RDOQ**: before coding, a dry run of the coder (same contexts and adapting models, no output) zeroes a ±1 when the error added, (u² − (u−1−θ)²)·Δ², is below λ × the bits saved; λ = K·(2 ln 2/12)·Δ² (high-rate slope of D(R)) | K 0.5: −0.23; **K 1: −1.57**; 1.5: −1.22; 2: +0.49; 3: +5.24. Also lowering \|q\| 2 → 1 and zeroing whole zero blocks that hold only ±1 (mode 7), K 1: **−1.91** (pgm8 −1.84, ppm −1.82, palette −2.44, raw16 −1.53) | **on, K 1, mode 7** (`RDOQ_K`, `RDOQ_MODE`). Encoder only, format unchanged |
| A2 | **Two-speed probability mixing** (fast and slow estimate, both limited by the counter while young, averaged) | 4/6: +0.41; 4/7: +0.03; 5/7: −0.11; 4/8: −0.13; **5/8: −0.22**; 5/9: −0.23; 6/8: −0.15 | **on, 5 / 8** (`MIX`): consistent on every group, no measurable time cost; 5/9 is within noise |
| A12 | Both | **−2.13** (pgm8 −2.07, ppm −2.01, palette −2.66, raw16 −1.79); the final M5 codec against M4: M4 needs +2.19 % | both are the defaults |
| A5 | Rounding offset of the LL band 0.4 / 0.5 | −0.02 / −0.02 | **no** (noise; LL is a tiny part of the data) |
| A8 | Zero-block size 4×4 / 16×16 | +0.51 / −0.01 | **keep 8×8** (C5 confirmed) |
| C1 | Levels rule: low band ≤ 16 / 64 px | +0.07 / +0.50 | **keep 32** (L6 confirmed) |
| C2 | θ in 6 bits | −0.02 | **keep 8** (noise; 8 bits is the safe side) |
| C3 | Unary bits before the escape 8 / 20 | −0.02 / +0.03 | **keep 14** (flat) |
| C4 | Probability precision 12 / 16 bits | +0.08 / +0.02 | **keep 15**. Much smaller than C9 expected: the counter adaptation rarely pushes a model to the extremes where 12 bits would cost |
| C5 | Rate-control tolerance CLOSE_DB 0.01 / 0.05 | BD −0.02 / 0.00; real decodes per file 3.06 / 2.50 (0.03) / 2.39; mean dB above 0.004 / 0.012 / 0.017 | **keep 0.03** (`results/closedb.md`) |
| X7 | Adaptation, again (on M4) | unchanged: counter shift 6 best among the single estimates | mixing (A2) replaces it |

| # | Decision | Reason |
|---|---|---|
| R7 | **Rate control: from the third real decode, a secant on the last two real points** (log step), aimed CLOSE_DB/3 above the target, instead of another bias-corrected search | With RDOQ the bias of the estimate changes with the step, and the search crept up from below (5 decodes: 37.26 → 37.99 → 37.997 → 37.9997 → 38.0002 dB). Now 3. 1920×1280 at 38 dB: 0.50 → 0.28 s. Files that needed ≤ 2 decodes are unchanged. Never below the target (276 runs), mean 0.012 dB above, max 0.03 |
| T2 | **Synthesis gains as a constant table** (`dwt.c`; `test_dwt` checks it against the measurement) | Every run recomputed them (an inverse transform of a 2^18-sample impulse per filter, level and band): ~20 ms, most of a small image's time. Lena decode 28 → 7.7 ms; output identical |
| T3 | **RDOQ dry run adapts the models only** (no range-coder arithmetic) | Same decisions; −8 % encode time on large images |
| B1 | **Memory: 10 bytes per sample at encode (was 18), 6 at decode (was 10.5); files byte-identical.** (1) The coder reads its contexts (neighbours, signs, parent, luma) from the quantized values instead of separate magnitude and sign planes; only the LL band keeps its residual magnitudes (LL-sized buffer). (2) PSNR and CRC are computed row by row from the reconstruction, no decoded-image buffer. (3) One int32 buffer per component holds the quantized values and then, in place, the reconstruction (encoder trials and decoder). (4) Since the trials destroy the quantized values, the final step is quantized again; RDOQ only lowers magnitudes by 1, so a 1-bit map per sample of where it did (kept for the two trials that can be final: 0.375 bytes per sample) rebuilds its result without a second RDOQ pass. (5) The CRC is computed only for trials that reach the target | Memory was our weakest number (raw16 encode 159 MB, JPEG 2000 71). Now raw16 92 / 57 MB (JPEG 2000 72 / 46), ppm 24 / 15 (22 / 15). Cost: encode +7…11 % single-threaded (the extra quantization and map), decode slightly faster |
| B2 | **No parallel entropy decoding** (streams per stripe) | Measured without changing the format (`STRIPES`: every band in N stripes with their own models and no context across borders, as N independent streams would have): 2 stripes +0.50 %, 4: +1.21 %, 8: +2.18 % (raw16 least, colour most), plus ~8 bytes per stream (length, coder flush), another ~0.5 % on small low-rate files. One stream per colour component would help colour images only and at most ~1.3× (the chroma contexts need the luma). Entropy decoding is most of our decode time, but we already decode faster than JPEG 2000: not worth half the RDOQ gain |

Benchmark with the M5 defaults (`results/benchmark.md`; M4 tables kept as
`results/benchmark_m4.md`). JPEG XL now also at effort 9 (`cjxl -e 9`, its
strongest practical setting; libjxl 0.11 cannot switch off its perceptual
tuning, and OpenJPEG has no PSNR option beyond `-I`).

| codec (BD-rate against JPEG 2000, %) | pgm8 | ppm | palette | raw16 |
|---|---|---|---|---|
| **ours M5** | **−9.3** | **−16.1** | **−12.3** | **−9.4** |
| ours M4 | −7.5 | −14.2 | −9.9 | −8.2 |
| JPEG XL | +0.5 | +50.4 | +33.2 | −7.2 |
| JPEG XL e9 | +1.6 | +48.9 | +32.9 | −8.7 |

Per image (`results/benchmark.md`): smaller than JPEG 2000 on every one of the
46 images (worst −1.8 %, a palette image; best −22.7 %), smaller than JPEG XL
on 45 of 46 (the exception: one raw16 image, +3.7 % against e7, +5.7 % against e9).

| s/MP, one thread (M5, with B1) | encode pgm8 / ppm / raw16 | decode pgm8 / ppm / raw16 | memory enc ppm / raw16 MB | memory dec ppm / raw16 MB |
|---|---|---|---|---|
| ours | 0.15 / 0.47 / 0.24 | 0.03 / 0.09 / 0.05 | 24 / 92 | 15 / 57 |
| ours, 4 threads | 0.10 / 0.32 / 0.16 | 0.03 / 0.08 / 0.05 | 24 / 93 | 16 / 57 |
| ours before B1 | 0.14 / 0.43 / 0.22 | 0.03 / 0.10 / 0.05 | 40 / 159 | 23 / 92 |
| JPEG 2000 | 0.09 / 0.24 / 0.12 | 0.04 / 0.12 / 0.08 | 22 / 72 | 15 / 46 |
| JPEG XL e7 / e9 | 0.37 / 1.6 | 0.03 / 0.02–0.05 | 66 / 258 (e9: 213 / 1123) | 14 / 46 |

The decoder is now faster than JPEG 2000 on every group (the gain table, T2);
RDOQ makes the 16-bit encode slower (M4 0.13 → 0.24 s/MP); memory is now
close to JPEG 2000 (B1). Threads
(`results/threads.md`): 3–4 remain the best count on this machine (T1
confirmed); output identical for 1–16 threads.

Checks:
- `test_roundtrip.py` also runs real-size 16-bit PGM and PPM (the dataset has
  16 bits only as RAW): the raw16 1124² image as PGM, peppers × 257 as PPM,
  peppers' green × 16 as a 12-bit PGM. At equal PSNR the 16-bit copy of an
  8-bit image costs the same as the original (0.372 vs 0.372 bpp at 33.4 dB).
  Note on `-q` (R4): for 16 bits it targets the same error in LSBs as for 8
  bits, so an 8-bit image stored in 16 bits is coded nearly losslessly at any q
  (peppers × 257, q = 25: 26 bpp). Real 16-bit content (raw16) is what R4 was
  tuned for.
- `fuzz_dec.py` (sanitizer build): 15 981 damaged files (bit flips, random
  bytes and runs, zero runs, truncation, appended bytes, chunks duplicated or
  removed) from 16 seed files: 15 909 rejected, 72 decoded to the unchanged
  image, 0 crashes, sanitizer reports, hangs or wrong images accepted
  (`results/fuzz.md`).
