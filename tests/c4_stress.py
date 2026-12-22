"""Verify the C4 MTP wire against a decoded replay, including journal data."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from c4_image import root, read


def check_wire(wire, expected):
    seen = {0: ''}
    result = {}
    pos = 0
    while pos < len(wire):
        handle, = struct.unpack_from('<I', wire, pos)
        assert handle not in seen
        pos += 4
        fmt, = struct.unpack_from('<H', wire, pos+4)
        size, = struct.unpack_from('<I', wire, pos+8)
        parent, = struct.unpack_from('<I', wire, pos+38)
        pos += 52
        end = pos+1+2*wire[pos]
        name = wire[pos+1:end-2].decode('utf-16le')
        assert wire[end-2:end+3] == bytes(5)
        pos = end+3
        path = (seen[parent]+'/'+name).lstrip('/')
        assert path in expected and path not in result, path
        if fmt == 0x3001:
            assert not size
            seen[handle] = path
            data = None
        else:
            assert fmt == 0x3000
            data = wire[pos:pos+size]
            pos += size
        assert data == expected[path], path
        result[path] = data
    assert result.keys() == expected.keys(), result.keys() ^ expected.keys()
    print(len(result), 'MTP objects checked; exact names, parents, sizes and bytes')


def run(build, job):
    binary = (build/'g1.bin').read_bytes()
    assert binary.endswith(b'G1CAT001')
    first, volume, paths, _ = read((job/'emulated.bin').read_bytes())
    with tempfile.TemporaryDirectory(dir=root/'build') as temp:
        for test in ('mtp_roundtrip','c4_nor'):
            exe = Path(temp)/test
            subprocess.run(['cc','-std=c11','-O2','-DG1_CATALOGUE','-DG1_EXTENTS',
                            root/f'tests/{test}.c','-o',exe],check=True)
            raw = subprocess.check_output([exe,(job/'emulated.bin').resolve(),str(first)],
                                          input=volume,cwd=temp)
            if test == 'mtp_roundtrip':
                check_wire(raw, paths)
            else:
                print(raw.decode(), end='')
                post = subprocess.check_output([Path(temp)/'mtp_roundtrip', Path(temp)/'post-gc.bin',
                                                str(first)],input=volume)
                check_wire(post, paths)


if __name__ == '__main__':
    run(*map(Path, sys.argv[1:]))
