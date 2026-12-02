#!/usr/bin/env python3
"""
benchmark.py - our codec against the JPEG family (M4).

  python3 benchmark.py ../ImageFiles                    # everything
  python3 benchmark.py ../ImageFiles --groups pgm8,ppm --jobs 8

Codecs (all decoded back and measured with the img_cmp PSNR: peak 2^bpp - 1,
one MSE over all samples):
  ours        img_lossy_enc -p P (P = 26..50 dB in steps of 2; 16 bits + 48.16)
  JPEG        cjpeg -optimize -quality Q (libjpeg-turbo; default 4:2:0 for colour)
  JPEG 444    cjpeg -optimize -sample 1x1 -quality Q (no chroma subsampling)
  JPEG 2000   opj_compress -I (irreversible 9/7) -r ratio for 13 target rates
  JPEG XL     cjxl -d distance (libjxl, default effort 7; 16 bits: smaller
              distances, its lossy mode saturates near 84 dB there)
  JPEG XL e9  the same at effort 9 (its strongest practical setting; libjxl
              0.11 has no switch to turn off its perceptual tuning)
JPEG is 8-bit only here (libjpeg-turbo), so it is left out of raw16. RAW
images are given to the others as 16-bit PGM.

1. R-D sweep (in parallel, one thread per process). Points saved in
   exp/bench_points.csv (codec, group, image, parameter, bpp, PSNR) for the
   report's curves.
2. BD-rate of every codec against JPEG 2000 (%), over the PSNR range all
   curves share, limited to 28..48 dB (16 bits: + 48.16): log(rate) is
   interpolated linearly in PSNR between the measured points (dense sweeps,
   so no cubic fit is needed). Mean over the images of each group.
3. Time and memory: for every image, the sweep point of each codec closest to
   38 dB (16 bits: 86.2) is encoded and decoded again 3 times, one at a time,
   single-threaded (OMP_NUM_THREADS=1, --num_threads=0, OPJ_NUM_THREADS=1);
   the fastest run counts (wall clock, perf_counter). Memory = peak resident
   set (GNU time %M). Our codec is also timed with its default threads (at most 4).
4. Per-image spread: our BD-rate against every other codec, image by image:
   mean, worst, best, and on how many images we are smaller.
Tables are printed and written to exp/benchmark.md.

  --codecs ours --points results/bench_points.csv
      re-runs only our codec and reuses the other codecs' points.
"""
import argparse
import glob
import gzip
import math
import os
import re
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.join(HERE, "exp")
OFF16 = 20 * math.log10(65535 / 255)
ONE = dict(os.environ, OMP_NUM_THREADS="1", OPJ_NUM_THREADS="1")
CODECS = ["ours", "JPEG", "JPEG 444", "JPEG 2000", "JPEG XL", "JPEG XL e9"]
REF = "JPEG 2000"


# ------------------------------------------------------------------ images
def images(folder, groups, tmp):
    g = {"pgm8": sorted(glob.glob(f"{folder}/imgs-pgm8/*.pgm")),
         "ppm": sorted(f for f in glob.glob(f"{folder}/imgs-ppm/*.ppm") if not f.endswith("arial.ppm")),
         "palette": sorted(glob.glob(f"{folder}/imgs-ppm/kodak/*.ppm.gz")) + glob.glob(f"{folder}/imgs-ppm/arial.ppm"),
         "raw16": sorted(glob.glob(f"{folder}/imgs-raw16/*.raw"))}
    out = []
    for name in groups:
        for f in g[name]:
            src = f
            if f.endswith(".gz"):
                src = os.path.join(tmp, os.path.basename(f)[:-3])
                if not os.path.exists(src):
                    with open(src, "wb") as o:
                        o.write(gzip.open(f).read())
            raw = None
            m = re.search(r"u16(be|le)-1x(\d+)x(\d+)", f)
            if m:   # 16-bit PGM copy for the other codecs
                raw = (int(m[2]), int(m[3]), m[1])
                pgm = os.path.join(tmp, os.path.basename(f) + ".pgm")
                if not os.path.exists(pgm):
                    d = np.fromfile(f, ">u2" if m[1] == "be" else "<u2", count=raw[0] * raw[1])
                    with open(pgm, "wb") as o:
                        o.write(f"P5\n{raw[1]} {raw[0]}\n65535\n".encode() + d.astype(">u2").tobytes())
                src_pnm = pgm
            else:
                src_pnm = src
            out.append(dict(group=name, name=os.path.basename(f), src=src, pnm=src_pnm, raw=raw))
    return out


def read_pnm(path):
    buf = open(path, "rb").read()
    tok, i = [], 2
    while len(tok) < 3:
        while buf[i:i + 1].isspace():
            i += 1
        if buf[i:i + 1] == b"#":
            while buf[i:i + 1] not in (b"\n", b"\r"):
                i += 1
            continue
        j = i
        while not buf[j:j + 1].isspace():
            j += 1
        tok.append(int(buf[i:j]))
        i = j
    nch = 3 if buf[:2] == b"P6" else 1
    dt = np.uint8 if tok[2] < 256 else ">u2"
    return np.frombuffer(buf, dt, count=tok[0] * tok[1] * nch, offset=i + 1).astype(np.int64), \
        (8 if tok[2] < 256 else 16), tok[0] * tok[1]


def psnr(a, b, bpp):
    mse = float(np.mean((a - b) ** 2.0))
    return float("inf") if mse == 0 else 10 * math.log10(((1 << bpp) - 1) ** 2 / mse)


# ------------------------------------------------------------------ codecs
def sweep(codec, img):
    """Parameters of the R-D sweep."""
    off = OFF16 if img["raw"] else 0
    if codec == "ours":
        return [f"{p + off:.2f}" for p in range(26, 51, 2)]
    if codec in ("JPEG", "JPEG 444"):
        return [str(q) for q in (5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 95, 98, 100)]
    if codec == "JPEG 2000":
        return [str(b) for b in (0.05, 0.1, 0.2, 0.3, 0.5, 0.75, 1, 1.5, 2, 3, 4, 6, 8)]   # target bpp
    if img["raw"]:   # 16 bits: much smaller distances to reach 76..96 dB (it saturates near 84 dB)
        return [str(d) for d in (0.01, 0.015, 0.02, 0.03, 0.05, 0.07, 0.1, 0.2, 0.5, 1, 2)]
    return [str(d) for d in (0.1, 0.2, 0.3, 0.5, 0.75, 1, 1.5, 2, 3, 4, 6, 9, 13)]           # distance


def commands(codec, img, par, comp, out, threads_all=False):
    """(encode command, decode command) for one point."""
    if codec == "ours":
        r = img["raw"]
        rargs = ["-rows", str(r[0]), "-cols", str(r[1]), "-bpp", "16", f"-{r[2]}"] if r else []
        return ([f"{HERE}/img_lossy_enc", "-p", par, *rargs, img["src"], comp],
                [f"{HERE}/img_lossy_dec", comp, out])
    if codec in ("JPEG", "JPEG 444"):
        s = ["-sample", "1x1"] if codec == "JPEG 444" else []
        return (["cjpeg", "-optimize", *s, "-quality", par, "-outfile", comp, img["pnm"]],
                ["djpeg", "-pnm", "-outfile", out, comp])
    if codec == "JPEG 2000":
        _, bpp, _ = read_pnm_header(img["pnm"])
        return (["opj_compress", "-I", "-i", img["pnm"], "-o", comp, "-r", f"{bpp / float(par):.4f}"],
                ["opj_decompress", "-i", comp, "-o", out])
    effort = ["-e", "9"] if codec == "JPEG XL e9" else []
    return (["cjxl", img["pnm"], comp, "-d", par, *effort, "--num_threads=0", "--quiet"],
            ["djxl", comp, out, "--num_threads=0", "--quiet"])


_hdr = {}


def read_pnm_header(path):
    """(channels, bits per pixel of the raw samples, pixels)."""
    if path not in _hdr:
        a, bpp, npix = read_pnm(path)
        _hdr[path] = (a.size // npix, bpp * (a.size // npix), npix)
    return _hdr[path]


def ext(codec, img):
    e = {"ours": ".icw", "JPEG": ".jpg", "JPEG 444": ".jpg", "JPEG 2000": ".j2k", "JPEG XL": ".jxl",
         "JPEG XL e9": ".jxl"}[codec]
    o = ".ppm" if read_pnm_header(img["pnm"])[0] == 3 else ".pgm"
    return e, o


def point(codec, img, par, tmp):
    e, o = ext(codec, img)
    comp, out = os.path.join(tmp, "c" + e), os.path.join(tmp, "d" + o)
    enc, dec = commands(codec, img, par, comp, out)
    if subprocess.run(enc, capture_output=True, env=ONE).returncode or \
            subprocess.run(dec, capture_output=True, env=ONE).returncode:
        return None
    a, bpp, npix = read_pnm(img["pnm"])
    try:
        if codec == "ours" and img["raw"]:      # our decoder writes RAW back for RAW input
            r = img["raw"]
            b = np.fromfile(out, ">u2" if r[2] == "be" else "<u2").astype(np.int64)
        else:
            b, _, _ = read_pnm(out)
    except (ValueError, IndexError) as e:
        print(f"   unreadable output: {codec} {img['name']} {par}: {e}")
        return None
    if a.shape != b.shape:
        return None
    return os.path.getsize(comp) * 8 / npix, psnr(a, b, bpp)


def timed(cmd, env):
    """(wall seconds, peak resident memory in KB) of one run."""
    # memory through GNU time: a child forked from this (large) Python process
    # would report the parent's peak resident set
    t0 = time.perf_counter()
    p = subprocess.run(["/usr/bin/time", "-f", "%M", *cmd], stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE, text=True, env=env)
    t = time.perf_counter() - t0
    if p.returncode:
        raise RuntimeError(f"{cmd[0]} failed: {p.stderr[-200:]}")
    return t, int(p.stderr.strip().splitlines()[-1])


# ------------------------------------------------------------------ BD-rate
def bd_rate_lin(ref, test, lo, hi):
    """Mean difference of log10(rate) between two R-D point lists over
    [lo, hi] dB (linear interpolation), as a % rate change."""
    def prep(pts):
        pts = sorted((p, math.log10(r)) for r, p in pts if math.isfinite(p) and r > 0)
        ps, ls = [], []
        for p, l in pts:      # keep PSNR increasing
            if not ps or p > ps[-1] + 1e-9:
                ps.append(p)
                ls.append(l)
        return np.array(ps), np.array(ls)
    p1, l1 = prep(ref)
    p2, l2 = prep(test)
    if len(p1) < 2 or len(p2) < 2:
        return float("nan")
    lo, hi = max(lo, p1[0], p2[0]), min(hi, p1[-1], p2[-1])
    if hi - lo < 0.5:
        return float("nan")
    g = np.linspace(lo, hi, 200)
    return (10 ** float(np.mean(np.interp(g, p2, l2) - np.interp(g, p1, l1))) - 1) * 100


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder")
    ap.add_argument("--groups", default="pgm8,ppm,palette,raw16")
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--no-time", action="store_true", help="skip the time / memory runs")
    ap.add_argument("--points", help="reuse the R-D points of an earlier run (exp/bench_points.csv)")
    ap.add_argument("--codecs", help="with --points: codecs to run again (comma-separated); "
                                     "the others come from the points file")
    args = ap.parse_args()
    subprocess.run(["make", "-s", "-C", HERE, "img_lossy_enc", "img_lossy_dec"], check=True)
    os.makedirs(os.path.join(EXP, "tmp"), exist_ok=True)
    groups = args.groups.split(",")
    imgs = images(args.folder, groups, os.path.join(EXP, "tmp"))

    pts = {}
    if args.points:
        byname = {i["name"]: i for i in imgs}
        for line in open(args.points).read().splitlines()[1:]:
            c, g, name, par, r, p = line.split(",")
            if name in byname:
                pts.setdefault((c, name), []).append((par, float(r), float(p)))
    rerun = CODECS if not args.points else (args.codecs.split(",") if args.codecs else [])
    for c in rerun:
        if c not in CODECS:
            raise SystemExit(f"unknown codec {c}")
        for k in [k for k in pts if k[0] == c]:
            del pts[k]
    tasks = [(c, img, par) for img in imgs for c in rerun
             if not (img["raw"] and c in ("JPEG", "JPEG 444")) for par in sweep(c, img)]
    print(f"1. R-D sweep: {len(tasks)} points", flush=True)

    def run(t):
        with tempfile.TemporaryDirectory(dir=os.path.join(EXP, "tmp")) as d:
            return t, point(*t, d)

    with ThreadPoolExecutor(args.jobs) as ex:
        for (c, img, par), r in ex.map(run, tasks):
            if r:
                pts.setdefault((c, img["name"]), []).append((par, *r))
            else:
                print(f"   failed: {c} {img['name']} {par}")
    with open(os.path.join(EXP, "bench_points.csv") if tasks else os.devnull, "w") as f:
        f.write("codec,group,image,parameter,bpp,psnr\n")
        for img in imgs:
            for c in CODECS:
                for par, r, p in pts.get((c, img["name"]), []):
                    f.write(f"{c},{img['group']},{img['name']},{par},{r:.5f},{p:.4f}\n")

    lines = [f"## BD-rate against {REF} (%, negative = fewer bits at equal PSNR)", "",
             "PSNR range: 28..48 dB (raw16: 76.2..96.2), limited to what both curves cover; "
             "mean over the images of each group; (n/N) = only n of the N images overlap "
             "the reference by at least 0.5 dB.", "",
             "| codec | " + " | ".join(groups) + " |", "|---" * (len(groups) + 1) + "|"]
    for c in CODECS:
        cells = []
        for g in groups:
            off = OFF16 if g == "raw16" else 0
            v = [bd_rate_lin([(r, p) for _, r, p in pts.get((REF, i["name"]), [])],
                             [(r, p) for _, r, p in pts.get((c, i["name"]), [])], 28 + off, 48 + off)
                 for i in imgs if i["group"] == g]
            n_all = len(v)
            v = [x for x in v if math.isfinite(x)]
            cell = f"{np.mean(v):+.1f}" if v else "-"
            if v and len(v) < n_all:
                cell += f" ({len(v)}/{n_all})"
            cells.append(cell)
        lines.append(f"| {c} | " + " | ".join(cells) + " |")

    lines += ["", f"## Per image: BD-rate of ours against each codec (%)", "",
              "mean / worst / best over the images of the group; wins = images where ours is smaller.", "",
              "| against | group | mean | worst | best | wins |", "|---|---|---|---|---|---|"]
    for c in CODECS[1:]:
        for g in groups:
            off = OFF16 if g == "raw16" else 0
            v = [bd_rate_lin([(r, p) for _, r, p in pts.get((c, i["name"]), [])],
                             [(r, p) for _, r, p in pts.get(("ours", i["name"]), [])], 28 + off, 48 + off)
                 for i in imgs if i["group"] == g]
            n_all = len(v)
            v = [x for x in v if math.isfinite(x)]
            if v:
                lines.append(f"| {c} | {g} | {np.mean(v):+.1f} | {max(v):+.1f} | {min(v):+.1f} "
                             f"| {sum(x < 0 for x in v)}/{len(v)}" + (f" (of {n_all})" if len(v) < n_all else "") + " |")

    if not args.no_time:
        print("2. time and memory", flush=True)
        rows = {}
        for img in imgs:
            off = OFF16 if img["raw"] else 0
            for c in CODECS + ["ours (default threads)"]:
                cc = "ours" if c.startswith("ours") else c
                if (cc, img["name"]) not in pts:
                    continue
                par = min(pts[(cc, img["name"])], key=lambda x: abs(x[2] - (38 + off)))[0]
                e, o = ext(cc, img)
                with tempfile.TemporaryDirectory(dir=os.path.join(EXP, "tmp")) as d:
                    comp, out = os.path.join(d, "c" + e), os.path.join(d, "d" + o)
                    enc, dec = commands(cc, img, par, comp, out)
                    env = os.environ if c == "ours (default threads)" else ONE
                    te = min(timed(enc, env) for _ in range(3))
                    td = min(timed(dec, env) for _ in range(3))
                npix = read_pnm_header(img["pnm"])[2]
                rows.setdefault((c, img["group"]), []).append(
                    (te[0] / npix * 1e6, td[0] / npix * 1e6, te[1], td[1]))
        lines += ["", "## Time and memory at ~38 dB (raw16: ~86 dB)", "",
                  "Seconds per megapixel (mean over the group), peak memory in MB (max over the group); "
                  "single-threaded unless stated.", "",
                  "| codec | group | encode s/MP | decode s/MP | encode MB | decode MB |", "|---|---|---|---|---|---|"]
        for c in CODECS + ["ours (default threads)"]:
            for g in groups:
                r = rows.get((c, g))
                if r:
                    lines.append(f"| {c} | {g} | {np.mean([x[0] for x in r]):.3f} | {np.mean([x[1] for x in r]):.3f} "
                                 f"| {max(x[2] for x in r) / 1024:.0f} | {max(x[3] for x in r) / 1024:.0f} |")
    text = "\n".join(lines) + "\n"
    print("\n" + text)
    with open(os.path.join(EXP, "benchmark.md"), "w") as f:
        f.write(text)


if __name__ == "__main__":
    main()
