#!/usr/bin/env python3
"""
experiments.py - examples of the Part 1 tools for the report, on three images:
lena.pgm (8-bit gray), peppers.ppm (colour) and one 16-bit RAW image.
It uses the functions of the tools themselves (imgio, img_hist, img_quant, img_cmp).

Writes to results/:
  entropy.csv  H(pixels), H(horizontal diff), H(vertical diff) per channel
  bits.csv     lena: the same entropies for bits 0-3, 4-7 and 0-7 (img_hist --bits)
  quant.csv    lena, k = 1..8, mid and low reconstruction; peppers 5,5,5 and RGB565:
               max abs error, MSE, PSNR (img_cmp's definitions)
and figures to ../report/figs/:
  lena_pix.png, lena_hdiff.png, lena_vdiff.png   histograms, made by img_hist.py
  lena_k8.png, lena_k4.png, lena_k2.png          lena quantized to 8 (original), 4, 2 bits

Usage:
  python3 experiments.py [../ImageFiles]
"""
import csv
import os
import subprocess
import sys

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

from imgio import read_image
from img_hist import analyse
from img_quant import bit_depth, quantize
from img_cmp import max_abs_error, mse, psnr

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "results")
FIGS = os.path.join(HERE, "..", "report", "figs")

LENA = "imgs-pgm8/lena.pgm"
PEPPERS = "imgs-ppm/peppers.ppm"
RAW16 = "imgs-raw16/jkt19980403_00032950_img0-u16be-1x1124x1124.raw"


def write_csv(name, header, rows):
    with open(os.path.join(OUT, name), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(header)
        w.writerows(rows)


def entropies(ch, nbits):
    r = analyse(ch, nbits)
    return [f"{r['H_pix']:.3f}", f"{r['H_hdiff']:.3f}", f"{r['H_vdiff']:.3f}"]


def quantized(img, ks, recon):
    """Reconstruction of img with ks[i] bits kept in channel i."""
    depth = bit_depth(img)
    y = np.empty_like(img.data)
    for i, k in enumerate(ks):
        _, yi = quantize(img.channel(i), depth, k, recon, img.maxval)
        if img.channels == 1:
            y[...] = yi
        else:
            y[:, :, i] = yi
    return y


def metrics(img, y):
    m = mse(img.data, y)
    return [max_abs_error(img.data, y), f"{m:.3f}", f"{psnr(m, (1 << img.bpp) - 1):.2f}"]


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "ImageFiles")
    paths = {n: os.path.join(root, p) for n, p in (("lena", LENA), ("peppers", PEPPERS), ("raw16", RAW16))}
    for p in paths.values():
        if not os.path.exists(p):
            sys.exit(f"missing {p}")
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(FIGS, exist_ok=True)
    lena, peppers, raw16 = (read_image(paths[n]) for n in ("lena", "peppers", "raw16"))

    # entropies of values and differences
    rows = []
    for name, img in (("lena", lena), ("peppers", peppers), ("jkt (16-bit)", raw16)):
        for i, ch in enumerate(img.channel_names()):
            rows.append([name, ch] + entropies(img.channel(i).astype(np.int64), img.bpp))
    write_csv("entropy.csv", ["image", "channel", "H_pix", "H_hdiff", "H_vdiff"], rows)

    # img_hist --bits on lena
    x = lena.data.astype(np.int64)
    rows = [[f"{lo}-{hi}"] + entropies((x >> lo) & ((1 << (hi - lo + 1)) - 1), hi - lo + 1)
            for lo, hi in ((0, 3), (4, 7), (0, 7))]
    write_csv("bits.csv", ["bits", "H_pix", "H_hdiff", "H_vdiff"], rows)

    # quantization + comparison
    rows = []
    for k in range(1, 9):
        for recon in ("mid", "low"):
            rows.append(["lena", k, recon] + metrics(lena, quantized(lena, [k], recon)))
    for ks in ([5, 5, 5], [5, 6, 5]):
        rows.append(["peppers", ",".join(map(str, ks)), "mid"] + metrics(peppers, quantized(peppers, ks, "mid")))
    write_csv("quant.csv", ["image", "k", "recon", "max_err", "mse", "psnr"], rows)

    # figures: histograms by the tool itself, and quantized lena
    subprocess.run([sys.executable, os.path.join(HERE, "img_hist.py"), paths["lena"], "-o", FIGS],
                   check=True, stdout=subprocess.DEVNULL)
    for k in (8, 4, 2):
        plt.imsave(os.path.join(FIGS, f"lena_k{k}.png"), quantized(lena, [k], "mid"),
                   cmap="gray", vmin=0, vmax=255)

    print(f"wrote entropy.csv, bits.csv, quant.csv to {OUT} and figures to {os.path.normpath(FIGS)}")


if __name__ == "__main__":
    main()
