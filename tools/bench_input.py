#!/usr/bin/env python3
"""Replay USB MIDI on 16 fresh emulator boots using one saved FM-1 state."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
NAMES = 'COZY ORBIT KOI HAUNT TIDE PIP BONK URCHIN TWANG LAVA KNOT INK BARD TURBO TILT PLUNK'.split()
NOTES = [60, 64, 67, 72, 71, 67, 64, 62, 65, 69, 72, 76, 74, 71, 67, 60]
HELLO = 'f07d53520101f7'


def phrase(delta):
    events = [(1500, HELLO), (3000, 'f07d535203f7'), (3520, 'b07701'),
              (5730, HELLO), (8572, 'b07701')]
    if delta:
        events.append((1700, f'f07d4c430302{64 + delta:02x}f7'))
    for j, note in enumerate(NOTES):
        start = 3580 + j * 312
        velocity = (106, 84, 94, 80)[j % 4]
        events.extend([(start, f'90{note:02x}{velocity:02x}'), (start + 266, f'80{note:02x}00')])
    return ';'.join(f'{ms}:{data}' for ms, data in sorted(events))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('emulator', type=Path)
    parser.add_argument('package', type=Path)
    parser.add_argument('flash', type=Path, help='1 MiB raw flash.bin; never modified')
    parser.add_argument('initial', choices=NAMES, help='instrument selected on boot')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--max-input-us', type=int, default=8000)
    args = parser.parse_args()
    flash = bytearray(args.flash.read_bytes())
    firmware = args.package.read_bytes()[1044:]
    if len(flash) != 1048576 or len(firmware) < 0x93000:
        parser.error('expected an FM-1 flash dump and a full G1 package')
    flash[0x4000:0x93000] = firmware[0x4000:0x93000]
    command = [args.emulator.resolve(), '--fwsc', args.package.resolve(), '--usb',
               '--flash', 'flash.bin', '--shot', '8910', '--lcd-only']

    def run(name):
        delta = (NAMES.index(name) - NAMES.index(args.initial) + 8) % 16 - 8
        env = dict(os.environ, FM1_STRICT='1', FM1_USB_TRACE='1',
                   FM1_BENCH_KEYS='1100:mB07701', FM1_USB_SEND=phrase(delta))
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as folder:
            (Path(folder) / 'work').mkdir()
            (Path(folder) / 'flash.bin').write_bytes(flash)
            log = subprocess.check_output(command, cwd=folder, env=env, text=True,
                                          stderr=subprocess.STDOUT, timeout=300)
        messages = [bytes.fromhex(line.split('usb in:')[1])[6:-1].decode('latin1')
                    for line in log.splitlines() if 'usb in:  f0 7d 53 52 10 ' in line]
        presets = [m for m in messages if m.startswith('G1. ')]
        perf = [m for m in messages if m.startswith('PERF.')]
        if not presets or not presets[-1].startswith(f'G1. {name}. ') or len(perf) != 2:
            raise ValueError(f'{name}: wrong boot selection or missing PERF replies')
        stats = perf[-1]
        def metric(key):
            return int(re.search(rf'\b{key} (\d+)', stats)[1])
        failed = (metric('INPUT') > args.max_input_us or metric('OVERFLOWS') or metric('LOSS')
                  or metric('CORES') != 2 or not metric('FPS'))
        return f'{presets[-1]}: {stats}', failed

    (ROOT / 'build').mkdir(exist_ok=True)
    errors = 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for line, failed in pool.map(run, NAMES):
            print('FAIL' if failed else 'PASS', line, flush=True)
            errors += bool(failed)
    if errors:
        raise SystemExit(f'{errors} input workloads outside budget')


if __name__ == '__main__':
    main()
