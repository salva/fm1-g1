"""Strict FM-1 simulator stress test for G1_BENCH_CC=1 releases."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PRESETS = {12: 'LUTE HARP PSALTERY GURDY REBEC SHAWM BAGPIPE ORGAN'.split(),
           8: 'HARP NYLON TWELVE SITAR BANJO KOTO BASS BOW'.split()}


def run(job):
    emulator, variant, inst, algo, low = job
    name = ('BARD' if inst == 12 else 'TWANG') + '-' + PRESETS[inst][algo] + '-' + str(low)
    build = ROOT / 'build' / ('freertos-forth' + variant + '-cc') / 'app/build'
    out = ROOT / 'build/bench-xq' / (variant or 'xq') / name
    out.mkdir(parents=True, exist_ok=True)
    dump = out / 'ram.bin'
    dump.unlink(missing_ok=True)
    # The MOON example adds a visible entry just after HAUNT.
    steps = inst + (variant == '-sounds' and inst > 3)
    keys = ['1100:mB07701', f'1300:mB074{64+steps:02x}', f'1500:mB075{64+algo:02x}']
    if low == 110:
        keys += ['1580:e3:+100', '1650:e4:+100']
    notes = list(range(low, low+8))
    for start in [1750, 2480]:
        if start > 1750:
            keys.extend(f'{start-90+5*j}:m80{k:02x}00' for j, k in enumerate(notes))
        keys.extend(f'{start+4*j}:m90{k:02x}70' for j, k in enumerate(notes))
    log = subprocess.check_output([emulator, '--fwsc', next(build.glob('g1-*.fwsc')), '--bench', '2690'],
                                  cwd=out, env=dict(os.environ, FM1_STRICT='1', FM1_DUMPRAM=dump.name,
                                                    FM1_BENCH_KEYS=','.join(keys), FM1_BENCH_WAV='audio.raw'),
                                  text=True, stderr=subprocess.STDOUT, timeout=300)
    (out / 'log').write_text(log)
    ram = dump.read_bytes()
    table = subprocess.check_output(['readelf', '-sW', build / 'g1.elf'], text=True)
    sym = {x[7]: (int(x[1], 16)-0x1c00000, int(x[2], 0)) for line in table.splitlines()
           if len(x := line.split()) >= 8 and x[3] == 'OBJECT'}
    def word(k):
        return struct.unpack_from('<I', ram, sym[k][0])[0]
    off, size = sym['voices']
    voices = [ram[j:j+5] for j in range(off, off+size, size//8)]
    if word('cur_i') != inst or sorted(v[2] for v in voices) != notes or any(
            v[4] != 1+inst*9+algo or not v[1] for v in voices):
        raise ValueError((name, word('cur_i'), [list(v) for v in voices]))
    if not any((out / 'audio.raw').read_bytes()[-20000:]) or not word('pf_blocks'):
        raise ValueError('silent or empty run: '+name)
    late = int(re.search(r'^starved: (\d+) audio halves', log, re.M)[1])
    peak = word('pf_audio_max')
    print(variant or 'xq', name, peak, 'us', late, 'late', word('ev_overflows'), 'overflows', flush=True)
    return late or word('ev_overflows') or peak >= 5805


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('emulator', type=Path)
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--baseline', action='store_true')
    parser.add_argument('--moon', action='store_true', help='SND1 build with the MOON example')
    args = parser.parse_args()
    cases = [(i, a, 55) for i in PRESETS for a in range(8)]
    cases += [(8, 7, 42), (12, 3, 42), (12, 5, 64), (8, 5, 58)]
    cases += [(i, a, 96) for i, a in [(12, 5), (12, 7), (8, 7), (8, 5)]]
    cases += [(12, a, 110) for a in range(3, 8)]
    # Cross the three-code fast-path threshold within a chord.
    cases += [(12, a, k) for a, k in [(3, 99), (4, 108), (5, 99), (6, 106), (7, 99)]]
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(run, [(args.emulator.resolve(), v, *case)
                                     for v in (['-sounds'] if args.moon else ['', '-mu'] if args.baseline else [''])
                                     for case in cases]))
    if any(results):
        raise SystemExit('Missed audio deadline or event overflow')
