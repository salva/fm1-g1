"""Replay synthetic project-browser transcripts pinned on e2cf5a3 (RTOS/Forth)."""
import difflib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


CASES = Path(__file__).resolve().with_suffix('')
ROOT = CASES.parents[1]
SUMMARY = re.compile(r'host: \d+ ms simulated, \d+ blits, render \d+\.\d% of real time \(host CPU\)\n')


def compare(name, expected, actual):
    if expected != actual:
        raise AssertionError(''.join(difflib.unified_diff(
            expected.splitlines(True), actual.splitlines(True),
            fromfile=name + '.expected', tofile=name + '.actual')))


def replay(host, name, directory):
    directory.mkdir()
    result = subprocess.run([host, CASES / (name + '.txt'), directory],
                            env=dict(os.environ, G1_SYNC_REPLAY='1'),
                            cwd=directory, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, timeout=30)
    if result.returncode:
        raise SystemExit(f'{name}: host exited {result.returncode}\n{result.stdout}')
    lines = result.stdout.splitlines(True)
    if not lines or not SUMMARY.fullmatch(lines[-1]):
        raise SystemExit(f'{name}: missing final host summary\n{result.stdout}')
    lines.pop()
    expected = (CASES / (name + '.expected')).read_text()
    compare(name, expected, ''.join(lines))
    if name == 'trace':
        # Preserve every observation but reverse LOAD restart and its acknowledgement.
        i = lines.index('  ok restarts == 1\n')
        lines[i-1], lines[i] = lines[i], lines[i-1]
        try:
            compare(name, expected, ''.join(lines))
        except AssertionError:
            return
        raise SystemExit('accepted reordered restart transcript')


def main(host):
    (ROOT / 'build').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='browser-') as tmp:
        out = Path(tmp)
        for name in ('trace', 'chord', 'reject', 'confirm'):
            replay(host, name, out / name)
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-DG1_FORTH=1',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        'tests/browser/expiry.c', 'core/artforth.c', 'core/ui.c',
                        '-o', out / 'expiry'], cwd=ROOT, check=True)
        subprocess.run([out / 'expiry'], cwd=out, check=True)
    print('browser: 4 ordered replays, restart mutation rejected, 3000/3001 ms policy passed')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: python3 tests/browser.py HOST')
    main(Path(sys.argv[1]).resolve())
