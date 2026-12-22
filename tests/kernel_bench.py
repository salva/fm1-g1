"""Compare two replayed PLUNK fixtures with the same preset changes and notes.

python3 tests/kernel_bench.py REF_JOB REF_BUILD JOB BUILD NEW_OUTPUT
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
for name in ('reference_job', 'reference', 'job', 'build', 'output'):
    parser.add_argument(name, type=Path)
parser.add_argument('--workers', type=int, default=4)
parser.add_argument('--presets', type=int, nargs='+', default=range(17))
args = parser.parse_args()
args.output.mkdir()
fixtures = [(args.reference_job, args.reference), (args.job, args.build)]


def compare(preset):
    results = [[], []]
    intervals = [[], []]
    errors = []
    for run in range(4):  # first pair warms the host caches
        for side in ((0, 1) if run % 2 == 0 else (1, 0)):
            path = args.output/f'{preset:02}-{run}-{side}'
            command = [sys.executable, Path(__file__).with_name('startup_boot.py'),
                       *fixtures[side], path, 'normal', str(preset)]
            proc = subprocess.run(command, capture_output=True, text=True)
            path.with_suffix('.txt').write_text(proc.stdout+proc.stderr)
            if proc.returncode:
                errors.append(path.name)
            elif run:
                results[side].append(list(map(float, proc.stdout.split()[-4:])))
                stamps = path/'intervals_us.txt'
                if stamps.exists():
                    intervals[side].append(list(map(float, stamps.read_text().split())))
        if errors:
            return f'{preset:02} FAIL: see {errors}', False
    before, after = results
    times = [[row[1] for row in samples] for samples in results]
    delta = (median(times[1])/median(times[0])-1)*100
    report = (f'{preset:02} draw_us {times[0]} -> {times[1]} {delta:+.2f}% '
              f'input_us {max(r[2] for r in before):g} -> {max(r[2] for r in after):g} '
              f'audio_us {max(r[3] for r in before):g} -> {max(r[3] for r in after):g}')
    if any(intervals):
        assert all(len(group) == 3 for group in intervals)
        a, b = [median(t for sample in group for t in sample) for group in intervals]
        change = (b/a-1)*100
        return report + f' frame_us {a:.1f} -> {b:.1f} {change:+.2f}%', change <= 5
    return report, delta <= 5


with ThreadPoolExecutor(args.workers) as pool, (args.output/'report').open('w') as log:
    passed = True
    for line, ok in pool.map(compare, args.presets):
        print(line, flush=True)
        print(line, file=log, flush=True)
        passed &= ok
sys.exit(0 if passed else 1)
