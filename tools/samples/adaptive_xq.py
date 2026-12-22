"""Pack an offline mixed-width bank from compare_xq.py and perceptual_xq.py."""
import argparse
from concurrent.futures import ProcessPoolExecutor
import csv
import ctypes
import json
from pathlib import Path
import subprocess

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

from perceptual_xq import mos
from compare_xq import codec


def probes(rows):
    bard = 'LUTE FOLKHARP PSALTERY CELLO FIDDLE SHAWM PIPES ORGAN'.split()
    twang = 'CONCERTHARP GUITAR_SOFT GUITAR_HARD SITAR BANJO KOTO BASS CELLO'.split()
    for r in rows:
        bank = r['bank']
        i = int(r['zone'])
        if bank == 'BASSBOW':
            yield i, 0, 0, 36
            continue
        # Match smp_pick: nearest root within the bank, ties go lower.
        family = [s for s in rows if s['bank'] == bank]
        root = round(float(r['key']))
        pitches = [p for p in range(root-5, root+6)
                   if min(family, key=lambda s: abs(float(s['key'])-p)) == r]
        for inst, names in [(12, bard), (8, twang)]:
            if bank in names:  # CELLO is shared by two presets
                for pitch in sorted({min(pitches), root, max(pitches)}):
                    yield i, inst, names.index(bank), pitch + (12 if bank == 'BASS' else 0)


def evaluate(job):
    root, probe, label = job
    i, inst, algo, note = probe
    if not inst:
        # No direct preset for BASSBOW. Use the isolated looped drone.
        def dry(k):
            rate, x = wavfile.read(root / f'{i:02}-{k}.wav')
            assert rate == 44100
            return resample_poly(x.astype(float)/32768, 160, 147)
        return mos(dry('ref'), dry(label))

    def render(k):
        raw = subprocess.check_output([root / 'reader', str(inst), str(algo), str(note), root / f'{k}.f32'])
        return np.frombuffer(raw, dtype='i4').reshape(-1, 2).astype(float)

    ref, test = render('ref'), render(label)
    gain = .88 / max(abs(ref).max(), abs(test).max())
    def mono(x):
        y = x * gain
        y[-1024:] *= np.linspace(1, 0, 1024)[:, None]
        return resample_poly((y*32767).astype('<i2').mean(axis=1)/32768, 160, 147)
    return mos(mono(ref), mono(test))


def shaped(root, lib, row, bits):
    """Alternative encoder-only noise shaping for exposed high frequencies."""
    i = int(row['zone'])
    ref = np.fromfile(root / f'{i:02}-ref.f32', dtype='f4').astype(float)
    scale = abs(ref).max()/32000
    pcm = np.rint(ref/scale).astype(np.int16)
    loop = int(row['loop'])
    parts = (pcm,) if loop == len(pcm) else (pcm[:loop], pcm[loop:])
    blocks, outputs = zip(*(codec(lib, part, int(row['rate']), bits, 0x100, -.95)
                            for part in parts))
    return b''.join(blocks), (np.concatenate(outputs)*scale).astype('f4')


def main(args):
    root = args.root
    with (root / 'scores.csv').open() as f:
        rows = list(csv.DictReader(f))
    with (root / 'perceptual.csv').open() as f:
        scores = {(int(r['zone']), int(r['midi'])): float(r['mos'])
                  for r in csv.DictReader(f) if r['codec'] == 'x4'}
    tests = list(probes(rows))
    first = {p: scores[p[0], p[3]] for p in tests
             if (p[0], p[3]) in scores and not (p[1] == 8 and rows[p[0]]['bank'] == 'CELLO')}
    with ProcessPoolExecutor(args.jobs) as pool:
        extra = [p for p in tests if p not in first]
        first.update(zip(extra, pool.map(evaluate, [(root, p, 'x4') for p in extra])))
        promote = {p[0] for p in tests if not first[p] > args.threshold}
        lib = ctypes.CDLL(str(args.library.resolve()))
        alternatives = {}
        for bits in (4, 5):
            trial = np.fromfile(root / f'x{bits}.f32', dtype='f4')
            for i in promote:
                data, cut = shaped(root, lib, rows[i], bits)
                off = sum((int(r['samples'])+3)//4*4 for r in rows[:i])
                trial[off:off+len(cut)] = cut
                alternatives[i, bits] = data, cut
            trial.tofile(root / 'trial.f32')
            targets = [p for p in tests if p[0] in promote and p[1]]
            alt = dict(zip(targets, pool.map(evaluate, [(root, p, 'trial') for p in targets])))
            passed = {i for i in promote if any(p[0] == i for p in targets) and
                      all(alt[p] > args.threshold for p in targets if p[0] == i)}
            for i in promote - passed:
                del alternatives[i, bits]
            if bits == 4:
                promote -= passed
        for policy in ('zone', 'bank'):
            if policy == 'bank':
                banks = {rows[i]['bank'] for i in promote}
                promote = {i for i, r in enumerate(rows) if r['bank'] in banks}
            payload = bytearray()
            cuts, index = [], []
            for i, row in enumerate(rows):
                bits = 5 if i in promote else 4
                stem = root / f'{i:02}-x{bits}'
                if (i, bits) in alternatives:
                    data, x = alternatives[i, bits]
                    mode = 'static -0.95'
                else:
                    data = stem.with_suffix('.adpcm').read_bytes()
                    x = np.fromfile(stem.with_suffix('.f32'), dtype='f4')
                    mode = row[f'x{bits}_mode']
                n, loop = int(row['samples']), int(row['loop'])
                assert len(data) == int(row[f'x{bits}_bytes'])
                ref = np.fromfile(root / f'{i:02}-ref.f32', dtype='f4')
                index.append(dict(zone=i, bank=row['bank'], bits=bits, offset=len(payload),
                                  size=len(data), samples=n, loop=loop,
                                  reader_scale=float(abs(ref).max()/32000.), shaping=mode))
                payload.extend(data)
                assert len(x) == n
                cuts.append(np.pad(x, (0, -n % 4)))
            print(policy, len(payload), 'bytes; 5-bit zones:', sorted(promote), flush=True)
            if policy == 'bank':
                break
            np.concatenate(cuts).tofile(root / 'mixed.f32')
            jobs = [(root, p, 'mixed' if p[1] else f"x{index[p[0]]['bits']}") for p in tests]
            verified = dict(zip(tests, pool.map(evaluate, jobs)))
            with (root / 'mixed.csv').open('w', newline='') as f:
                w = csv.writer(f)
                w.writerow(['zone', 'inst', 'algo', 'midi', 'bits', 'mos4', 'mixed'])
                for p in tests:
                    w.writerow([*p, index[p[0]]['bits'], first[p], verified[p]])
            failed = [(p, v) for p, v in verified.items() if not v > args.threshold]
            print(len(tests), 'probes; minimum', min(verified.values()), 'failed:', failed)
            if not failed:
                (root / 'mixed.adpcm').write_bytes(payload)
                (root / 'mixed.json').write_text(json.dumps(index, indent=2))
        if failed:
            raise SystemExit('Mixed bank rejected; see mixed.csv')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--threshold', type=float, default=4.1)
    parser.add_argument('--library', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=6)
    main(parser.parse_args())
