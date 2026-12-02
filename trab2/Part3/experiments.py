#!/usr/bin/env python3
"""
experiments.py - the design experiments of DECISIONS.md (M4), reproducible.

  python3 experiments.py ../ImageFiles X1 X3 ...     # some experiments
  python3 experiments.py ../ImageFiles all           # all of them
  python3 experiments.py ../ImageFiles all --jobs 8 --groups pgm8,ppm

Every variant encodes every image of the groups at the same target PSNRs
(-p; the rate control lands within 0.05 dB above), and is compared with the
baseline (the codec's defaults) by the Bjontegaard delta rate (BD-rate, %):
the average rate difference at equal PSNR, from cubic fits of log(rate)
against PSNR (VCEG-M33). Negative = fewer bits than the baseline.

Compile-time variants are built into exp/build/<name>/; command-line ones use
the normal build. Every encode result is cached in exp/cache.json (keyed on a
hash of the source code, so a code change invalidates it), so a run
only does what is new. Tables are printed and written to exp/<X>.md.

Image groups (as in DECISIONS.md): pgm8, ppm (natural colour photos), palette
(Kodak .256 + arial.ppm: 256-colour images), raw16. Targets: 28..48 dB in
steps of 4 for 8 bits; the same + 48.16 dB (= 20 log10(65535/255)) for 16 bits.
"""
import argparse
import glob
import gzip
import hashlib
import json
import math
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.join(HERE, "exp")
TARGETS_8 = [28, 32, 36, 40, 44, 48]
OFFSET_16 = 20 * math.log10(65535 / 255)

# name -> (compile-time -D flags, encoder arguments)
BASE = ({}, [])
EXPERIMENTS = {
    "X1": ("Wavelet filter", {"9/7 (base)": BASE, "5/3": ({}, ["-f", "53"])}),
    "X2": ("Wavelet levels", {"rule (base)": BASE, **{f"{l} levels": ({}, ["-l", str(l)]) for l in (3, 4, 5, 6, 7)}}),
    "X3": ("Colour transform", {"KLT per image (base)": BASE, "ICT": ({}, ["-c", "ict"]),
                                "none (RGB)": ({}, ["-c", "none"])}),
    "X4": ("Encoder rounding offset R", {"R 0.30 (base)": BASE,
                                         **{f"R {r:.2f}": ({}, ["-R", str(r)])
                                            for r in (0.15, 0.20, 0.25, 0.35, 0.40, 0.45, 0.50)}}),
    "X6": ("Contexts (CTX_FLAGS: 1 neighbours, 2 parent, 4 luma, 8 zero blocks)", {
        "all, 15 (base)": BASE, "none, 0": ({"CTX_FLAGS": 0}, []), "neighbours, 1": ({"CTX_FLAGS": 1}, []),
        "+ parent, 3": ({"CTX_FLAGS": 3}, []), "+ luma, 7": ({"CTX_FLAGS": 7}, []),
        "all but parent, 13": ({"CTX_FLAGS": 13}, [])}),
    "X7": ("Probability adaptation", {"counter, final shift 6 (base)": BASE,
                                      **{f"counter, final shift {s}": ({"ADAPT_COUNTER": 1, "PROB_SHIFT": s}, []) for s in (5, 7)},
                                      **{f"fixed shift {s}": ({"ADAPT_COUNTER": 0, "PROB_SHIFT": s}, []) for s in (4, 5, 6)}}),
    "X9": ("Sign coding", {"neighbour-sign contexts (base)": BASE, "direct bit": ({"SIGN_CTX": 0}, [])}),
    "M4": ("All M4 decisions against the M3 codec",
           {"M4 defaults (base)": BASE, "M3 (ICT, direct sign, R 0.4)": ({"SIGN_CTX": 0}, ["-c", "ict", "-R", "0.4"])}),
    # ---- M5: improvements (A) and parameter sweeps for the report (C)
    # A1-A12 were run with RDOQ and mixing off (RDOQ_K 0, MIX 0, the M4 codec); now
    # both are the defaults, so "base" below means the M5 codec.
    "M5": ("All M5 decisions against the M4 codec",
           {"M5 defaults (base)": BASE, "M4 (no RDOQ, no mixing)": ({"RDOQ_K": 0, "MIX": 0}, [])}),
    "B2": ("Cost of N independent stripes per band (own models, no context across borders; one stream still)",
           {"1 stripe (base)": BASE, **{f"{n} stripes": ({"STRIPES": n}, []) for n in (2, 4, 8)}}),
    "A1": ("Rate-distortion optimised quantization (RDOQ_K = lambda multiplier)",
           {"off (base)": BASE, **{f"K {k}": ({"RDOQ_K": k}, []) for k in (0.5, 1, 1.5, 2, 3)}}),
    "A1b": ("RDOQ: lambda multiplier x decisions (mode 1: +-1 -> 0; 2: also 2 -> 1; 4: also whole zero blocks)",
            {"off (base)": BASE, **{f"K {k}, mode {m}": ({"RDOQ_K": k, "RDOQ_MODE": m}, [])
                                    for k in (0.75, 1, 1.25) for m in (1, 3, 5, 7)}}),
    "A12": ("RDOQ and mixing together", {
        "off (base)": BASE, "RDOQ K 1 mode 7": ({"RDOQ_K": 1, "RDOQ_MODE": 7}, []),
        "mix 5 / 8": ({"MIX": 1, "MIX_FAST": 5, "MIX_SLOW": 8}, []),
        "both": ({"RDOQ_K": 1, "RDOQ_MODE": 7, "MIX": 1, "MIX_FAST": 5, "MIX_SLOW": 8}, [])}),
    "A2b": ("Two-speed probability mixing, slower pairs",
            {"one estimate, shift 6 (base)": BASE,
             **{f"mix {f} / {s}": ({"MIX": 1, "MIX_FAST": f, "MIX_SLOW": s}, []) for f, s in ((5, 9), (6, 8), (6, 9))}}),
    "A2": ("Two-speed probability mixing (fast / slow shift)",
           {"one estimate, shift 6 (base)": BASE,
            **{f"mix {f} / {s}": ({"MIX": 1, "MIX_FAST": f, "MIX_SLOW": s}, []) for f, s in ((4, 6), (4, 7), (5, 7), (4, 8), (5, 8))}}),
    "A5": ("Rounding offset of the LL band", {"same as the others, 0.30 (base)": BASE,
                                              **{f"R_LL {r}": ({"R_LL": r}, []) for r in (0.4, 0.5)}}),
    "A8": ("Zero-block size", {"8x8 (base)": BASE, "4x4": ({"CC_ZB": 4}, []), "16x16": ({"CC_ZB": 16}, [])}),
    "C1": ("Levels rule: low band at most N px", {"32 (base)": BASE, "16": ({"LEVELS_MIN_LL": 16}, []),
                                                  "64": ({"LEVELS_MIN_LL": 64}, [])}),
    "C2": ("Precision of the reconstruction offset theta", {"8 bits (base)": BASE, "6 bits": ({"THETA_BITS": 6}, [])}),
    "C3": ("Unary bits before the Exp-Golomb escape", {"14 (base)": BASE, "8": ({"CC_NUNARY": 8}, []),
                                                      "20": ({"CC_NUNARY": 20}, [])}),
    "C4": ("Probability precision of the range coder", {"15 bits (base)": BASE, "12 bits": ({"RC_PROB_BITS": 12}, []),
                                                        "16 bits": ({"RC_PROB_BITS": 16}, [])}),
    "C5": ("Rate-control stop tolerance (dB above target)", {"0.03 (base)": BASE, "0.01": ({"CLOSE_DB": 0.01}, []),
                                                             "0.05": ({"CLOSE_DB": 0.05}, [])}),
}
COLOUR_ONLY = {"X3"}

# These were measured on the M4 codec (before RDOQ and mixing became the
# defaults in M5): every variant, the base included, keeps them off unless it
# sets them itself, so the tables can be reproduced.
M4_BASED = {"X7", "A1", "A1b", "A12", "A2", "A2b", "A5", "A8", "C1", "C2", "C3", "C4", "C5"}
for _x in M4_BASED:
    _t, _v = EXPERIMENTS[_x]
    EXPERIMENTS[_x] = (_t, {k: ({"RDOQ_K": 0, "MIX": 0, **f}, a) for k, (f, a) in _v.items()})


# ------------------------------------------------------------------ images
def images(folder, groups, tmp):
    g = {"pgm8": sorted(glob.glob(f"{folder}/imgs-pgm8/*.pgm")),
         "ppm": sorted(f for f in glob.glob(f"{folder}/imgs-ppm/*.ppm") if not f.endswith("arial.ppm")),
         "palette": sorted(glob.glob(f"{folder}/imgs-ppm/kodak/*.ppm.gz")) + glob.glob(f"{folder}/imgs-ppm/arial.ppm"),
         "raw16": sorted(glob.glob(f"{folder}/imgs-raw16/*.raw"))}
    out = []
    for name in groups:
        for f in g[name]:
            src, args = f, []
            if f.endswith(".gz"):
                src = os.path.join(tmp, os.path.basename(f)[:-3])
                if not os.path.exists(src):
                    with open(src, "wb") as o:
                        o.write(gzip.open(f).read())
            m = re.search(r"u16(be|le)-1x(\d+)x(\d+)", f)
            if m:
                args = ["-rows", m[2], "-cols", m[3], "-bpp", "16", f"-{m[1]}"]
            out.append((name, os.path.basename(f), src, args))
    return out


def targets(group):
    return [t + OFFSET_16 for t in TARGETS_8] if group == "raw16" else TARGETS_8


# ------------------------------------------------------------------ builds
def build(flags):
    """Directory with img_lossy_enc built with these -D flags ('.' for none)."""
    if not flags:
        subprocess.run(["make", "-s", "-C", HERE, "img_lossy_enc"], check=True)
        return HERE
    name = "_".join(f"{k}{v}" for k, v in sorted(flags.items()))
    d = os.path.join(EXP, "build", name)
    os.makedirs(d, exist_ok=True)
    src = [f for f in sorted(glob.glob(f"{HERE}/*.c")) if not f.endswith("_main.c")
           and not os.path.basename(f).startswith("test_")] + [f"{HERE}/../Part2/imgfile.c"]
    exe = os.path.join(d, "img_lossy_enc")
    newest = max(os.path.getmtime(f) for f in src + glob.glob(f"{HERE}/*.h") + [f"{HERE}/enc_main.c"])
    if not os.path.exists(exe) or os.path.getmtime(exe) < newest:
        subprocess.run(["gcc", "-O3", "-Wall", "-Wextra", "-std=c11", "-ffp-contract=off", f"-I{HERE}/../Part2",
                        "-fopenmp", *[f"-D{k}={v}" for k, v in flags.items()], "-o", exe,
                        f"{HERE}/enc_main.c", *src, "-lm"], check=True)
    return d


# ------------------------------------------------------------------ BD-rate
def bd_rate(r1, p1, r2, p2):
    """Bjontegaard delta rate of curve 2 against curve 1, in %."""
    l1, l2 = np.log10(r1), np.log10(r2)
    lo, hi = max(min(p1), min(p2)), min(max(p1), max(p2))
    if hi - lo < 1e-6:
        return float("nan")
    deg = min(3, len(p1) - 1, len(p2) - 1)
    f1, f2 = np.polyint(np.polyfit(p1, l1, deg)), np.polyint(np.polyfit(p2, l2, deg))
    avg = ((np.polyval(f2, hi) - np.polyval(f2, lo)) - (np.polyval(f1, hi) - np.polyval(f1, lo))) / (hi - lo)
    return (10 ** avg - 1) * 100


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder")
    ap.add_argument("experiments", nargs="+", help="X1 X2 ... or all")
    ap.add_argument("--groups", default="pgm8,ppm,palette,raw16")
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    args = ap.parse_args()
    exps = list(EXPERIMENTS) if args.experiments == ["all"] else args.experiments
    groups = args.groups.split(",")
    os.makedirs(os.path.join(EXP, "tmp"), exist_ok=True)
    imgs = images(args.folder, groups, os.path.join(EXP, "tmp"))
    cache_path = os.path.join(EXP, "cache.json")
    cache = json.load(open(cache_path)) if os.path.exists(cache_path) else {}
    # results are only valid for the code that made them: key on its hash
    h = hashlib.sha1()
    for f in sorted(glob.glob(f"{HERE}/*.[ch]") + [f"{HERE}/../Part2/imgfile.c", f"{HERE}/../Part2/imgfile.h"]):
        if not os.path.basename(f).startswith("test_"):
            h.update(open(f, "rb").read())
    code = h.hexdigest()[:12]

    # every (variant, image, target) needed
    jobs = {}
    for x in exps:
        for vname, (flags, eargs) in EXPERIMENTS[x][1].items():
            bdir = build(flags)
            for g, name, src, rargs in imgs:
                if x in COLOUR_ONLY and g not in ("ppm", "palette"):
                    continue
                for t in targets(g):
                    key = json.dumps([code, sorted(flags.items()), eargs, name, round(t, 3)])
                    if key not in cache:
                        jobs[key] = [f"{bdir}/img_lossy_enc", "-v", "-p", f"{t:.4f}", *eargs, *rargs, src]
    print(f"{len(jobs)} encodes to run ({len(cache)} cached), {args.jobs} at a time", flush=True)

    env = dict(os.environ, OMP_NUM_THREADS="1")

    def run(item):
        key, cmd = item
        out = os.path.join(EXP, "tmp", f"{abs(hash(key))}.icw")
        p = subprocess.run(cmd + [out], capture_output=True, text=True, env=env)
        if os.path.exists(out):
            os.remove(out)
        m = re.search(r"(\d+) bytes, ([\d.]+) bpp, PSNR ([\d.]+|inf)", p.stdout)
        if p.returncode or not m:
            print("FAILED:", " ".join(cmd), p.stderr.strip(), file=sys.stderr)
            return key, None
        return key, [float(m[2]), float(m[3])]

    done = 0
    with ThreadPoolExecutor(args.jobs) as ex:
        for key, res in ex.map(run, jobs.items()):
            if res:
                cache[key] = res
            done += 1
            if done % 200 == 0:
                print(f"  {done}/{len(jobs)}", flush=True)
                json.dump(cache, open(cache_path, "w"))
    json.dump(cache, open(cache_path, "w"))

    # tables
    for x in exps:
        title, variants = EXPERIMENTS[x]
        vnames = list(variants)
        base_flags, base_args = variants[vnames[0]]
        gs = [g for g in groups if not (x in COLOUR_ONLY and g not in ("ppm", "palette"))]
        lines = [f"## {x} - {title}", "",
                 "BD-rate against the first row (%, negative = smaller files at equal PSNR); "
                 "mean over the images of each group.", "",
                 "| variant | " + " | ".join(gs) + " | mean |", "|---" * (len(gs) + 2) + "|"]

        def curve(flags, eargs, name, g):
            pts = [cache.get(json.dumps([code, sorted(flags.items()), eargs, name, round(t, 3)])) for t in targets(g)]
            pts = [p for p in pts if p and math.isfinite(p[1]) and p[0] > 0]
            return [p[0] for p in pts], [p[1] for p in pts]

        for v in vnames:
            flags, eargs = variants[v]
            cells, allv = [], []
            for g in gs:
                vals = []
                for gg, name, _, _ in imgs:
                    if gg != g:
                        continue
                    r1, p1 = curve(base_flags, base_args, name, g)
                    r2, p2 = curve(flags, eargs, name, g)
                    if len(p1) >= 2 and len(p2) >= 2:
                        b = bd_rate(r1, p1, r2, p2)
                        if math.isfinite(b):
                            vals.append(b)
                cells.append(f"{np.mean(vals):+.2f}" if vals else "-")
                if vals:
                    allv.append(np.mean(vals))
            lines.append(f"| {v} | " + " | ".join(cells) + f" | {np.mean(allv):+.2f} |")
        text = "\n".join(lines) + "\n"
        print("\n" + text)
        with open(os.path.join(EXP, f"{x}.md"), "w") as f:
            f.write(text)


if __name__ == "__main__":
    main()
