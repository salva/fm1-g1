"""Replay a Companion job through the actual migration loader on simulated NOR."""
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile
from hashlib import sha256

root = Path(__file__).resolve().parents[1]
job = Path(sys.argv[1])
tests = root/'base/bsp/tests'
model = (tests/'ldr_bounds_test.c').read_text()
prefix, _ = model.split('#include "../loader/ldr_core.c"', 1)
with tempfile.TemporaryDirectory(dir=root/'build') as temp:
    exe = Path(temp)/'migration'
    subprocess.run(['cc', '-O2', '-std=c11', '-I', tests, '-I', tests.parent/'chip', '-I', root/'app',
                    '-x', 'c', '-', '-o', exe], check=True, text=True,
                   input=prefix+'#include "../loader/ldr_core.c"\n'+Path(__file__).with_suffix('.c').read_text())
    with zipfile.ZipFile(job/'before.zip') as archive:
        name, = [n for n in archive.namelist() if n.endswith('.bin')]
        if archive.getinfo(name).file_size != 1048576:
            raise ValueError('not a complete FM-1 dump')
        before = archive.read(name)
    envelope = (job/'migration.g1job').read_bytes()
    raw = envelope[36:]
    if envelope[:4] not in (b'G1J4', b'G1Q4') or sha256(raw).digest() != envelope[4:36]:
        raise ValueError('invalid Companion job')
    logical = b''.join(raw[i:i+47] for i in range(0, 960, 48)) + raw[960:]
    result = subprocess.check_output([exe], input=before+logical)
    if len(result) != 1048576:
        raise ValueError('incomplete NOR output')
    (job/'emulated.bin').write_bytes(result)
