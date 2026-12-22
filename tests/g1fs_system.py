#!/usr/bin/env python3
"""Check a device package's SYS1 files with the actual C loader and host reader."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from g1fs_system import FILES, unpack


def main(out):
    system = (out / 'system.g1fs').read_bytes()
    files = unpack(system)
    executable = (out / 'executable.bin').read_bytes()
    image = executable + system
    assert (out / 'g1.bin').read_bytes() == image + b'\xff' * (-len(image) % 4)
    for name in FILES:
        assert files[name] == (out / 'forth-raw' / (name + '.bin')).read_bytes()
        assert files[name] not in executable
    config = out.parents[1] / 'core/system_files.h'
    with tempfile.TemporaryDirectory(dir=root / 'build') as folder:
        src = Path(folder) / 'fixture.c'
        src.write_text('#include <stdint.h>\n#include "system_files.h"\n'
                       'const uint8_t _g1_system[] = {' + ','.join(map(str, system)) + '};\n'
                       '#include "g1fs_system.c"\n')
        exe = Path(folder) / 'verify'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-I', root / 'tests',
                        '-I', config.parent, src, '-o', exe], check=True)
        subprocess.run([exe, *[out / 'forth-raw' / (name + '.bin') for name in FILES]], check=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
