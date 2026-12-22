#!/usr/bin/env python3
"""Inspect G1FS SYS1/SYS2 or extract raw programs from the PI32v2 layout pass."""
import argparse
from pathlib import Path
import re
import subprocess
from compile_art import MODULES


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, help='system.g1fs or layout ELF')
    parser.add_argument('--export', type=Path, help='one binary per program, including resolved target offsets')
    args = parser.parse_args()
    if args.image.suffix == '.g1fs':
        from g1fs_system import unpack
        system = args.image.read_bytes()
        programs = unpack(system)
        print(f'G1FS system: {len(system)} B including directory')
    else:
        programs = extract(args.image)
    if args.export:
        args.export.mkdir(parents=True, exist_ok=True)
    for name, code in sorted(programs.items()):
        print(f'{name:12} {len(code):5} B')
        if args.export:
            (args.export / (name + '.bin')).write_bytes(code)
    print(f'{len(programs)} programs; {sum(map(len, programs.values()))} bytes uncompressed')


def extract(elf):
    names = {m + '_draw.code': m for m in MODULES}
    names.update({'draw_seq_mark.code': 'transport', 'h1_button_leds.code': 'buttons'})
    names['policy_eval.code'] = 'policy'
    sections = subprocess.check_output(['readelf', '-SW', elf], text=True)
    text = re.search(r'\[\s*(\d+)\]\s+\.text\s+PROGBITS\s+(\w+)\s+(\w+)\s+(\w+)', sections)
    if not text:
        raise ValueError('no XIP .text section')
    start, offset, length = (int(field, 16) for field in text.groups()[1:])
    if start != 0x02000120:
        raise ValueError('expected the FM-1 XIP address')
    image = elf.read_bytes()
    programs = {}
    for line in subprocess.check_output(['readelf', '-sW', elf], text=True).splitlines():
        fields = line.split()
        if len(fields) != 8 or fields[7] not in names:
            continue
        name = names[fields[7]]
        address, size = int(fields[1], 16), int(fields[2])
        if (fields[6] != text[1] or name in programs or size <= 0 or
                not start <= address < address + size <= start + length):
            raise ValueError(f'{name}: expected one program in XIP flash')
        pos = offset + address - start
        programs[name] = image[pos:pos + size]
        if len(programs[name]) != size:
            raise ValueError('truncated image')
    missing = set(names.values()) - programs.keys()
    if missing:
        raise ValueError(f'missing programs: {sorted(missing)}')
    return programs


if __name__ == '__main__':
    main()
