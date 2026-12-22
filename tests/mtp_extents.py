"""Run with the matched Moon app/build directory used by tests/gfx1.py."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
from gfx1 import corpus, pack
import sounds


def check(exe, files):
    wire = subprocess.check_output([exe], input=pack(files))
    remaining = dict(files)
    owners = [*sounds.ENGINES, 'moon']
    folders = {'Projects', 'System', 'Samples', 'Sounds'}
    folders.update('Sounds/'+o.upper() for o in owners)
    journal = {sounds.default_name(k): 'System' if k in (33, 34) else 'Projects'
               for k in range(64)}
    paths = {0: ''}
    pos = 0
    while pos < len(wire):
        handle, = struct.unpack_from('<I', wire, pos)
        pos += 4
        fmt, = struct.unpack_from('<H', wire, pos+4)
        size, = struct.unpack_from('<I', wire, pos+8)
        parent, = struct.unpack_from('<I', wire, pos+38)
        directory = paths[parent]
        pos += 52
        end = pos + 1 + 2*wire[pos]
        name = wire[pos+1:end-2].decode('utf-16le')
        assert wire[end-2:end+3] == bytes(5)  # terminator, dates and keywords
        pos = end + 3
        if fmt == 0x3001:
            paths[handle] = f'{directory}/{name}' if directory else name
            folders.remove(paths[handle])
            continue
        if name in journal:
            assert directory == journal.pop(name), name
            continue
        owner = name.partition('.')[0]
        expected = 'System'
        if owner in owners:
            expected = 'Sounds/'+owner.upper()
        elif name in ('mixed.sm', 'drums.sm'):
            expected = 'Samples'
        assert directory == expected, name
        logical, _ = remaining.pop(name)
        assert size == len(logical) and wire[pos:pos+size] == logical, name
        pos += size
    assert not folders and not journal and not remaining and pos == len(wire)
    print(f'MTP: {len(files)} immutable and 64 journal files under 21 folders')


if __name__ == '__main__':
    files = corpus(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'mtp_extents'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-DG1_EXTENTS',
                        ROOT/'tests/mtp_roundtrip.c', '-o', exe], check=True)
        check(exe, files)
        # Full directory; long compressed streams crossing tokens and packets.
        check(exe, {**files, **{f'test{i}': ((bytes(range(128)) + b'x'*128)*120, False)
                                for i in range(64-len(files))}})
