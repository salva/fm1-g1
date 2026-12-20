#!/usr/bin/env python3
"""Estimate per-function overlay savings on the actual linked XIP text (not a relocator)."""
from pathlib import Path
import subprocess
import sys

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
wanted = set(sys.argv[1:] or ['fs_mount', 'work_legacy', 'work_load', 'fs_publish', 'h1_state_load', 'eng_loop_load'])
total = window = 0
for line in symbols.splitlines():
    fields = line.split()
    if len(fields) != 8 or fields[3] != 'FUNC' or fields[-1] not in wanted:
        continue
    start, size = int(fields[1], 16) - base, int(fields[2])
    if start < 0 or start + size > len(text):
        continue
    wanted.remove(fields[-1])
    raw = text[start:start + size]
    packed = lz4blk.compress(raw)
    assert lz4blk.decompress(packed) == raw
    total += size - len(packed)
    window = max(window, size)
    print(f'{fields[-1]:24s} {size:5d} -> {len(packed):5d}')
if wanted:
    raise SystemExit(f'Not in XIP text: {sorted(wanted)}')
print(f'Gross savings: {total} B; minimum shared window: {window} B before alignment')
