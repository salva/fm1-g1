"""python3 tests/artbench.py [--native-vs-native] [--runs 3] [--only NAME]

Compare the VM exactly against redesigned native, then against original
native with bounded BARD pixel differences. Time against original native.
Requires GNU linker --wrap support.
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

from artdiff import LIMITS, art_error, rgb565

ROOT = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-O2", "-ffp-contract=off", "-Wl,--wrap=eng_post"]
ALGOS = dict.fromkeys("COZY ORBIT KOI HAUNT TIDE PIP BONK URCHIN TWANG "
                      "KNOT INK BARD TURBO TILT PLUNK".split(), 8)
ALGOS["LAVA"] = 9


def build(exe, forth, frames, paths=False):
    cmd = [*CC, *FLAGS, f"-DEXPECT_VM={int(forth)}", f"-DART_FRAMES={frames}"]
    if forth:
        cmd += ["-DG1_FORTH=1", "-DG1_TYPED_FRAMES=1", "-Wl,--wrap=art_execute"]
    if paths:
        cmd += ["-DG1_ART_PATHS=1"]
    subprocess.run([*cmd, *sorted((ROOT / "core").glob("*.c")),
                    ROOT / "tests/artbench.c", "-lm", "-o", exe], check=True)


def read_pair(streams, where, field, size):
    a, b = (s.read(size) for s in streams)
    if len(a) != size or len(b) != size:
        raise ValueError(f"{where}: truncated {field} ({len(a)}, {len(b)} of {size})")
    return a, b


def compare_field(streams, where, field, size, width):
    a, b = read_pair(streams, where, field, size)
    if a == b:
        return a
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


def art_pixels(name, where, a, b):
    changed = error = 0
    for x, y in zip(a, b):
        if x != y:
            lo, hi = abs((x & 15) - (y & 15)), abs((x >> 4) - (y >> 4))
            changed += (lo != 0) + (hi != 0)
            error += lo + hi
    return art_error(name, where, changed, error, 2 * len(a))


def save_pair(path, pixels, palette, width):
    from PIL import Image

    colors = [rgb565(c) for c in memoryview(palette).cast("H")]
    height = 2 * len(pixels[0]) // width
    pair = Image.new("RGB", (2 * width, height))
    for i, data in enumerate(pixels):
        image = Image.new("RGB", (width, height))
        image.putdata([colors[k] for byte in data for k in (byte & 15, byte >> 4)])
        pair.paste(image, (i * width, 0))
    pair.save(path)


def compare(exes, expected, selection, allow_art=False, captures=None):
    counts = {}
    worst = {}
    print(f"Comparing {exes[0].name} vs {exes[1].name}", flush=True)
    mode = "original-art" if allow_art else "trace"
    with subprocess.Popen([exes[0], mode, *selection], stdout=subprocess.PIPE) as ref, \
         subprocess.Popen([exes[1], mode, *selection], stdout=subprocess.PIPE) as test:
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
            if key not in expected or algo != (start + (frame >= 64)) % ALGOS[name]:
                raise ValueError(f"{where}: unexpected algorithm")
            if frame != counts.get(key, 0) or frame >= expected[key]:
                raise ValueError(f"{where}: missing or duplicate frame")
            counts[key] = frame + 1
            if allow_art and name in LIMITS:
                pixels = read_pair(streams, where, "pixels", size)
                for metric, value in zip(("changed", "index MAE/12"), art_pixels(name, where, *pixels)):
                    if value > worst.get((name, metric), (-1, ""))[0]:
                        worst[name, metric] = value, where
            else:
                compare_field(streams, where, "pixels", size, width)
            palette = compare_field(streams, where, "palette", colors * 2, width)
            compare_field(streams, where, "rng", 4, width)
            compare_field(streams, where, "g_art", state, width)
            if allow_art and name in LIMITS and captures and frame in (60, 80):
                save_pair(captures / f"{name.lower()}-{start}-{frame}.png", pixels, palette, width)
        for proc in (ref, test):
            if proc.wait():
                raise ValueError(f"{proc.args[0]} trace exited {proc.returncode}")
    for key, n in expected.items():
        if counts.get(key) != n:
            raise ValueError(f"{key}: got {counts.get(key, 0)} frames, expected {n}")
    for (_, metric), (value, where) in worst.items():
        print(f"Worst {metric}: {value:.4%} ({where})")
    scope = " (artwork bounded as above)" if worst else ""
    state = "g_art except LAVA field scratch" if allow_art and ("LAVA", 0) in expected else "full g_art"
    print(f"PASS: {len(expected)} starts × {next(iter(expected.values()))} frames; "
          f"packed pixels and visible RGB565 exact{scope}; all palettes, RNG, {state} and EV_CUE exact")


def measure(exe, expected, selection):
    seen, times = {}, {}
    for row in subprocess.check_output([exe, "time", *selection], text=True).splitlines():
        name, start, *ns = row.split()
        key = name, int(start)
        if key in seen:
            raise ValueError(f"{exe}: duplicate timing for {key}")
        seen[key] = len(ns)
        times.setdefault(name, []).extend(int(t) / 1000 for t in ns)
    if seen != expected:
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
    parser.add_argument("--only", type=str.upper, choices=ALGOS, help="run one instrument")
    parser.add_argument("--captures", type=Path, help="save original | VM artwork PNG pairs here")
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--long", action="store_true", help="512 frames per start, including idle rearm")
    args = parser.parse_args()
    frames = 512 if args.long else 128
    selection = [args.only] if args.only else []
    expected = {(name, a): frames for name in (selection or ALGOS) for a in range(ALGOS[name])}
    if args.runs < 1:
        parser.error("--runs must be positive")
    if args.captures:
        if args.native_vs_native:
            parser.error("--captures requires the VM comparison")
        args.captures.mkdir(parents=True, exist_ok=True)
    label = "native2" if args.native_vs_native else "G1_FORTH=1"
    version = subprocess.check_output([*CC, "--version"], text=True).splitlines()[0]
    print(f"Compiler: {version} ({shlex.join(CC + FLAGS)})", flush=True)
    with tempfile.TemporaryDirectory(prefix="artbench-") as tmp:
        exes = [Path(tmp) / s for s in ("native", label)]
        redesigned = Path(tmp) / "native-paths"
        with ThreadPoolExecutor(3) as pool:
            jobs = [pool.submit(build, exes[0], False, frames),
                    pool.submit(build, exes[1], not args.native_vs_native, frames)]
            if not args.native_vs_native:
                jobs.append(pool.submit(build, redesigned, False, frames, paths=True))
            for job in jobs:
                job.result()
        if not args.native_vs_native:
            compare([redesigned, exes[1]], expected, selection)
        compare(exes, expected, selection, allow_art=not args.native_vs_native, captures=args.captures)
        if not args.native_vs_native:
            print(f"PASS: {sum(expected.values()):,} candidate VM entries per trace, one per draw")
        # Fresh processes reset file statics. Alternate order, never time
        # concurrent draws or include comparison, trace I/O or startup.
        samples = [[], []]
        for run in range(args.runs):
            for i in ((1, 0) if run % 2 else (0, 1)):
                samples[i].append(measure(exes[i], expected, selection))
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
