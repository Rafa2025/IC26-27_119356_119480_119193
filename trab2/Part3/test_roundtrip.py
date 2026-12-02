#!/usr/bin/env python3
"""
test_roundtrip.py - checks img_lossy_enc / img_lossy_dec.

  python3 test_roundtrip.py ../ImageFiles              # normal build
  python3 test_roundtrip.py ../ImageFiles --bin san    # sanitizer build
  python3 test_roundtrip.py ../ImageFiles --quick      # skip files over 3 MB

For every encode, the decoded file must
  - have the format of the original (PGM/PPM/RAW, size, maxval, byte order;
    nothing after the pixels),
  - have exactly the PSNR the encoder reported (-v): the decoder rebuilds the
    image the encoder measured,
  - and, with -q / -p, reach the target PSNR (rate control).

Three groups of tests:
  1. every image in the folder at q = 25 and q = 75 (.gz unzipped; RAW sizes from the name)
  2. synthetic edge cases: tiny / odd sizes, maxval 1 and 4095, 16-bit RAW in both
     byte orders, extra bytes, every option, huge and tiny steps
  3. bad input: bad options, truncated / damaged compressed files: exit 1 and no
     output (the CRC-32 of the decoded image catches what the parser does not);
     never a crash, a hang or a sanitizer error.
"""
import argparse
import gzip
import os
import random
import re
import subprocess
import sys
import tempfile
import time

import numpy as np

SAN_ENV = dict(os.environ, ASAN_OPTIONS="exitcode=99:detect_leaks=1",
               UBSAN_OPTIONS="halt_on_error=1:exitcode=99:print_stacktrace=1")

fails = []


def run(cmd, timeout=600):
    t0 = time.time()
    try:
        p = subprocess.run(cmd, capture_output=True, env=SAN_ENV, timeout=timeout)
    except subprocess.TimeoutExpired:
        return -999, "timeout", "", time.time() - t0
    return (p.returncode, p.stderr.decode(errors="replace").strip(),
            p.stdout.decode(errors="replace"), time.time() - t0)


def check(name, ok, detail=""):
    if not ok:
        fails.append(f"{name}: {detail}")
        print(f"  FAIL {name}  {detail}")
    return ok


# ------------------------------------------------------------------ image reading
def pnm_header(buf):
    """(magic, cols, rows, maxval, offset) of a binary PNM, comments allowed."""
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
    return buf[:2].decode(), tok[0], tok[1], tok[2], i + 1


def read_img(path, raw=None):
    """Samples as an int64 array and a description used to compare formats.
    raw = (rows, cols, bpp, endian) for RAW files."""
    buf = open(path, "rb").read()
    if raw is None:
        magic, c, r, mv, off = pnm_header(buf)
        nch = 3 if magic == "P6" else 1
        bpp, dt = (8, np.uint8) if mv < 256 else (16, ">u2")
        n = r * c * nch
        data = np.frombuffer(buf, dtype=dt, count=n, offset=off).astype(np.int64)
        return data, dict(magic=magic, rows=r, cols=c, maxval=mv, bpp=bpp, size=off + n * bpp // 8)
    r, c, bpp, endian = raw
    dt = np.uint8 if bpp == 8 else (">u2" if endian == "be" else "<u2")
    data = np.frombuffer(buf, dtype=dt, count=r * c).astype(np.int64)
    return data, dict(rows=r, cols=c, bpp=bpp, size=r * c * bpp // 8)


def psnr(a, b, bpp):
    mse = float(np.mean((a - b) ** 2.0))
    return float("inf") if mse == 0 else 10 * np.log10(((1 << bpp) - 1) ** 2 / mse)


def raw_tuple(args):
    """(rows, cols, bpp, endian) from the encoder's RAW options, or None."""
    if "-rows" not in args:
        return None
    a = list(args)
    bpp = int(a[a.index("-bpp") + 1]) if "-bpp" in a else 8
    return (int(a[a.index("-rows") + 1]), int(a[a.index("-cols") + 1]), bpp,
            "le" if "-le" in a else "be")


# ------------------------------------------------------------------ round trip
def roundtrip(b, src, tmp, args=(), label=None):
    label = label or os.path.basename(src)
    comp, out = os.path.join(tmp, "c.icw"), os.path.join(tmp, "out")
    for f in (comp, out):
        if os.path.exists(f):
            os.remove(f)
    rc, err, so, te = run([b["enc"], "-v", *args, src, comp])
    if not check(label, rc == 0, f"encoder exit {rc}: {err}"):
        return None
    m = re.search(r"PSNR (\S+) dB", so)
    psnr_enc = float(m[1])
    m = re.search(r"^target (\S+) dB", so)
    target = float(m[1]) if m else None
    rc, err, _, td = run([b["dec"], comp, out])
    if not check(label, rc == 0, f"decoder exit {rc}: {err}"):
        return None
    raw = raw_tuple(args)
    a, fa = read_img(src, raw)
    try:
        d, fd = read_img(out, raw)
    except Exception as e:      # noqa: BLE001 - any parse problem is a failure
        check(label, False, f"cannot read the decoded file: {e}")
        return None
    # the PNM header is regenerated (comments dropped), so only its fields must match
    same = {k: v for k, v in fa.items() if k != "size"} == {k: v for k, v in fd.items() if k != "size"}
    ok = check(label, same and os.path.getsize(out) == fd["size"],
               f"format differs: original {fa}, decoded {fd}, file {os.path.getsize(out)} bytes")
    p = psnr(a, d, fa["bpp"])
    ok &= check(label, p == psnr_enc or abs(p - psnr_enc) < 2e-4,
                f"decoded PSNR {p:.4f} != encoder's {psnr_enc:.4f}")
    # sanity: a small step on 8-bit data must give a good image (catches a
    # codec that decodes consistently but wrongly)
    if "-s" in args and float(args[args.index("-s") + 1]) <= 4 and fa["bpp"] == 8 and "above maxval" not in label:
        ok &= check(label, p >= 35, f"PSNR {p:.2f} with step <= 4")
    if target is not None:
        # the target is printed with 4 decimals
        ok &= check(label, p >= target - 5e-5, f"PSNR {p:.4f} below the target {target:.4f}")
    npix = fa["rows"] * fa["cols"]
    return os.path.getsize(comp) * 8 / npix, p, te, td


# ------------------------------------------------------------------ 1. real images
def raw_args(path):
    m = re.search(r"u(8|16)(be|le)?-1x(\d+)x(\d+)", os.path.basename(path))
    if not m:
        return None
    bpp, endian, rows, cols = m[1], m[2] or "be", m[3], m[4]
    a = ["-rows", rows, "-cols", cols]
    if bpp == "16":
        a += ["-bpp", "16", f"-{endian}"]
    return a


def real_images(b, folder, tmp, quick):
    files = sorted(os.path.join(d, f) for d, _, fs in os.walk(folder) for f in fs
                   if f.endswith((".pgm", ".ppm", ".raw", ".gz")))
    print(f"1. {len(files)} images from {folder}, q = 25 and 75")
    print(f"   {'image':44s} {'q':>6s} {'bpp':>7s} {'PSNR':>7s} {'enc s':>6s} {'dec s':>6s}")
    n = 0
    for f in files:
        if quick and os.path.getsize(f) > 3 << 20:
            continue
        src = f
        if f.endswith(".gz"):
            src = os.path.join(tmp, os.path.basename(f)[:-3])
            with gzip.open(f, "rb") as g, open(src, "wb") as o:
                o.write(g.read())
        args = raw_args(src) if src.endswith(".raw") else []
        if args is None:
            check(os.path.basename(f), False, "cannot get RAW size from the file name")
            continue
        for q in (25, 75):
            r = roundtrip(b, src, tmp, ["-q", str(q), *args], os.path.basename(f))
            if r:
                n += 1
                print(f"   {os.path.basename(f)[:44]:44s} {q:6d} {r[0]:7.4f} {r[1]:7.2f} {r[2]:6.2f} {r[3]:6.2f}")
    print(f"   {n} round trips done")
    sixteen_bit(b, folder, tmp)


def sixteen_bit(b, folder, tmp):
    """The dataset has 16-bit samples only as RAW: make real-size 16-bit PGM
    and PPM from it (the assignment requires them) and run them through the
    rate control like the other images."""
    made = []
    raws = sorted(f for f in os.listdir(os.path.join(folder, "imgs-raw16")) if "1x1124x1124" in f)
    if raws:
        v = np.fromfile(os.path.join(folder, "imgs-raw16", raws[0]), ">u2")
        made.append(("raw16 as PGM 16-bit, 1124x1124", pnm("P5", 1124, 1124, 65535, v.astype(">u2").tobytes())))
    src = os.path.join(folder, "imgs-ppm", "peppers.ppm")
    if os.path.exists(src):
        a, f = read_img(src)
        v = a.astype(np.uint32) * 257          # 8 -> 16 bits, full range
        made.append(("peppers as PPM 16-bit", pnm("P6", f["cols"], f["rows"], 65535, v.astype(">u2").tobytes())))
        g = a.reshape(f["rows"], f["cols"], 3)[:, :, 1].astype(np.uint32) * 16   # 12-bit values
        made.append(("peppers green as PGM maxval 4095", pnm("P5", f["cols"], f["rows"], 4095, g.astype(">u2").tobytes())))
    print(f"   {len(made)} real-size 16-bit PNM images, q = 25 and 75")
    for name, data in made:
        p = os.path.join(tmp, "sixteen.pnm")
        with open(p, "wb") as o:
            o.write(data)
        for q in (25, 75):
            r = roundtrip(b, p, tmp, ["-q", str(q)], name)
            if r:
                print(f"   {name[:44]:44s} {q:6d} {r[0]:7.4f} {r[1]:7.2f} {r[2]:6.2f} {r[3]:6.2f}")


# ------------------------------------------------------------------ 2. synthetic
def pnm(magic, w, h, maxval, data, header=None, trailer=b""):
    head = header if header is not None else f"{magic}\n{w} {h}\n{maxval}\n".encode()
    return head + data + trailer


def samples(n, maxval, rng, big=True):
    vals = [rng.randint(0, maxval) for _ in range(n)]
    if maxval < 256:
        return bytes(vals)
    return b"".join(v.to_bytes(2, "big" if big else "little") for v in vals)


def smooth(w, h, maxval, nch=1, big=True):
    """A smooth gradient with a bit of texture: something a wavelet codec sees in practice."""
    y, x = np.mgrid[0:h, 0:w]
    planes = [(np.sin(x / 7.0 + c) * np.cos(y / 5.0) + 1) / 2 * maxval for c in range(nch)]
    v = np.clip(np.rint(np.stack(planes, -1)), 0, maxval).astype(np.int64).ravel()
    if maxval < 256:
        return v.astype(np.uint8).tobytes()
    return v.astype(">u2" if big else "<u2").tobytes()


def synthetic(b, tmp):
    rng = random.Random(7)
    cases = []
    for w, h in ((1, 1), (2, 2), (1, 40), (40, 1), (3, 5), (257, 300), (300, 17), (1000, 33)):
        cases.append((f"pgm {w}x{h}", pnm("P5", w, h, 255, smooth(w, h, 255)), ["-s", "4"]))
    sm = pnm("P5", 129, 77, 255, smooth(129, 77, 255))
    col = pnm("P6", 129, 77, 255, smooth(129, 77, 255, 3))
    cases += [
        ("pgm maxval 1", pnm("P5", 33, 21, 1, samples(33 * 21, 1, rng)), ["-s", "0.01"]),
        ("pgm maxval 4095 (16-bit)", pnm("P5", 70, 50, 4095, smooth(70, 50, 4095)), ["-s", "16"]),
        ("pgm noise", pnm("P5", 64, 64, 255, samples(4096, 255, rng)), ["-s", "8"]),
        ("pgm values above maxval", pnm("P5", 20, 20, 100, samples(400, 255, rng)), ["-s", "2"]),
        ("ppm 8-bit 129x77", col, ["-s", "4"]),
        ("ppm 16-bit", pnm("P6", 31, 45, 65535, smooth(31, 45, 65535, 3)), ["-s", "300"]),
        ("ppm -c none", col, ["-s", "4", "-c", "none"]),
        ("ppm -c ict", col, ["-q", "60", "-c", "ict"]),
        ("ppm gray, R = G = B (KLT: covariance of rank 1)",
         pnm("P6", 64, 48, 255, bytes(v for v in smooth(64, 48, 255) for _ in range(3))), ["-q", "60"]),
        ("ppm one colour (KLT: zero covariance)", pnm("P6", 30, 20, 255, bytes([200, 30, 90]) * 600), ["-q", "60"]),
        ("ppm two channels equal (KLT: rank 2)",
         pnm("P6", 64, 48, 255, bytes(x for v, u in zip(smooth(64, 48, 255), smooth(48, 64, 255)) for x in (v, v, u))),
         ["-q", "60"]),
        ("pgm header with comments", pnm("P5", 9, 7, 255, smooth(9, 7, 255),
                                         header=b"P5 # first\n#another\n9 7 # size\n255\n"), ["-s", "2"]),
        ("pgm extra bytes after the pixels", pnm("P5", 10, 10, 255, smooth(10, 10, 255),
                                                 trailer=b"\nextra\n"), ["-s", "2"]),
        ("raw 8-bit 50x60", smooth(60, 50, 255), ["-s", "4", "-rows", "50", "-cols", "60"]),
        ("raw 16-bit big-endian", smooth(40, 30, 65535, 1, True),
         ["-s", "500", "-rows", "30", "-cols", "40", "-bpp", "16", "-be"]),
        ("raw 16-bit little-endian", smooth(40, 30, 65535, 1, False),
         ["-s", "500", "-rows", "30", "-cols", "40", "-bpp", "16", "-le"]),
        ("raw 1x1", b"\x07", ["-s", "1", "-rows", "1", "-cols", "1"]),
        ("-l 0 (no transform)", sm, ["-s", "4", "-l", "0"]),
        ("-l 1", sm, ["-s", "4", "-l", "1"]),
        ("-l 6 (max for 129x77)", sm, ["-s", "4", "-l", "6"]),
        ("-f 53", col, ["-s", "4", "-f", "53"]),
        ("-R 0.5 -T 0.3", col, ["-s", "4", "-R", "0.5", "-T", "0.3"]),
        ("-R 0 -T -0.5", col, ["-s", "4", "-R", "0", "-T", "-0.5"]),
        ("-q 1", col, ["-q", "1"]),
        ("-q 100", col, ["-q", "100"]),
        ("-q 100, 16-bit", pnm("P6", 31, 45, 65535, smooth(31, 45, 65535, 3)), ["-q", "100"]),
        ("-p 40", col, ["-p", "40"]),
        ("-p 300 (unreachable: smallest step)", sm, ["-p", "300"]),
        ("-p 1 (largest step)", sm, ["-p", "1"]),
        ("default quality", col, []),
        ("-q 50 1x1", b"P5\n1 1\n255\n\x80", ["-q", "50"]),
        ("-q 50 constant image", pnm("P5", 40, 30, 255, bytes([77]) * 1200), ["-q", "50"]),
        ("huge step (all zero)", col, ["-s", "1e9"]),
        ("tiny step (escape codes)", col, ["-s", "0.001"]),
        ("tiny step, 16-bit noise", pnm("P5", 40, 40, 65535, samples(1600, 65535, rng)), ["-s", "0.001"]),
    ]
    print(f"2. {len(cases)} synthetic edge cases")
    src = os.path.join(tmp, "synth")
    for name, data, args in cases:
        with open(src, "wb") as f:
            f.write(data)
        roundtrip(b, src, tmp, args, name)


# ------------------------------------------------------------------ 3. bad input
def bad_input(b, tmp):
    rng = random.Random(11)
    out = os.path.join(tmp, "out")
    comp = os.path.join(tmp, "c.icw")
    src = os.path.join(tmp, "bad")
    n = 0

    def expect_error(name, cmd, out, codes=(1, 2)):
        nonlocal n
        n += 1
        if os.path.exists(out):
            os.remove(out)
        rc, err, _, _ = run(cmd, timeout=120)
        check(name, rc in codes and not os.path.exists(out),
              f"exit {rc}, output left: {os.path.exists(out)}, stderr: {err[-300:]}")

    good = pnm("P6", 70, 40, 255, smooth(70, 40, 255, 3))
    with open(src, "wb") as f:
        f.write(good)
    for name, args in (("-q 0", ["-q", "0"]), ("-q 101", ["-q", "101"]), ("-q 7.5", ["-q", "7.5"]),
                       ("-q and -s", ["-q", "50", "-s", "4"]), ("-p 0", ["-p", "0"]), ("-p nan", ["-p", "nan"]),
                       ("step 0", ["-s", "0"]), ("step -1", ["-s", "-1"]),
                       ("step nan", ["-s", "nan"]), ("step inf", ["-s", "inf"]),
                       ("-l too many", ["-s", "4", "-l", "9"]), ("-f 99", ["-s", "4", "-f", "99"]),
                       ("-R 0.7", ["-s", "4", "-R", "0.7"]), ("-T 0.5", ["-s", "4", "-T", "0.5"]),
                       ("-c xyz", ["-s", "4", "-c", "xyz"])):
        expect_error(f"encoder: {name}", [b["enc"], *args, src, comp], comp)
    expect_error("encoder: missing input", [b["enc"], "-s", "4", os.path.join(tmp, "nope.pgm"), comp], comp)
    with open(src, "wb") as f:
        f.write(b"P2\n2 2\n255\n1 2 3 4\n")
    expect_error("encoder: ascii PGM", [b["enc"], "-s", "4", src, comp], comp)

    with open(src, "wb") as f:
        f.write(good)
    rc, err, _, _ = run([b["enc"], "-s", "2", src, comp])
    check("encode reference for damage tests", rc == 0, err)
    data = open(comp, "rb").read()
    dmg = os.path.join(tmp, "dmg.icw")
    rc, err, _, _ = run([b["dec"], comp, out])
    check("decode reference for damage tests", rc == 0, err)
    ref = open(out, "rb").read()
    kept = 0

    def dec_damaged(name, blob):
        """Rejected (exit 1, no output), or - when the damage does not change the
        image, e.g. the lowest bit of the step - decoded to exactly the reference."""
        nonlocal n, kept
        n += 1
        with open(dmg, "wb") as f:
            f.write(blob)
        if os.path.exists(out):
            os.remove(out)
        rc, err, _, _ = run([b["dec"], dmg, out], timeout=120)
        if rc == 0:
            kept += 1
            check(name, open(out, "rb").read() == ref, "damaged file decoded to a different image")
            return
        check(name, rc == 1 and not os.path.exists(out),
              f"exit {rc}, output left: {os.path.exists(out)}, stderr: {err[-300:]}")

    dec_damaged("empty compressed file", b"")
    for cut in (3, 10, 31, 32, 33, 40, len(data) // 2, len(data) - 1):
        dec_damaged(f"compressed file cut at {cut}", data[:cut])
    dec_damaged("compressed file with extra bytes", data + b"\x00")
    for name, pos, val in (("version", 4, 9), ("kind", 5, 7), ("bpp", 6, 12), ("channels", 8, 2),
                           ("colour", 9, 5), ("filter", 10, 3), ("levels", 11, 60)):
        blob = bytearray(data)
        blob[pos] = val
        dec_damaged(f"header field {name}", bytes(blob))
    for name, off, v in (("rows 0", 12, 0), ("rows huge", 12, 0xFFFFFFFF), ("cols huge", 16, 1 << 24),
                         ("maxval 0", 20, 0), ("maxval 300", 20, 300), ("step nan", 24, 0x7FC00000),
                         ("step -1", 24, 0xBF800000), ("step x2", 24, None), ("crc", 28, None)):
        blob = bytearray(data)
        if v is None:       # a valid but different value
            v = int.from_bytes(blob[off:off + 4], "little") + (1 << 23 if off == 24 else 1)
        blob[off:off + 4] = v.to_bytes(4, "little")
        dec_damaged(f"header {name}", bytes(blob))
    for i in range(150):
        pos = rng.randrange(len(data))
        blob = bytearray(data)
        blob[pos] ^= 1 << rng.randrange(8)
        dec_damaged(f"bit flip at byte {pos}", bytes(blob))
    print(f"3. {n} bad-input cases ({kept} decoded to the unchanged image)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder", help="ImageFiles folder")
    ap.add_argument("--bin", default=".", help="folder with the binaries (default: .)")
    ap.add_argument("--quick", action="store_true", help="skip images over 3 MB")
    args = ap.parse_args()
    b = {k: os.path.join(args.bin, f"img_lossy_{k}") for k in ("enc", "dec")}
    with tempfile.TemporaryDirectory() as tmp:
        real_images(b, args.folder, tmp, args.quick)
        synthetic(b, tmp)
        bad_input(b, tmp)
    print("\nALL PASSED" if not fails else f"\n{len(fails)} FAILED")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
