"""Re-rank compare_xq.py host renders. Install visqol-python[accel]==3.8.0.

OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 python3 tools/samples/perceptual_xq.py build/xq
"""
import argparse
import csv
from concurrent.futures import ProcessPoolExecutor
from functools import cache
from pathlib import Path

import numpy as np
from scipy import signal
from scipy.io import wavfile
from visqol import VisqolApi


@cache
def model():
    api = VisqolApi()
    api.create(mode="audio")
    return api


def mos(ref, test):
    # Give the first attack room after ViSQOL's initial half-patch offset.
    # Repeats sample several patch positions, not independent observations.
    def clip(x):
        return np.r_[np.zeros(19200), np.tile(x, 3)]
    return model().measure_from_arrays(clip(ref), clip(test), sample_rate=48000).moslqo


def masking(ref, test):
    """Approximate simultaneous masking screen, not PEAQ or calibrated SPL.

    Compare error power per Bark band with spread masker energy. Use a
    spectral-flatness tonality estimate and a higher masking offset for tones.
    Report p95 of the worst band per frame, so short noisy regions stand out.
    """
    f, t, z = signal.stft(np.stack([ref, test-ref]), 48000, nperseg=1024, noverlap=768)
    keep = (f >= 40) & (f <= 18000)
    f = f[keep]
    bark = 13*np.arctan(.00076*f) + 3.5*np.arctan((f/7500)**2)
    bands = np.arange(25)
    p = 2*abs(z[:, keep])**2 / 1.5  # Hann window power correction
    energy, error = (bands[:, None] == bark.astype(int)) @ p
    delta = bands[:, None] - bands
    spread = 10.**(-np.abs(delta)*np.where(delta > 0, 12, 27)/10)
    flat = np.mean(np.log(p[0]+1e-20), axis=0) - np.log(np.mean(p[0], axis=0)+1e-20)
    tonal = np.clip(-10*flat/np.log(10)/60, 0, 1)
    offset = 5.5 + (9 + bands[:, None])*tonal
    khz = f/1000
    ath = 3.64*khz**-.8 - 6.5*np.exp(-.6*(khz-3.3)**2) + .001*khz**4
    floor = np.array([ath[bark.astype(int) == b].min(initial=120.) for b in bands])
    # Assume 90 dB SPL for unit RMS. All variants share the note's gain.
    threshold = np.maximum(10**((floor[:, None]-90)/10), (spread @ energy)*10**(-offset/10))
    worst = 10*np.log10(np.maximum(1e-15, (error/threshold).max(axis=0)))
    phases = dict(full=t >= 0, attack=t < .12, body=(t >= .12) & (t < 1.52), tail=t >= 1.52)
    return {f'nmr_{k}': np.percentile(worst[m], 95) for k, m in phases.items()}


def measure(job):
    root, row = job
    def read(label):
        rate, x = wavfile.read(root / f"{int(row['zone']):02}-engine-{label}.wav")
        assert rate == 44100
        return signal.resample_poly(x.mean(axis=1)/32768, 160, 147)

    ref, current = read('ref'), read('mu')
    results = []
    for label in ('mu', 'x5', 'x4'):
        x = current if label == 'mu' else read(label)
        result = dict(zone=row['zone'], bank=row['bank'], kind=row['kind'],
                      midi=round(float(row['key'])) + (12 if row['bank'] == 'BASS' else 0),
                      codec=label, snr=row['engine_'+label], mos=mos(ref, x),
                      vs_current=mos(current, x) if label != 'mu' else '',
                      **masking(ref, x))
        results.append(result)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--jobs', type=int, default=6)
    args = parser.parse_args()
    with (args.root / 'scores.csv').open() as f:
        jobs = [(args.root, r) for r in csv.DictReader(f) if r['engine_mu']]
    with ProcessPoolExecutor(args.jobs) as pool:
        rows = [r for group in pool.map(measure, jobs) for r in group]
    with (args.root / 'perceptual.csv').open('w', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)
    for codec in ('mu', 'x5', 'x4'):
        data = [r for r in rows if r['codec'] == codec]
        for key in ('mos', 'vs_current', 'nmr_full', 'nmr_attack', 'nmr_body', 'nmr_tail'):
            if data[0][key] == '':
                continue
            worst = sorted(data, key=lambda r: r[key], reverse=key.startswith('nmr'))[:4]
            print(codec, key, round(np.median([r[key] for r in data]), 3),
                  [(r['bank'], r['zone'], round(r[key], 3)) for r in worst])
