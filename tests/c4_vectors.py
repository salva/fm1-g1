"""Independent C4 wire vectors; no imports from the implementations."""
import struct
import zlib

LZ = [(b'\0abc', b'\0\0abc'), (b'abababab', b'\x04ab\x01\x30'),
      (b'x'*19, b'\x02x\x00\xf0')]
INVALID = [(b'\x01\0\0', 3), (b'\x80a', 1), (b'\0ab', 1), (b'\x02x\0', 4)]
payload = b'abababab'
GFX = bytearray(struct.pack('<8sIIIQIIII', b'G1FSGFX2', 1, 52, 0,
                           (5 << 60) | 1, 44, 5, 8, zlib.crc32(payload)))
GFX += LZ[1][1]+bytes(3)
struct.pack_into('<I', GFX, 16, zlib.crc32(GFX[:16]+GFX[20:]))
SECTOR = bytearray([255]*256)
struct.pack_into('<8sQI4xI', SECTOR, 0, b'G1FSGFP2', 1, 0, 0x71)
struct.pack_into('<I', SECTOR, 20, zlib.crc32(SECTOR, 0x32504647))
if __name__ == '__main__':
    print(GFX.hex(), SECTOR[:28].hex())
