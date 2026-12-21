"""python3 tests/artbench.py [--native-vs-native] [--runs 3]

Compare every frame before timing. The default candidate is compiled with
-DG1_FORTH=1 and must enter art_run exactly once per draw. Requires GNU
linker --wrap support.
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
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-O2", "-ffp-contract=off", "-Wl,--wrap=eng_post"]
EXPECTED = {(name, a): 128 for name in ("COZY", "BARD", "TILT") for a in range(8)}


def build(exe, forth):
    cmd = [*CC, *FLAGS, f"-DEXPECT_VM={int(forth)}", f"-DART_FRAMES={next(iter(EXPECTED.values()))}"]
    if forth:
        cmd += ["-DG1_FORTH=1", "-Wl,--wrap=art_run"]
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
            if a.split()[:-1] != b.split()[:-1] or bool(a) != bool(b):
                raise ValueError(f"frame header mismatch: native={a!r} candidate={b!r}")
            if not a:
                break
            name, *values = a.decode("ascii").split()
            start, frame, algo, width, size, colors, state, cue = map(int, values)
            where = f"{name} start={start} frame={frame} algo={algo}"
            other = int(b.split()[-1])
            if cue != other:
                raise ValueError(f"{where}: EV_CUE native={cue} candidate={other} (-1=none)")
            key = name, start
            if key not in EXPECTED or algo != (start + (frame >= 64)) % 8:
                raise ValueError(f"{where}: unexpected algorithm")
            if frame != counts.get(key, 0) or frame >= EXPECTED[key]:
                raise ValueError(f"{where}: missing or duplicate frame")
            counts[key] = frame + 1
            for field, n in (("pixels", size), ("palette", colors * 2),
                             ("rng", 4), ("g_art", state)):
                compare_field(streams, where, field, n, width)
        for proc in (ref, test):
            if proc.wait():
                raise ValueError(f"{proc.args[0]} trace exited {proc.returncode}")
    for key, n in EXPECTED.items():
        if counts.get(key) != n:
            raise ValueError(f"{key}: got {counts.get(key, 0)} frames, expected {n}")
    print(f"PASS: 24 starts × {next(iter(EXPECTED.values()))} frames; packed pixels, palette, "
          "visible RGB565, RNG, active g_art and EV_CUE exact")


def measure(exe):
    seen, times = {}, {}
    for row in subprocess.check_output([exe, "time"], text=True).splitlines():
        name, start, *ns = row.split()
        key = name, int(start)
        if key in seen:
            raise ValueError(f"{exe}: duplicate timing for {key}")
        seen[key] = len(ns)
        times.setdefault(name, []).extend(int(t) / 1000 for t in ns)
    if seen != EXPECTED:
        raise ValueError(f"{exe}: timing workload differs from trace")
    times["ALL"] = [t for frames in times.values() for t in frames]
    return times


def summary(runs, name):
    means = [sum(r[name]) / len(r[name]) for r in runs]
    frames = sorted(t for r in runs for t in r[name])
    p99 = frames[(99 * len(frames) - 1) // 100]  # nearest rank
    return median(means), min(means), max(means), p99


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native-vs-native", action="store_true")
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--long", action="store_true", help="512 frames per start, including idle rearm")
    args = parser.parse_args()
    if args.long:
        EXPECTED.update(dict.fromkeys(EXPECTED, 512))
    if args.runs < 1:
        parser.error("--runs must be positive")
    label = "native2" if args.native_vs_native else "G1_FORTH=1"
    version = subprocess.check_output([*CC, "--version"], text=True).splitlines()[0]
    print(f"Compiler: {version} ({shlex.join(CC + FLAGS)})", flush=True)
    with tempfile.TemporaryDirectory(prefix="artbench-") as tmp:
        exes = [Path(tmp) / s for s in ("native", label)]
        with ThreadPoolExecutor(2) as pool:
            list(pool.map(build, exes, [False, not args.native_vs_native]))
        compare(exes)
        if not args.native_vs_native:
            print(f"PASS: {sum(EXPECTED.values()):,} candidate VM entries, one per draw")
        # Fresh processes reset file statics. Alternate order, never time
        # concurrent draws or include comparison, trace I/O or startup.
        samples = [[], []]
        for run in range(args.runs):
            for i in ((1, 0) if run % 2 else (0, 1)):
                samples[i].append(measure(exes[i]))
        print(f"Draw CPU us/frame ({args.runs} run means; pooled individual frame p99)")
        print(f"{'':6} {'build':>12} {'median':>10} {'min':>10} {'max':>10} {'p99':>10} {'ratio':>8}")
        for name in samples[0][0]:
            for build_name, runs in zip(("native", label), samples):
                mid, low, high, p99 = summary(runs, name)
                if build_name == "native":
                    baseline = mid
                print(f"{name:6} {build_name:>12} {mid:10.2f} {low:10.2f} "
                      f"{high:10.2f} {p99:10.2f} {mid/baseline:7.3f}x")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"artbench: {error}")
