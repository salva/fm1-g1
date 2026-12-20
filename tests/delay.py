"""Compare fixed-scale delay stores in a disposable copy of the real engine.

Run from the repo root: python3 tests/delay.py (NumPy, cc, patch).
The normal firmware and test suite always use the unmodified core.
"""
import csv
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np


def build(name, flags):
    exe = root / name
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-ffp-contract=off',
                    *flags, *sorted((root / 'core').glob('*.c')), root / 'tests/delay.c',
                    'tests/delay_probe.c', '-lm', '-o', exe], check=True)
    return exe


def render(exe, args):
    run = subprocess.run([exe, *map(str, args)], capture_output=True, check=True)
    audio = np.frombuffer(run.stdout, np.float32).reshape(-1, 2).astype(float)
    assert len(audio) and np.isfinite(audio).all()
    peaks = np.zeros(5)
    clips = np.zeros(5, dtype=np.int64)
    for line in run.stderr.decode().splitlines():
        if line.startswith('LINE '):
            _, lane, low, high, count, clipped = line.split()
            peaks[int(lane)] = max(abs(float(low)), abs(float(high)))
            clips[int(lane)] = int(clipped)
    return audio, peaks, clips


def db(audio):
    return 10 * math.log10(max(1e-30, np.mean(audio ** 2)))


def tail(audio):
    last = audio[-44100:]
    mean = last.mean(axis=0)
    return db(last - mean), db(mean)


def compare(name, args, ref, out, clips):
    assert out.shape == ref.shape
    active = slice(0, 44100 * (1 if args[0] == 0 else 2))
    snr = db(ref[active]) - db(out[active] - ref[active])
    # Wet impulse: compare the initial reflections and last second separately.
    # Do not interpret the last second of a held note as a silence test.
    mid = slice(3 * 44100, 4 * 44100)
    metrics = [snr, db(ref[active]), db(out[active]), db(ref[mid]), db(out[mid]),
               *tail(ref), *tail(out)]
    return [name, *args, *clips, *(round(x, 2) for x in metrics)]


def experiment():
    shutil.copytree('core', root / 'core')
    (root / 'tests').mkdir()
    shutil.copy('tests/delay.c', root / 'tests')
    raw = build('original', [])
    subprocess.run(['patch', '-s', '-p1'], input=Path('tests/delay.patch').read_bytes(),
                   cwd=root, check=True)
    fp = build('fp', ['-DDELAY_PROBE=1'])
    banks = [(p, a) for p, n in [(8, 7), (12, 3)] for a in range(n)]
    calibration = [(p, a, 2, 127) for p, a in banks] + [(0, 0, m, 0) for m in (0, 1)]
    maxima = np.zeros(5)
    for args in calibration:
        ref, peaks, _ = render(fp, args)
        assert np.array_equal(ref, render(raw, args)[0]), args
        maxima = np.maximum(peaks, maxima)
    assert np.all(maxima > 0)
    scales = np.floor(32767 / (maxima * math.sqrt(2))).astype(int)
    print('peaks:', maxima, 'scales:', scales, flush=True)
    flags = ['-DDELAY_PROBE=1', '-DDELAY_SCALES=' + ','.join(map(str, scales))]
    strings = [(p, a, m, v) for p, a in banks for m, v in
               [(0, 127), (0, 16), (0, 1), (1, 127), (3, 127)]]
    space = [(0, 0, m, loss) for m in (0, 1, 2) for loss in (30, 60)] + [(0, 0, 2, 0)]
    with open('build/delay-results.csv', 'w', newline='') as stream:
        results = csv.writer(stream)
        results.writerow(('variant preset algo mode level primary secondary comb ap1 ap2 '
                          'snr ref_active active ref_mid mid ref_last ref_dc last dc').split())
        for variant, cases in [('STRINGS', strings), ('SPACE', space)]:
            for trunc in (0, 1):
                name = variant + ('-trunc' if trunc else '-round')
                exe = build(name, flags + [f'-DINT_{variant}=1', f'-DDELAY_TRUNC={trunc}'])
                for args in cases + calibration:
                    ref = render(fp, args)[0]
                    out, _, clips = render(exe, args)
                    if variant == 'STRINGS' and args[0] == 0:
                        assert np.array_equal(ref, out)
                    enabled = clips[:2] if variant == 'STRINGS' else clips[2:]
                    results.writerow(compare(name, args, ref, out,
                                             [*enabled, '', '', ''] if variant == 'STRINGS'
                                             else ['', '', *enabled]))
                stream.flush()
                print(name, 'done', flush=True)


if __name__ == '__main__':
    Path('build').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        root = Path(tmp)
        experiment()
