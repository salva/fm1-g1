"""Exercise the installed app's first boot with H1 ring records, not just its reader."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

START, END = 0xA3000, 0xC8000
host = Path(sys.argv[1] if len(sys.argv) > 1 else 'app/build/host/g1_host').resolve()


def boot(image, checks='expect fs_blocked 0\nexpect loop_size 28\n'):
    with tempfile.TemporaryDirectory(dir=host.parent) as tmp:
        src, dst, script = [Path(tmp) / s for s in ('before', 'after', 'boot.txt')]
        src.write_bytes(image)
        script.write_text('wait 800\n' + checks + f'flash_dump {dst}\n')
        subprocess.run([host, script, tmp], env=dict(os.environ, FM1B_FLASH=str(src)), check=True, stdout=subprocess.DEVNULL)
        result = dst.read_bytes()
        assert result[:START] == image[:START] and result[END:] == image[END:]
        return result


def record(b, off, seq, blob):
    struct.pack_into('<4sIII', b, off, b'H1LR', seq, len(blob), zlib.crc32(blob))
    b[off + 256:off + 256 + len(blob)] = blob


# One layer, two events and one active SONG part. Exercise wrap and a newer torn record.
image = bytearray(b'\xff' * 1048576)
loop = bytes.fromhex('48314c50020002000003000000003d810a017f003d003d800a010000')
song = bytearray(2352)
song[:12] = bytes.fromhex('483153470001000101000100')
song[1036] = 10
song[-36:-30] = bytes.fromhex('010101000100')
record(image, END, 0xffffffff, loop[:6] + b'\0\0' + loop[8:12])
record(image, END + 0x5000, 1, loop + song)
record(image, END + 0xa000, 2, loop)
image[END + 0xa100] ^= 1
image[0xdc400] = 23
converted = boot(image)
assert converted[START:START + 4] == b'G1FS'
assert boot(converted) == converted
# The old copy is independent. A reboot after it disappears must not reimport.
no_legacy = bytearray(converted)
no_legacy[END:0xdc000] = b'\xff' * (0xdc000 - END)
assert boot(no_legacy) == no_legacy
# The largest loop + SONG must survive borrowing the packed frame during
# import and again on the next boot. State loading resets the UI in between.
large = bytearray(b'\xff' * 1048576)
full = loop[:6] + struct.pack('<HHH', 2048, 4096, 0)
full += b''.join(struct.pack('<H', i) + loop[14 + 8*(i%2):20 + 8*(i%2)] for i in range(2048))
assert len(full) == 16396
record(large, END, 1, full + song)
checks = 'expect fs_blocked 0\nexpect loop_size 16396\nexpect panel\n'
migrated = boot(large, checks)
assert boot(migrated, checks) == migrated
# Check that the actual active root contains H1SG, including its arrangement.
chunks = {}
for i in range(START, END, 256):
    page = converted[i:i + 256]
    if page[:4] != b'G1PG':
        continue
    typ, _, n, uid, ordinal, key = struct.unpack_from('<BBHQHH', page, 4)
    if typ == 1:
        chunks.setdefault(uid, bytearray()).extend(page[24:24+n])
    elif typ == 2 and key == 65535 and struct.unpack_from('<Q', page, 40)[0] == 0x1d870000002d23d7:
        root_at = i
        work = bytearray()
        for j in range(page[32]):
            uid, length, _ = struct.unpack_from('<QHB', page, 88 + j*11)
            it = iter(chunks[uid]); raw = bytearray()
            for tag in it:
                count = (tag & 127) + 1
                raw.extend([next(it)] * count if tag & 128 else [next(it) for _ in range(count)])
            assert len(raw) == length
            work.extend(raw)
        assert zlib.crc32(work) == int.from_bytes(page[28:32], 'little')
assert work[:4] == b'G1W1' and work[-2352:-2348] == b'H1SG'
assert work[-36:-30] == song[-36:-30]
for end in (START + 8, START + 256, root_at - 103, root_at + 12):
    interrupted = converted[:end] + image[end:]
    assert boot(interrupted)[START:END] != interrupted[START:END]
foreign = image.copy()
foreign[START + 100] = 42
assert boot(foreign, 'expect fs_blocked 1\nexpect loop_size 28\n') == foreign
foreign = image.copy()
foreign[START:START + 8] = b'G1FSGFP2'
assert boot(foreign, 'expect fs_blocked 1\nexpect loop_size 28\n') == foreign
print('G1FS: migration, SONG, cold reboot, torn import and unknown data OK')
