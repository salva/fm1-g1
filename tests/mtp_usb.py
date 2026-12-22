"""Exercise the actual staged TIMER5/EP0 code on a private SIE model."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
(root/'build').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=root/'build', prefix='mtp-usb-') as tmp:
    stage = Path(tmp)
    # git apply in a subdirectory of the outer repository can skip the
    # platform patch silently. Give this private BSP its own root.
    subprocess.run(['git', 'init', '-q'], cwd=stage, check=True)
    chip = stage / 'bsp/chip'
    shutil.copytree(root / 'base/bsp/chip', chip)
    subprocess.run(['git', 'apply', '--include=bsp/chip/usb.c', root / 'tools/rtos-platform.patch'],
                   cwd=stage, check=True)
    original = (chip / 'usb.c').read_bytes()
    subprocess.run([sys.executable, root / 'tools/mtp_usb.py', stage], check=True)
    assert (chip / 'mtp_loader.inc').read_bytes() == original
    for iad in (0, 1):
        subprocess.run(['cc', '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-I', chip, f'-DFELUCCA_UAC_IAD={iad}', root / 'tests/mtp_usb.c',
                        '-o', stage / 'usb'], check=True)
        subprocess.run([stage / 'usb'], timeout=5, check=True)
print('MTP staged USB tests passed')
