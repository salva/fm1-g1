"""Repack the actual build, then read every file through the C pointer API."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
from gfx1 import corpus, pack
from sounds import packed_name

MASK = (1 << 60) - 1
COMPRESSED, EXEC, CONTIG = (1 << 60, 1 << 61, 1 << 62)
ENTRY = struct.Struct('<QIIII')


def seal(buf):
    struct.pack_into('<I', buf, 16, zlib.crc32(buf[:16] + buf[20:]))
    return buf


def check(exe, files):
    image = pack(files)
    expected = {packed_name(k): v for k, v in files.items()}
    assert len(expected) == len(files)
    reply = subprocess.check_output([exe], input=image)
    pos = 0
    for identity, (data, execute) in sorted(expected.items()):
        word, size = struct.unpack_from('<QI', reply, pos)
        pos += 12
        assert word & MASK == identity and word & CONTIG and bool(word & EXEC) == execute
        assert size == len(data) and reply[pos:pos+size] == data
        pos += size
    assert pos == len(reply)
    return image


def mutations(exe):
    files = {'a': (b'abc', False), 'b': (b'Z'*99, False),
             'c': (b'module', True), 'd': (b'Y'*99, True)}
    image = check(exe, files)
    entries = [ENTRY.unpack_from(image, 20 + i*24) for i in range(4)]
    assert [row[0] >> 60 for row in entries] == [4, 5, 6, 7]

    def reject(buf):
        rc = subprocess.run([exe], input=buf, stdout=subprocess.PIPE)
        assert rc.returncode > 0 and not rc.stdout, (rc.returncode, len(rc.stdout))

    reject(image[:-1])
    reject(image + b'\0')
    suffix = image.index(b'DRW1')
    for offset, fmt, value in [
            (suffix, 'I', 0), (suffix+4, 'Q', packed_name('a')),
            (suffix+12, 'Q', packed_name('Projects')),
            (suffix+172, 'B', 1), (suffix+176, 'B', 5),
            (suffix+193, 'B', 0), (suffix+196, 'B', 22)]:
        buf = bytearray(image)
        struct.pack_into('<'+fmt, buf, offset, value)
        reject(seal(buf))
    reject(pack(files, drawers=False))
    for offset, fmt, value in [
            (8, 'I', 0xffffffff), (12, 'I', 0xffffffff),
            (20, 'Q', CONTIG | packed_name('work.g1')),
            (20, 'Q', CONTIG | 1 | (1 << 12)),  # interior padding
            (20, 'Q', CONTIG | (1 << 63) | 1), (20, 'Q', 1),
            (44, 'Q', CONTIG | COMPRESSED | 1),  # duplicate, different flags
            (28, 'I', 0xfffffffc), (32, 'I', 0xffffffff),
            (52, 'I', entries[0][1]), (56, 'I', 1),
            (60, 'I', 98), (64, 'I', 1), (entries[0][1]+3, 'B', 1),
            (entries[1][1], 'B', 0x7f), (entries[3][1]+1, 'B', 1)]:
        buf = bytearray(image)
        struct.pack_into('<'+fmt, buf, offset, value)
        reject(seal(buf))
    buf = bytearray(image)
    buf[16] ^= 1
    reject(buf)


def measure(build):
    with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='gfx1-') as tmp:
        exe = Path(tmp)/'extent'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2',
                        ROOT/'tests/extent.c', '-o', exe], check=True)
        mutations(exe)
        files = corpus(build)
        image = check(exe, files)
    proxy = (build/'executable.bin').stat().st_size
    binary = (build/'g1.bin').read_bytes()
    base = len(binary)
    detached = binary.endswith(b'G1KERN01')
    if detached:
        assert base == proxy+8
        start = (0x4120 + base + 1102 + 31) & ~31
        size = start + len(image) - 0x4120 - 1102
    else:
        size = base if (build/'extents.g1fs').exists() else proxy + len(image)
    first = (0x4120 + size + 1102 + 4095) >> 12
    sectors = 0xe0 - first + 0xff - 0xe5
    print(f'{len(files)} files verified, {sum(len(b) for b, _ in files.values())} logical B, '
          f'{len(image)} B including directory and padding')
    label = 'Linked executable' if (build/'extents.g1fs').exists() else 'Executable proxy'
    print(f'{label} {proxy} B, app {base} B, with GFX1 and alignment {size} B; '
          f'first 0x{first:x}, {sectors} writable sectors; '
          f'{size - 428688:+} B vs 0x6d budget.')


if __name__ == '__main__':
    measure(Path(sys.argv[1]).resolve())
