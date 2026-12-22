#!/usr/bin/env python3
"""Reproduce the G1 device workload and decode the matching ELF's telemetry."""
import argparse
import hashlib
import re
import struct
import subprocess
from pathlib import Path
import os

ROOT = Path(__file__).resolve().parents[1]
KEYS = ('1900:mB07701,2100:REC,2200:REC^,2300:C4@100,2500:E4@95,2600:G4@90,'
        '2800:C4^,2900:E4^,3000:G4^,3500:REC,3600:REC^,3920:m904070,4200:m804000,'
        '4650:e0:+3,5300:C4@100,5700:C4^')
SPL = 'f36f2ab8cd6f3ff14e4b4453a15909ff24132fbc9d76f81e70d42e532c0a99be'


def telemetry(elf, dump, scheduled, require_loop=True, max_input_us=None):
    # PI32v2 release builds split static structs into numbered local symbols.
    # Require the matching layout rather than reporting zero for a missing field.
    tables = subprocess.check_output(['readelf', '-sW', elf], text=True)
    offsets = {line.split()[-1]: int(line.split()[1], 16) - 0x1c00000
               for line in tables.splitlines() if ' OBJECT ' in line}
    ram = dump.read_bytes()

    def word(symbol):
        offset = offsets[symbol]
        if not 0 <= offset <= len(ram) - 4:
            raise ValueError(f'{symbol} outside RAM dump')
        return struct.unpack_from('<I', ram, offset)[0]

    names = ['pf_blocks', 'pf_audio_max', 'pf.0', 'pf.2', 'cur_i', 'loop_gen', 'ev_overflows', 'fm1_lcd_timeouts']
    if scheduled:
        names.extend(['control.4', 'scan.1', 'scan.2', 'scan.3'])
    stats = {name: word(name) for name in names}
    print(stats)
    if 'g1_forth_file.current' in offsets:
        # A failed load skips the drawing. A blank frame can look very fast,
        # so check the actual decompressed programs, not just the FPS counter.
        from g1fs_system import FILES, MODULES
        prefix = 'g1_forth_file.'
        for tag, slot, expected in [('current', 'art', MODULES),
                                    ('have_buttons', 'buttons', ('buttons',)),
                                    ('have_transport', 'transport', ('transport',))]:
            key = ram[offsets[prefix + tag]]
            if not 1 <= key <= len(FILES) or FILES[key - 1] not in expected:
                raise ValueError(f'G1FS {slot}: invalid or missing cache tag {key}')
            name = FILES[key - 1]
            raw = (elf.parent / 'forth-raw' / (name + '.bin')).read_bytes()
            start = offsets[prefix + slot]
            if ram[start:start + len(raw)] != raw:
                raise ValueError(f'G1FS {name}: decompressed bytes differ')
            print(f'G1FS {name}: {len(raw)} bytes verified in RAM')
    if (not stats['pf_blocks'] or not stats['pf.0'] or (require_loop and not stats['loop_gen'])
            or stats['ev_overflows'] or stats['fm1_lcd_timeouts']):
        raise ValueError('Missing workload or firmware error; inspect the RAM dump')
    if scheduled:
        runs = struct.unpack_from('<6I', ram, offsets['longest_run'])
        print('Longest runs (us including IRQs):',
              dict(zip(('Control', 'LCD', 'Storage', 'Comms', 'Render', 'Idle'), (t // 24 for t in runs))))
        print(f"Control gap {stats['control.4']} us, input gap {stats['scan.1']} us, "
              f"MIDI queue peak {stats['scan.2']}, TRS losses {stats['scan.3']}")
        if stats['scan.3'] or not stats['scan.1']:
            raise ValueError('TRS input loss or missing input scans')
        if max_input_us is not None and stats['scan.1'] > max_input_us:
            raise ValueError(f'Input interval exceeded {max_input_us} us')
        # app/rtos/scheduler.c: each painted region begins with two guard words.
        pos = offsets['stacks']
        for task, size in [('Idle', 2048), ('LCD', 4096), ('Storage', 6144), ('Comms', 4096), ('Render', 6144)]:
            end = pos + 8 + size
            if pos < 0 or end > len(ram) or ram[pos:pos+8] != b'KTSGKTSG':
                raise ValueError(f'{task}: stack layout or guard mismatch')
            pos += 8
            start = pos
            while pos < end and ram[pos:pos+4] == b'KTSG':
                pos += 4
            print(f'{task}: {pos-start}/{size} bytes untouched')
            if pos - start < 512:
                raise ValueError(f'{task}: less than 512 bytes stack margin')
            pos = end


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('emulator', type=Path, help='path to fm1-live v0.6.0')
    parser.add_argument('--version', default='0.2.0')
    parser.add_argument('--forth', action='store_true',
                        help='compare native and Forth FreeRTOS only (FM1B_CPU2=0 for single-core)')
    parser.add_argument('--keys', default=KEYS, help='FM1_BENCH_KEYS event sequence')
    parser.add_argument('--duration', type=int, default=6800, help='emulator duration in ms')
    parser.add_argument('--max-input-us', type=int, help='fail if a scheduled input scan gap exceeds this limit')
    args = parser.parse_args()
    if args.duration <= 0:
        parser.error('--duration must be positive')
    variants = ('bare', 'freertos', 'freertos-single')
    reference = ROOT
    if args.forth:
        suffix = '-single' if os.environ.get('FM1B_CPU2') == '0' else ''
        variants = ('freertos' + suffix, 'freertos-forth' + suffix)
        reference = ROOT / 'build' / variants[0]
    loader = (reference / 'app/build/loader/ota.bin').read_bytes()
    for variant in variants:
        source = ROOT if variant == 'bare' else ROOT / 'build' / variant
        image = source / 'app/build'
        package = image / f'g1-{args.version}.fwsc'
        boot = package.read_bytes()[0x400 + 20:0x4400 + 20]
        if hashlib.sha256(boot).hexdigest() != SPL or (image / 'loader/ota.bin').read_bytes() != loader:
            raise ValueError(f'{variant}: boot sectors or update loader differ')
        out = ROOT / 'build' / f'bench-{variant}'
        out.mkdir(parents=True, exist_ok=True)
        dump = out / 'ram.bin'
        dump.unlink(missing_ok=True)
        print(variant, flush=True)
        result = subprocess.run([args.emulator.resolve(), '--fwsc', package, '--bench', str(args.duration)],
                                cwd=out, env=dict(os.environ, FM1_STRICT='1', FM1_BENCH_KEYS=args.keys,
                                                  FM1_DUMPRAM=dump.name, FM1_BENCH_WAV='audio.raw',
                                                  FM1_BENCH_PANEL='panel.ppm'),
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
        (out / 'output.log').write_text(result.stdout)
        print(result.stdout)
        result.check_returncode()
        if not re.search(r'^starved: 0 audio halves\b', result.stdout, re.M):
            raise ValueError(f'{variant}: missing or late audio refills')
        # A custom workload may play notes without recording a loop.
        telemetry(image / 'g1.elf', dump, variant != 'bare', require_loop=args.keys == KEYS and args.duration >= 6800,
                  max_input_us=args.max_input_us)


if __name__ == '__main__':
    main()
