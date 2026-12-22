#!/usr/bin/env python3
"""Check a device package's SYS2 files with the actual C loader and host reader."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from g1fs_system import FILES, unpack
from sounds import ENGINES, stock_files


def main(out):
    system = (out / 'system.g1fs').read_bytes()
    files = unpack(system)
    executable = (out / 'executable.bin').read_bytes()
    image = executable + system
    image += b'\xff' * (-len(image) % 4)
    names = list(files)
    fixture = ''
    if (out/'sounds.g1fs').exists():
        sounds = (out/'sounds.g1fs').read_bytes()
        image += sounds
        assert names == ['transport', 'buttons', 'policy']
        stock, _ = stock_files(sounds)
        for i, owner in enumerate(ENGINES):
            data = stock[owner]
            assert data not in system and sounds.count(data) == 1
            fixture += f'static const uint8_t art{i}[] = {{' + ','.join(map(str, data)) + '};\n'
        fixture += ('const uint8_t *sound_art_file(unsigned i) { static const uint8_t *a[] = {'
                    + ','.join(f'art{i}' for i in range(len(ENGINES))) + '}; return a[i]; }\n')
        names += ENGINES
    assert (out / 'g1.bin').read_bytes() == image + b'\xff' * (-len(image) % 4)
    for name in files:
        assert files[name] == (out / 'forth-raw' / (name + '.bin')).read_bytes()
        assert files[name] not in executable
    config = out.parents[1] / 'core/system_files.h'
    with tempfile.TemporaryDirectory(dir=root / 'build') as folder:
        src = Path(folder) / 'fixture.c'
        src.write_text('#include <stdint.h>\n#include "system_files.h"\n'
                       'const uint8_t _g1_system[] = {' + ','.join(map(str, system)) + '};\n'
                       + fixture + '#include "g1fs_system.c"\n')
        exe = Path(folder) / 'verify'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-I', root / 'tests',
                        '-I', config.parent, '-include', config, src, root/'core/artmemory.c', '-o', exe], check=True)
        subprocess.run([exe, *[out / 'forth-raw' / (name + '.bin') for name in names]], check=True)
        if fixture:
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-include', config,
                            '-DG1_LIBRARY', '-DG1_FORTH', '-DSOUND_TEST', '-ffunction-sections',
                            '-Wl,--gc-sections', root/'tests/sound_session.c', root/'core/artforth.c',
                            '-o', exe], check=True)
            subprocess.run([exe], check=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
