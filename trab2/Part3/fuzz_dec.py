#!/usr/bin/env python3
"""
fuzz_dec.py - random damage to compressed files, decoded by the sanitizer build.

  make san
  python3 fuzz_dec.py ../ImageFiles                 # 2000 cases per seed file
  python3 fuzz_dec.py ../ImageFiles -n 500 --jobs 4

Seed files: a few real images (8-bit gray, colour with KLT and ICT, 16-bit
RAW) and synthetic edge cases (tiny, 0 levels, odd sizes), each encoded at a
low and a high rate. Every case applies one damage to a seed file:
  bit flips (1-8), a random byte, a run of random bytes, a run of zeros,
  truncation, random bytes appended, a chunk duplicated, a chunk removed.
Each damaged file goes to san/img_lossy_dec. Allowed outcomes:
  rejected   exit 1, no output file
  same       exit 0 and the output equals the undamaged decode (the damage
             changed nothing that reaches the image, e.g. a range-coder bit
             that decodes to the same symbols)
Anything else is a failure: a crash, a sanitizer report (exit 99), a hang
(10 s), an output file left after an error, or a different image accepted
(the CRC-32 must catch that).
"""
import argparse
import gzip
import hashlib
import os
import random
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ENV = dict(os.environ, ASAN_OPTIONS="exitcode=99:detect_leaks=1",
           UBSAN_OPTIONS="halt_on_error=1:exitcode=99:print_stacktrace=1", OMP_NUM_THREADS="1")


def seeds(folder, tmp, enc):
    """(name, compressed bytes) of every seed file."""
    imgs = []
    k = os.path.join(tmp, "k01.ppm")
    with gzip.open(os.path.join(folder, "imgs-ppm", "kodak", "01.256.ppm.gz")) as g, open(k, "wb") as o:
        o.write(g.read())
    imgs += [("lena", os.path.join(folder, "imgs-pgm8", "lena.pgm"), []),
             ("peppers klt", os.path.join(folder, "imgs-ppm", "peppers.ppm"), []),
             ("peppers ict", os.path.join(folder, "imgs-ppm", "peppers.ppm"), ["-c", "ict"]),
             ("kodak palette", k, []),
             ("raw16", os.path.join(folder, "imgs-raw16", "jkt19980403_00032950_img0-u16be-1x1124x1124.raw"),
              ["-rows", "1124", "-cols", "1124", "-bpp", "16", "-be"])]
    rnd = random.Random(7)
    for name, w, h, ch in (("tiny 3x2 ppm", 3, 2, 3), ("0 levels 20x17 pgm", 20, 17, 1), ("odd 65x33 ppm", 65, 33, 3)):
        p = os.path.join(tmp, name.replace(" ", "_") + ".pnm")
        with open(p, "wb") as o:
            o.write(f"{'P6' if ch == 3 else 'P5'}\n{w} {h}\n255\n".encode())
            o.write(bytes(rnd.randrange(256) for _ in range(w * h * ch)))
        imgs.append((name, p, []))
    out = []
    for name, path, args in imgs:
        for q in ("10", "80"):
            c = os.path.join(tmp, "seed.icw")
            subprocess.run([enc, "-q", q, *args, path, c], check=True, env=ENV, capture_output=True)
            out.append((f"{name} q{q}", open(c, "rb").read()))
    return out


def damage(data, rnd):
    b = bytearray(data)
    n = len(b)
    kind = rnd.randrange(8)
    if kind == 0:
        for _ in range(rnd.randint(1, 8)):
            i = rnd.randrange(n)
            b[i] ^= 1 << rnd.randrange(8)
        return "bit flips", bytes(b)
    if kind == 1:
        b[rnd.randrange(n)] = rnd.randrange(256)
        return "random byte", bytes(b)
    if kind == 2:
        i = rnd.randrange(n)
        k = min(rnd.randint(2, 64), n - i)
        b[i:i + k] = bytes(rnd.randrange(256) for _ in range(k))
        return "random run", bytes(b)
    if kind == 3:
        i = rnd.randrange(n)
        k = min(rnd.randint(2, 256), n - i)
        b[i:i + k] = bytes(k)
        return "zero run", bytes(b)
    if kind == 4:
        return "truncated", bytes(b[:rnd.randrange(n)])
    if kind == 5:
        return "appended", bytes(b) + bytes(rnd.randrange(256) for _ in range(rnd.randint(1, 64)))
    i = rnd.randrange(n)
    k = min(rnd.randint(1, 512), n - i)
    if kind == 6:
        return "chunk duplicated", bytes(b[:i + k] + b[i:i + k] + b[i + k:])
    return "chunk removed", bytes(b[:i] + b[i + k:])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder")
    ap.add_argument("-n", type=int, default=2000, help="cases per seed file")
    ap.add_argument("--bin", default=os.path.join(HERE, "san"))
    ap.add_argument("--enc", default=os.path.join(HERE, "img_lossy_enc"))
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    dec = os.path.join(args.bin, "img_lossy_dec")
    with tempfile.TemporaryDirectory() as tmp:
        cases, refs = [], {}
        rnd = random.Random(args.seed)
        for name, data in seeds(args.folder, tmp, args.enc):
            p = os.path.join(tmp, "ref.icw")
            open(p, "wb").write(data)
            subprocess.run([dec, p, p + ".out"], check=True, env=ENV, capture_output=True)
            refs[name] = hashlib.sha1(open(p + ".out", "rb").read()).hexdigest()
            for _ in range(args.n):
                kind, blob = damage(data, rnd)
                if blob != data:
                    cases.append((name, kind, blob))
        print(f"{len(cases)} damaged files from {len(refs)} seeds, {args.jobs} at a time", flush=True)

        def run(i_case):
            i, (name, kind, blob) = i_case
            c, o = os.path.join(tmp, f"{i}.icw"), os.path.join(tmp, f"{i}.out")
            open(c, "wb").write(blob)
            try:
                p = subprocess.run([dec, c, o], capture_output=True, env=ENV, timeout=10)
                code, err = p.returncode, p.stderr.decode(errors="replace")
            except subprocess.TimeoutExpired:
                code, err = "timeout", ""
            exists = os.path.exists(o)
            h = hashlib.sha1(open(o, "rb").read()).hexdigest() if exists and code == 0 else None
            for f in (c, o):
                if os.path.exists(f):
                    os.remove(f)
            if code == 1 and not exists:
                return name, kind, "rejected", ""
            if code == 0 and h == refs[name]:
                return name, kind, "same", ""
            why = (f"exit {code}" + (", output left" if exists and code != 0 else "")
                   + (", different image accepted" if code == 0 else ""))
            return name, kind, "FAIL", why + " " + err.strip()[-300:]

        res = {}
        fails = []
        with ThreadPoolExecutor(args.jobs) as ex:
            for name, kind, outcome, why in ex.map(run, enumerate(cases)):
                res.setdefault(kind, {}).setdefault(outcome, 0)
                res[kind][outcome] += 1
                if outcome == "FAIL":
                    fails.append(f"{name} / {kind}: {why}")
    print(f"\n| damage | cases | rejected | same image | failures |\n|---|---|---|---|---|")
    tot = {"rejected": 0, "same": 0, "FAIL": 0}
    for kind in sorted(res):
        r = res[kind]
        for k in tot:
            tot[k] += r.get(k, 0)
        print(f"| {kind} | {sum(r.values())} | {r.get('rejected', 0)} | {r.get('same', 0)} | {r.get('FAIL', 0)} |")
    print(f"| **all** | {sum(tot.values())} | {tot['rejected']} | {tot['same']} | {tot['FAIL']} |")
    for f in fails[:20]:
        print("FAIL", f)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
