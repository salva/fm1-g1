"""Offline tail-to-tail migration. No USB, no map-4-to-tail installation."""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
from zlib import crc32

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools'))
from sounds import pkg

stage = root/'build/freertos-forth-sounds-dynamic-tail-test'
build = stage/'app/build'
tests = stage/'base/bsp/tests'
out = stage/'nor'
out.mkdir(exist_ok=True)
envelope, = build.glob('*.simulation')
data = envelope.read_bytes()
raw = data[36:]
assert data[:4] == b'TEST' and sha256(raw).digest() == data[4:36]
loader = raw[1044+pkg.FLASH_SIZE:]
assert loader == (build/'loader/ota.bin').read_bytes() and len(loader) <= 0x4d00
first = (0x4120+(build/'g1.bin').stat().st_size+1102+4095)//4096
# Use a known, compacted GFP1 fixture. No live pages may be dropped by
# reserving the tail. Place one live sector in the former staging gap.
before = bytearray(Path(sys.argv[1]).read_bytes())
assert len(before) == 1 << 20 and before[0xfa000:0xff000] == b'\xff'*0x5000
assert before[0xe0000:0xe5000] == b'\xff'*0x5000
before[0xff000:] = bytes(range(256))*16  # nonblank factory sentinel
target = bytearray(before)
target[0x4000:first*4096] = raw[1044+0x4000:1044+first*4096]
sector = target[first*4096:(first+1)*4096]
assert sector[:8] == b'G1FSGFP1' and sector[256:260] == b'G1PG'
target[first*4096:(first+1)*4096] = b'\xff'*4096
struct.pack_into('<II', sector, 20, 0, 0xe2)
struct.pack_into('<I', sector, 20, crc32(sector[:256], 0x31504647))
target[0xe2000:0xe3000] = sector
struct.pack_into('<4sI16s256I', target, 0xfa000, b'G1M4', 1, b'G4'+sha256(before+target).digest()[:14],
                 *(crc32(before[i:i+4096]) for i in range(0,len(before),4096)))
job = pkg.ufw(target, loader, 'FM-1_471000200')
logical = b''.join(job[i:i+47] for i in range(0,960,48))+job[960:]
prefix = (tests/'ldr_bounds_test.c').read_text().split('#include "../loader/ldr_core.c"',1)[0]
prefix = prefix.replace('0xE0000u','0xFA000u').replace('0xE4000u','0xFE000u').replace('0xE5000u','0xFF000u')
source = prefix+'#include "../loader/ldr_core.c"\n'+(root/'tests/migrate_loader.c').read_text()
subprocess.run(['cc','-O2','-std=c11','-I',tests,'-I',tests.parent/'chip','-I',tests.parent/'loader',
                '-x','c','-','-o',out/'test'], input=source, text=True, check=True)
result = subprocess.check_output([out/'test'], input=before+logical)
assert result[0xe2000:0xe3000] == sector and result[0xff000:] == before[0xff000:]
reader = out/'reader.c'
reader.write_text((root/'tools/check_library.c').read_text())
subprocess.run(['cc','-O2','-DG1_DYNAMIC',reader,'-o',out/'reader'],check=True)
def files(image):
    return subprocess.check_output([out/'reader','files',str(first)],input=image)
assert files(before) == files(result)
(out/'flash.bin').write_bytes(result)
print(f'GFP1 verified at 0xe2000; first={first:#x}; factory sentinel intact. SPL dispatch not simulated.')
