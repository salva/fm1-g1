"""Offline GFX2 wire checks against the frozen K4 compiler intermediates."""
import hashlib
from pathlib import Path
import struct
import sys
import unittest
import zlib

import c4_vectors as vectors

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
import catalogue
import gfx1
import kernel_seed
import sounds


class CataloguePack(unittest.TestCase):
    def test_wire(self):
        for raw, coded in [*vectors.LZ, (b'', b'')]:
            self.assertEqual(catalogue.compress(raw), coded)
            self.assertEqual(catalogue.decompress(coded, len(raw)), raw)
            for bad in [coded+b'\0', *(coded[:i] for i in range(len(coded)))]:
                with self.assertRaises(ValueError):
                    catalogue.decompress(bad, len(raw))
        for coded, size in [*vectors.INVALID, (b'\x02x\0\xf0', 18), (b'', -1)]:
            with self.assertRaises(ValueError):
                catalogue.decompress(coded, size)
        self.assertEqual(catalogue.pack({'a': (vectors.payload, False)}), vectors.GFX)

    def test_window(self):
        literals = b'\0abcdefgh' * 256
        self.assertEqual(catalogue.decompress(literals+b'\1\xff\x07', 2051),
                         b'abcdefgh'*256+b'abc')
        with self.assertRaises(ValueError):
            catalogue.decompress(literals+b'\2x\0\x08', 2052)
        for gap in (2048, 2049):
            raw = b'abc' + bytes(gap-3) + b'abc'
            coded = catalogue.compress(raw)
            self.assertEqual(catalogue.decompress(coded, len(raw)), raw)
            self.assertEqual(coded.endswith(b'\xff\x07'), gap == 2048)

    def test_keys(self):
        item = (b'x', False)
        self.assertEqual(catalogue.pack({'35.bi': item})[:8], b'G1FSGFX2')
        with self.assertRaises(ValueError):
            gfx1.pack({'35.bi': item})
        for files in [{}, {'catlog.g2': item}, {'work.g1': item}, {'a': (b'', False)},
                      {str(i): item for i in range(65)}]:
            with self.assertRaises(ValueError):
                catalogue.pack(files)

    def test_reference(self):
        build = ROOT/'build/kernel-ref-9d5952a'
        files = gfx1.corpus(build)
        volume = catalogue.pack(files)
        self.assertEqual(hashlib.sha256(volume).hexdigest(),
                         '960b68e2aac1404987c2e2e16db65ca07557c23f4639f09937a22379863339fd')
        magic, count, size, crc = struct.unpack_from('<8sIII', volume)
        self.assertEqual((magic, count, size), (b'G1FSGFX2', 59, len(volume)))
        self.assertEqual(crc, zlib.crc32(volume[:16]+volume[20:]))
        at = 20 + 24*count
        for i, name in enumerate(sorted(files, key=sounds.packed_name)):
            logical, executable = files[name]
            key, off, stored, length, crc = struct.unpack_from('<QIIII', volume, 20+24*i)
            compressed = stored < length
            flags = 4 | (2 if executable else 0) | compressed
            self.assertEqual(key, flags << 60 | sounds.packed_name(name))
            self.assertEqual((off, length, crc), (at, len(logical), zlib.crc32(logical)))
            if name in ('mixed.sm', 'drums.sm', 'buttons.bc', 'transprt.bc', 'policy.bc'):
                self.assertFalse(compressed)
            data = volume[off:off+stored]
            self.assertEqual(catalogue.decompress(data, length) if compressed else data, logical)
            at = (off+stored+3) & ~3
            self.assertEqual(volume[off+stored:at], bytes(-stored % 4))
        self.assertEqual(at, len(volume))
        exe = (build/'executable.bin').read_bytes()
        image = exe + b'G1CAT001'
        end, off, stop = kernel_seed.layout(image, volume)
        self.assertEqual(off, (end+31) & ~31)
        self.assertTrue(0x4f000 < stop <= 0x71000)
        for bad, seed in [(exe+b'G1KERN01', volume), (image, gfx1.pack(files)),
                          (image, volume[:32]), (b'x'+image, volume)]:
            with self.assertRaises(ValueError):
                kernel_seed.layout(bad, seed)


if __name__ == '__main__':
    unittest.main()
