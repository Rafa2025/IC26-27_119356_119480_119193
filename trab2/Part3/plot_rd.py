#!/usr/bin/env python3
"""
plot_rd.py - rate-distortion figure of the report (section 4, Results).

  python3 benchmark.py ../ImageFiles --no-time     # writes exp/bench_points.csv
  python3 plot_rd.py                               # writes ../report/figs/rd_curves.pdf

One panel per image (lena.pgm, peppers.ppm), PSNR against bpp, one line per
codec, only the measured points between 28 and 48 dB.
"""
import argparse
import csv
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = os.path.dirname(os.path.abspath(__file__))
IMAGES = [("lena.pgm", "lena.pgm (grayscale)"), ("peppers.ppm", "peppers.ppm (colour)")]
# codec in the CSV, label, colour, marker, line style (readable in black and white too)
CODECS = [("ours", "Ours", "#2a78d6", "o", "-"),
          ("JPEG 2000", "JPEG 2000", "#1baf7a", "s", "--"),
          ("JPEG XL", "JPEG XL", "#eb6834", "^", "-."),
          ("JPEG", "JPEG", "#52514e", "D", ":")]
LO, HI = 28, 48


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--points", default=os.path.join(HERE, "exp", "bench_points.csv"))
    ap.add_argument("--out", default=os.path.join(HERE, "..", "report", "figs", "rd_curves.pdf"))
    args = ap.parse_args()
    with open(args.points, newline="") as f:
        rows = list(csv.DictReader(f))

    plt.rcParams.update({"font.family": "serif", "font.size": 9, "pdf.fonttype": 42})
    fig, axes = plt.subplots(1, len(IMAGES), figsize=(6.3, 2.9), sharey=True)
    for ax, (image, title) in zip(axes, IMAGES):
        for codec, label, colour, marker, style in CODECS:
            pts = sorted((float(r["bpp"]), float(r["psnr"])) for r in rows
                         if r["image"] == image and r["codec"] == codec and LO <= float(r["psnr"]) <= HI)
            if not pts:
                raise SystemExit(f"no points for {codec} on {image} in {args.points}")
            ax.plot(*zip(*pts), color=colour, marker=marker, linestyle=style, label=label,
                    linewidth=1.3, markersize=3.5)
        ax.set_title(title, fontsize=9)
        ax.set_xlabel("Rate (bpp)")
        ax.set_xlim(left=0)
        ax.set_ylim(LO - 0.5, HI + 0.5)
        ax.grid(True, color="#e1e0d9", linewidth=0.6)
        ax.set_axisbelow(True)
    axes[0].set_ylabel("PSNR (dB)")
    axes[0].legend(loc="lower right", fontsize=8)
    fig.tight_layout()
    # no creation date: the same points give the same file
    fig.savefig(args.out, metadata={"CreationDate": None})
    print(f"wrote {os.path.normpath(args.out)}")


if __name__ == "__main__":
    main()
