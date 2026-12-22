"""Rebuild a private copy of a published kernel stage with LCD completion timestamps.

python3 tests/frame_probe.py build/freertos-... build/NEW
Use the resulting directory as BUILD and its job/ as JOB in kernel_bench.
"""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
stage, output = (Path(arg).resolve() for arg in sys.argv[1:3])
reference = stage/'app/build'
template, = reference.glob('*.g1update')
magic = template.read_bytes()[:4]
assert magic in (b'G1K4', b'G1C4')
output.mkdir()
work = output/'probe'
shutil.copytree(stage, work, ignore=shutil.ignore_patterns('build', '__pycache__'))
build = work/'app/build'
build.mkdir()
shutil.copytree(reference/'forth-raw', build/'forth-raw')
shutil.copytree(reference/'sounds', build/'sounds')
shutil.copyfile(reference/'system.g1fs', build/'system.g1fs')
app = work/'app/app.c'
src = app.read_text()
anchor = '    pf.frames++;'
assert src.count(anchor) == 1
app.write_text(src.replace(anchor, '''    /* Only the offline instrumented stage. */
    static volatile uint32_t lcd_ticks[128], lcd_count;
    lcd_ticks[lcd_count++ & 127] = plat_ticks24();
''' + anchor))
subprocess.run([sys.executable, work/'base/tools/build.py', work/'app', '--release', '0.2.0'],
               check=True, cwd=root)
for name in ('g1.bin', 'g1.elf', 'extents.g1fs'):
    shutil.copyfile(build/name, output/name)
assert (output/'extents.g1fs').read_bytes() == (reference/'extents.g1fs').read_bytes()
package, = build.glob('*.fwsc')
data = package.read_bytes()
target = output/'probe.g1update'
target.write_bytes(magic + hashlib.sha256(magic+data).digest() + data)
companion = root.parent/'g1-companion'
job = output/'job'
subprocess.run([companion/'g1-companion', 'plan', target,
                companion/'backups/init-20261222-221420/after.zip', job, *sys.argv[3:]],check=True)
assert (job/'migration.g1job').read_bytes()[:4] == b'G1Q4'
subprocess.run([sys.executable, root/'tests/migrate_loader.py', job],check=True)
