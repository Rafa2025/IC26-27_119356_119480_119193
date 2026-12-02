#!/usr/bin/env python3
"""
speed_sweeps.py - timing experiments for the report (run on an idle machine).

  python3 speed_sweeps.py ../ImageFiles threads    # encode / decode time vs thread count
  python3 speed_sweeps.py ../ImageFiles closedb    # rate-control tolerance: time, decodes, overshoot

threads   images of every kind at -p 38 (raw16: 86.16), OMP_NUM_THREADS =
          1, 2, 3, 4, 6, 8, 12, 16; best of 5 runs (wall clock). The output
          must be the same file for every count (checked).
closedb   CLOSE_DB = 0.01 / 0.03 / 0.05 dB (compile-time, builds of
          experiments.py in exp/build/): every image of the four groups at
          the 6 targets of experiments.py, one thread; mean encode time,
          real decodes and estimate passes per file, mean and max dB above the target.
Tables are printed and written to exp/<sweep>.md.
"""
import glob
import gzip
import hashlib
import math
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.join(HERE, "exp")
OFF16 = 20 * math.log10(65535 / 255)
sys.path.insert(0, HERE)
import experiments  # noqa: E402  (images(), build())


def run(cmd, threads):
    env = dict(os.environ, OMP_NUM_THREADS=str(threads))
    t0 = time.perf_counter()
    p = subprocess.run(cmd, capture_output=True, text=True, env=env, check=True)
    return time.perf_counter() - t0, p.stdout


def threads(folder):
    tmp = os.path.join(EXP, "tmp")
    os.makedirs(tmp, exist_ok=True)
    pick = {"lena.pgm", "sample-1920x1280.pgm", "peppers.ppm", "01.256.ppm",
            "int20040906_00421872_img0-u16be-1x4200x2154.raw"}
    imgs = [i for i in experiments.images(folder, ["pgm8", "ppm", "palette", "raw16"], tmp) if i[1] in pick
            or i[1].replace(".gz", "") in pick]
    counts = [1, 2, 3, 4, 6, 8, 12, 16]
    lines = ["## Time against thread count (seconds, best of 5)", "",
             "| image | MP | " + " | ".join(f"enc {n}" for n in counts) + " | " + " | ".join(f"dec {n}" for n in counts) + " |",
             "|---" * (2 + 2 * len(counts)) + "|"]
    for g, name, src, rargs in imgs:
        tgt = 38 + (OFF16 if g == "raw16" else 0)
        comp, out = os.path.join(tmp, "t.icw"), os.path.join(tmp, "t.out")
        enc_t, dec_t, hashes, mp = [], [], set(), 0
        for n in counts:
            enc_t.append(min(run([f"{HERE}/img_lossy_enc", "-v", "-p", f"{tgt:.4f}", *rargs, src, comp], n)[0]
                             for _ in range(5)))
            hashes.add(hashlib.sha1(open(comp, "rb").read()).hexdigest())
            dec_t.append(min(run([f"{HERE}/img_lossy_dec", comp, out], n)[0] for _ in range(5)))
        m = re.search(r": (\d+)x(\d+), ", run([f"{HERE}/img_lossy_enc", "-v", "-p", f"{tgt:.4f}", *rargs, src, comp], 4)[1])
        mp = int(m[1]) * int(m[2]) / 1e6
        if len(hashes) != 1:
            print(f"OUTPUT DIFFERS WITH THE THREAD COUNT: {name}")
        lines.append(f"| {name} | {mp:.2f} | " + " | ".join(f"{t:.3f}" for t in enc_t) + " | "
                     + " | ".join(f"{t:.3f}" for t in dec_t) + " |")
        print(lines[-1], flush=True)
    return lines


def closedb(folder):
    tmp = os.path.join(EXP, "tmp")
    os.makedirs(tmp, exist_ok=True)
    imgs = experiments.images(folder, ["pgm8", "ppm", "palette", "raw16"], tmp)
    lines = ["## Rate-control stop tolerance CLOSE_DB (one thread)", "",
             "| CLOSE_DB | files | mean encode s | real decodes / file | estimates / file | mean dB above | max dB above |",
             "|---|---|---|---|---|---|---|"]
    for v in (0.01, 0.03, 0.05):
        d = experiments.build({} if v == 0.03 else {"CLOSE_DB": v})
        ts, dec, est, over = [], [], [], []
        for g, name, src, rargs in imgs:
            for t in experiments.targets(g):
                el, out = run([f"{d}/img_lossy_enc", "-v", "-p", f"{t:.4f}", *rargs, src,
                               os.path.join(tmp, "c.icw")], 1)
                m = re.search(r"(\d+) estimates, (\d+) decodes\).*PSNR ([\d.]+)", out)
                ts.append(el)
                est.append(int(m[1]))
                dec.append(int(m[2]))
                over.append(float(m[3]) - round(t, 4))
        lines.append(f"| {v} | {len(ts)} | {sum(ts) / len(ts):.3f} | {sum(dec) / len(dec):.2f} | "
                     f"{sum(est) / len(est):.1f} | {sum(over) / len(over):.4f} | {max(over):.4f} |")
        print(lines[-1], flush=True)
    return lines


def main():
    folder, what = sys.argv[1], sys.argv[2]
    subprocess.run(["make", "-s", "-C", HERE, "img_lossy_enc", "img_lossy_dec"], check=True)
    lines = {"threads": threads, "closedb": closedb}[what](folder)
    text = "\n".join(lines) + "\n"
    print("\n" + text)
    with open(os.path.join(EXP, f"{what}.md"), "w") as f:
        f.write(text)


if __name__ == "__main__":
    main()
