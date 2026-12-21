"""python3 tests/artbench.py [--native-vs-native] [--runs 3]

Compare every frame before timing. The default candidate is compiled with
-DG1_FORTH=1; this tests whatever dispatch core provides for that define.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shlex
from statistics import median
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def build(exe, forth):
    cmd = shlex.split(os.environ.get("CC", "cc"))
    cmd += ["-std=c11", "-O2", "-ffp-contract=off"]
    if forth:
        cmd.append("-DG1_FORTH=1")
    subprocess.run([*cmd, *sorted((ROOT / "core").glob("*.c")),
                    ROOT / "tests/artbench.c", "-lm", "-o", exe], check=True)


def compare_field(streams, where, field, size, width):
    a, b = (s.read(size) for s in streams)
    if len(a) != size or len(b) != size:
        raise ValueError(f"{where}: truncated {field} ({len(a)}, {len(b)} of {size})")
    if a == b:
        return
    j = next(i for i in range(size) if a[i] != b[i])
    if field == "pixels":
        pos = 2 * j + int((a[j] ^ b[j]) & 15 == 0)
        loc = f"({pos % width},{pos // width})"
        x, y = ((data[j] >> (4 * (pos % 2))) & 15 for data in (a, b))
    else:
        unit = {"palette": 2, "rng": 4, "g_art": 1}[field]
        loc = f"[{j // unit}]"
        j -= j % unit
        x, y = (int.from_bytes(data[j:j + unit], sys.byteorder) for data in (a, b))
    raise ValueError(f"{where}: {field}{loc} native={x:#x} candidate={y:#x}")


def compare(exes):
    counts = {}
    with subprocess.Popen([exes[0], "trace"], stdout=subprocess.PIPE) as ref, \
         subprocess.Popen([exes[1], "trace"], stdout=subprocess.PIPE) as test:
        streams = ref.stdout, test.stdout
        while True:
            a, b = (s.readline(256) for s in streams)
            if a != b:
                raise ValueError(f"frame header mismatch: native={a!r} candidate={b!r}")
            if not a:
                break
            name, *values = a.decode("ascii").split()
            start, frame, algo, width, size, colors, state = map(int, values)
            where = f"{name} start={start} frame={frame} algo={algo}"
            key = name, start
            if frame != counts.get(key, 0):
                raise ValueError(f"{where}: missing or duplicate frame")
            counts[key] = frame + 1
            for field, n in (("pixels", size), ("palette", colors * 2),
                             ("rng", 4), ("g_art", state)):
                compare_field(streams, where, field, n, width)
        for proc in (ref, test):
            if proc.wait():
                raise ValueError(f"{proc.args[0]} trace exited {proc.returncode}")
    if {name for name, _ in counts} != {"COZY", "BARD", "TILT"}:
        raise ValueError("missing instrument traces")
    print(f"PASS: {sum(counts.values())} frames, {len(counts)} algorithm starts; "
          "packed pixels, palette, visible RGB565, RNG and active g_art exact")
    return counts


def measure(exe, counts):
    seen, totals = {}, {}
    for row in subprocess.check_output([exe, "time"], text=True).splitlines():
        name, start, frames, ns = row.split()
        seen[name, int(start)] = int(frames)
        totals[name] = totals.get(name, 0) + int(ns)
    if seen != counts:
        raise ValueError(f"{exe}: timing workload differs from trace")
    totals["ALL"] = sum(totals.values())
    return totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native-vs-native", action="store_true")
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    label = "native2" if args.native_vs_native else "G1_FORTH=1"
    with tempfile.TemporaryDirectory(prefix="artbench-") as tmp:
        exes = [Path(tmp) / s for s in ("native", label)]
        with ThreadPoolExecutor(2) as pool:
            list(pool.map(build, exes, [False, not args.native_vs_native]))
        counts = compare(exes)
        # Fresh processes reset file statics. Alternate order, never time
        # concurrent draws or include comparison, trace I/O or startup.
        samples = [[], []]
        for run in range(args.runs):
            for i in ((1, 0) if run % 2 else (0, 1)):
                samples[i].append(measure(exes[i], counts))
        print(f"Draw CPU us/frame (median of {args.runs} runs)")
        print(f"{'':6} {'frames':>7} {'native':>10} {label:>12} {'ratio':>8}")
        for name in samples[0][0]:
            n = sum(v for (inst, _), v in counts.items() if name in (inst, "ALL"))
            a, b = (median(r[name] for r in runs) / n / 1000 for runs in samples)
            print(f"{name:6} {n:7} {a:10.2f} {b:12.2f} {b/a:7.3f}x")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"artbench: {error}")
