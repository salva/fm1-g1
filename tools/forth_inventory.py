#!/usr/bin/env python3
"""Verify demand-fetched programs in the linked PI32v2 image; optionally export raw bytecode."""
import argparse
from pathlib import Path
import re
import subprocess
from compile_art import MODULES


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--export', type=Path, help='one binary per program, including resolved target offsets')
    args = parser.parse_args()
    names = {m + '_draw.code': m for m in MODULES}
    names.update({'draw_seq_mark.code': 'transport', 'h1_button_leds.code': 'buttons'})
    sections = subprocess.check_output(['readelf', '-SW', args.elf], text=True)
    text = re.search(r'\[\s*(\d+)\]\s+\.text\s+PROGBITS\s+(\w+)\s+(\w+)\s+(\w+)', sections)
    if not text:
        parser.error('no XIP .text section')
    start, offset, length = (int(field, 16) for field in text.groups()[1:])
    if start != 0x02000120:
        parser.error('expected the FM-1 XIP address')
    image = args.elf.read_bytes()
    programs = {}
    for line in subprocess.check_output(['readelf', '-sW', args.elf], text=True).splitlines():
        fields = line.split()
        if len(fields) != 8 or fields[7] not in names:
            continue
        name = names[fields[7]]
        address, size = int(fields[1], 16), int(fields[2])
        if (fields[6] != text[1] or name in programs or size <= 0 or
                not start <= address < address + size <= start + length):
            parser.error(f'{name}: expected one program in XIP flash')
        pos = offset + address - start
        programs[name] = image[pos:pos + size]
        if len(programs[name]) != size:
            parser.error('truncated image')
    missing = set(names.values()) - programs.keys()
    if missing:
        parser.error(f'missing programs: {sorted(missing)}')
    if args.export:
        args.export.mkdir(parents=True, exist_ok=True)
    for name, code in sorted(programs.items()):
        print(f'{name:12} {len(code):5} B')
        if args.export:
            (args.export / (name + '.bin')).write_bytes(code)
    print(f'{len(programs)} programs; {sum(map(len, programs.values()))} bytes in XIP flash')


if __name__ == '__main__':
    main()
