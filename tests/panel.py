"""Verify the RGB565 panel after palette switches, animation and UI overlays.

Pass a host binary and output directory to capture the same scenes for comparison
with a pre-migration binary (which lacks the `expect panel` command).
"""
import subprocess
import sys
from pathlib import Path

instruments = 'cozy orbit koi haunt tide pip bonk urchin twang lava knot ink bard turbo tilt plunk'.split()
capture = len(sys.argv) == 3
binary = Path(sys.argv[1]) if capture else Path('app/build/host/g1_host')
out = Path(sys.argv[2]) if capture else binary.parent / 'panel'
out.mkdir(parents=True, exist_ok=True)
script = out / 'frames.txt'
commands = ['wait 2200']
for i, name in enumerate(instruments):
    if i:
        commands += ['turn PRESET 1', 'wait 64']
        if not capture:
            commands.append('expect panel')
    commands += ['wait 1300', 'key 9 down', 'wait 250',
                 f'shot {name}.png' if capture else 'expect panel',
                 'key 9 up', 'wait 150']
for page in ('FX', 'SEQ', 'HOME'):
    commands += [f'tap {page}', 'wait 240',
                 f'shot {page}.png' if capture else 'expect panel']
script.write_text('\n'.join(commands) + '\n')
subprocess.run([binary, script, out], check=True)
