"""Replace only the staged bank with adaptive_xq.py's offline payload."""
import json
import re


def stage(core, root):
    header = core / 'internal.h'
    header.write_text('#define G1_XQ 1\n' + header.read_text())
    source = core / 'smp_data.c'
    text = source.read_text()
    data = (root / 'mixed.adpcm').read_bytes()
    index = json.loads((root / 'mixed.json').read_text())
    rows = text.split('const SmpZone smp_zones')[1].split('};')[0]
    zones = re.findall(r'    \{([^{}]+)\}', rows)
    if len(index) != len(zones):
        raise ValueError('incomplete XQ bank')
    out = ['#include "smp.h"', 'const SmpZone smp_zones[] = {']
    pos = 0
    for i, (row, entry) in enumerate(zip(zones, index)):
        fields = row.split(', ')
        n, loop = map(int, fields[1:3])
        bits = entry['bits']
        if (entry['zone'], entry['offset'], entry['samples'], entry['loop']) != (i, pos, n, loop) or bits not in (4, 5):
            raise ValueError(f'bad zone {i}')
        align = 32 if bits == 5 else 8
        restart = 0
        for count in (loop, n-loop):
            if count:
                restart = pos-entry['offset']
                if data[pos+2] > 88:
                    raise ValueError('invalid step')
                pos += 4 + (count-1+align-1)//align*align*bits//8
        if pos != entry['offset']+entry['size']:
            raise ValueError('invalid block length')
        # Convert the predecoded normalized float cut back to the reader's units.
        import numpy as np
        scale = max(abs(np.fromfile(root / f'{i:02}-ref.f32', dtype='f4')))/32000.
        fields[0] = str(entry['offset'])
        out.append('    {' + ', '.join(fields) + f', {scale:.10e}f, {restart}, {bits}' + '},')
    if len(data) != pos:
        raise ValueError('invalid payload')
    out += ['};', text[text.index('const SmpBank'):text.index('const uint8_t smp_data')],
            'const uint8_t smp_data[] = {']
    out.extend(','.join(map(str, data[i:i+32]))+',' for i in range(0, pos, 32))
    out.append('0};')  # one lookahead byte for the final packed code
    # High transpositions can require several dependent steps per voice per
    # output frame. Precompute the 4-bit magnitudes using PLUNK's IMA steps.
    steps = (core / 'plunk_data.c').read_text().split('plunk_steps[89]')[1].split('{')[1].split('}')[0]
    sizes = list(map(int, re.findall(r'\d+', steps)))
    assert len(sizes) == 89
    out.append('const int32_t xq_transition[89][16] = {')
    for step, s in enumerate(sizes):
        codes = []
        for m in range(16):
            delta = (s >> 3) + sum(s >> (2-j) for j in range(3) if m & (1 << j))
            next_step = max(0, min(88, step + (2*(m % 4)+2 if m & 4 else -1)))
            codes.append(str((-delta if m & 8 else delta)*256 + next_step))
        out.append('{' + ','.join(codes) + '},')
    out.append('};')
    source.write_text('\n'.join(out)+'\n')
