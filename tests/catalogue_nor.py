"""Replay catalogue mutations on a copy of the populated K4 migration."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'base/tools'))
import fm1pkg_make as pkg

flash = Path(sys.argv[1]).read_bytes()
build = Path(sys.argv[2])
assert len(flash) == 1048576
app = bytearray(flash[0x4000:0x93000])
pkg.sfc(app, 0, len(app), 0, pkg.KEY)
size, = struct.unpack_from('<I', app, 40)
end = 0x120 + size
assert app[0x120:end] == (build/'g1.bin').read_bytes() and app[end-8:end] == b'G1KERN01'
start = (end + 1102 + 31) & ~31
length, = struct.unpack_from('<I', app, start+12)
volume = app[start:start+length]
assert volume == (build/'extents.g1fs').read_bytes()
assert (0x4000 + start + length + 4095)//4096 == 0x71
with tempfile.TemporaryDirectory(dir=root/'build') as temp:
    exe = Path(temp)/'catalogue'
    subprocess.run(['cc', '-std=c11', '-O3', Path(__file__).with_suffix('.c'), '-o', exe], check=True)
    subprocess.run([exe], input=flash+volume, check=True)
