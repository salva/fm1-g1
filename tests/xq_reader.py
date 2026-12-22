"""Verify the staged C decoder against the encoder's independently decoded cuts."""
import ctypes as c
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np


def check(core, root, tmp):
    so = tmp / 'reader.so'
    subprocess.run(['cc', '-O2', '-shared', '-fPIC', '-I', core,
                    *(core / f'{name}.c' for name in ('smp', 'smp_data', 'plunk_data')),
                    '-o', so], check=True)
    lib = c.CDLL(str(so))
    zones = c.addressof(c.c_char.in_dll(lib, 'smp_zones'))
    bank = np.fromfile(root / 'mixed.f32', 'f4')
    offset = 0
    for i, z in enumerate(json.loads((root / 'mixed.json').read_text())):
        n, loop = z['samples'], z['loop']
        ref = bank[offset:offset+n]
        offset += (n+3)//4*4
        if loop < n:
            ref = np.r_[ref, ref[loop:], ref[loop:]]
        # Two samples of interpolation history precede the first output at 1x.
        out = np.empty(len(ref)+2, 'f4')
        reader = c.create_string_buffer(28)
        for start in range(0, len(out), 32):
            block = out[start:start+32]
            lib.smp_read(c.c_void_p(zones+36*i), reader, 65536, c.c_float(1),
                         c.c_void_p(block.ctypes.data), len(block), 0)
        np.testing.assert_allclose(out[2:], ref, rtol=3e-7, atol=1e-8, err_msg=f'zone {i}')
        # Compare batched traversal to the same phase sampled from the 1x path.
        for stride in (3, 4):
            expected = out[stride-1::stride]
            fast = np.empty_like(expected)
            reader = c.create_string_buffer(28)
            for start in range(0, len(fast), 32):
                block = fast[start:start+32]
                lib.smp_read(c.c_void_p(zones+36*i), reader, stride*65536, c.c_float(1),
                             c.c_void_p(block.ctypes.data), len(block), 0)
            np.testing.assert_array_equal(fast, expected)
    assert offset == len(bank)
    print('XQ reader: all zones and loop wraps match')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir='build') as folder:
        check(Path(sys.argv[1]), Path(sys.argv[2]), Path(folder))
