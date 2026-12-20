#!/usr/bin/env python3
"""Measure multi-entry module candidates. XIP bytes are for sizing, not execution."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'base/tools'))
import lz4blk

build = ROOT / 'app/build'
elf = build / 'g1.elf'
text = (build / 'text.bin').read_bytes()
headers = subprocess.check_output(['readelf', '-SW', elf], text=True)
section = next(line.split(']')[1].split() for line in headers.splitlines() if '] .text ' in line)
base = int(section[2], 16)
assert int(section[4], 16) == len(text)
symbols = subprocess.check_output(['readelf', '-sW', elf], text=True)
functions = {}
for line in symbols.splitlines():
    fields = line.split()
    if len(fields) != 8 or fields[3] != 'FUNC':
        continue
    start, size = int(fields[1], 16) - base, int(fields[2])
    if size and 0 <= start <= len(text) - size:
        functions[fields[-1]] = text[start:start + size]


def measure(name, entries, private=()):
    # Model the fixed-address linker with relative pointers. The real linker
    # must resolve branches and replace offsets with window_base + offset.
    names = [*entries, *private]
    missing = set(names) - functions.keys()
    if not entries or missing or len(names) != len(set(names)):
        raise SystemExit(f'{name}: missing {sorted(missing)}, duplicate or empty entries')
    raw = bytearray(4 * len(entries))
    for i, symbol in enumerate(names):
        if i < len(entries):
            struct.pack_into('<I', raw, 4*i, len(raw))
        raw.extend(functions[symbol])
        raw.extend(bytes(-len(raw) % 4))
    raw = bytes(raw)
    packed = lz4blk.compress(raw)
    header = struct.pack('<HHIII', 1, len(entries), len(raw), len(packed), zlib.crc32(raw))
    restored = lz4blk.decompress(packed)
    assert restored == raw
    for i, symbol in enumerate(entries):
        offset, = struct.unpack_from('<I', restored, 4*i)
        assert restored[offset:offset + len(functions[symbol])] == functions[symbol]
    code = sum(len(functions[s]) for s in names)
    flash = len(header) + len(packed) + (-len(packed) % 4)
    print(f'{name:20s} {len(entries):4d} {code:7d} {flash:7d} {code-flash:+7d} {len(raw):7d}')
    return code - flash, len(raw)


def art_banks(entries, limit):
    """Alternative partition: one draw entry per instrument, primitives resident."""
    banks = []
    for symbol in sorted(entries, key=lambda s: -len(functions[s])):
        size = 4 + ((len(functions[symbol]) + 3) & ~3)
        if size > limit:
            raise SystemExit(f'{symbol} exceeds the {limit} byte window')
        for bank in banks:
            if bank[0] + size <= limit:
                break
        else:
            bank = [0, []]
            banks.append(bank)
        bank[0] += size
        bank[1].append(symbol)
    savings, window = 0, 0
    for i, (_, names) in enumerate(banks):
        delta, ram = measure(f'art bank {i}', names)
        savings += delta
        window = max(window, ram)
        print('  ', ', '.join(names))
    print(f'Art banks only: {savings} B saved before loader; shared window {window} B')


print('Module               APIs     XIP   Flash   Saved     RAM')
if sys.argv[1:]:
    measure('custom', sys.argv[1:])
else:
    measure('layers', ['layview_button', 'layview_hold', 'layview_key', 'layview_volume',
                       'draw_layview'], ['lv_key_up', 'lv_toast'])
    measure('graphics', sorted(s for s in functions if s.startswith('g_')),
            ['bed_dot', 'fill_poly', 'hspan', 'line_scan', 'line_seg'])
    art = sorted(s for s in functions if s.endswith('_draw'))
    measure('instrument art', art)
    measure('import', ['work_legacy', 'work_load'], ['h1_state_load', 'h1_loop_load', 'eng_loop_load'])
    print('Alternative to monolithic instrument art, 16 KiB limit:')
    art_banks(art, 16384)
