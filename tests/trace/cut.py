"""Exercise a nonempty emergency cut on a private scheduled Forth host."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import audio
import run


SCRIPT = """wait 500
midi B0 7B 00
wait 100
midi 90 3C 64
wait 180
midi 80 3C 00
wait 200
"""

# One Control call, with no scheduler checkpoint before the real MIDI attack.
# Interleave stale gestures with ordered commands so flushing the entire prefix
# or stopping the skip at the first retained command cannot pass.
BURST = """    if (type == 0x90u && d2) {
        eng_post_note(1, 67, 91, 1);
        eng_post(EV_STEP_MOVE, 129);
        eng_post_note(0, 67, 0, 1);
        eng_post(EV_SUSTAIN, 1);
        eng_post(EV_STEP_MOVE, 130);
        eng_cue(CUE_PIP);
        h1_panic();
    }
"""


def install(root):
    run.instrument(root)
    audio.install(root)
    ui = root / 'core/ui.c'
    # Positive control: a cue and queued panic before the cut, as in audio.verify.
    anchor = '    if (type == 0x90u && d2)\n'
    run.replace(ui, anchor, '    if (type == 0xB0u && d1 == 123) eng_cue(CUE_COZY);\n'
                + BURST + anchor)
    anchor = '        step_cursor = c;'
    run.replace(root / 'core/synth.c', anchor, anchor +
                '\n        g1_probe("cut.move", blkno, a, step_cursor, ev_skip);')


def verify(records):
    # Check every FIFO slot, skip decrement, dispatch, panic and routed MIDI pair.
    audio.verify(records, False)
    rows = [r for r in records if r[0].startswith(('audio.', 'cut.'))]
    start = next(i for i, r in enumerate(rows) if r[0] == 'audio.cut')
    block = rows[start][1]
    move = 9 << 8  # EV_STEP_MOVE
    stale = [audio.MIDI | (91 << 16) | (audio.ON << 8) | 67,
             move | 129, audio.MIDI | (1 << 16) | (audio.OFF << 8) | 67,
             (audio.SUSTAIN << 8) | 1, move | 130, (audio.CUE << 8) | 1]
    attack = audio.MIDI | (100 << 16) | (audio.ON << 8) | 60
    burst = rows[start - len(stale):start + 2]
    assert all(r[1] == block for r in burst), burst
    assert [r[3] for r in burst if r[0] == 'audio.post'] == stale + [attack], burst
    apply = rows[start + 2]
    assert apply[0] == 'audio.apply' and apply[4] == len(stale), apply
    consumed = [r for r in rows if r[1] == apply[1]]
    assert [r[3] for r in consumed if r[0] == 'audio.pop'] == stale + [attack], consumed
    assert [r[3] for r in consumed if r[0] == 'audio.handle'] == [
        move | 129, move | 130, attack], consumed
    assert [r[2:] for r in consumed if r[0] == 'cut.move'] == [
        (129, 1, 4), (130, 3, 1)], consumed


def main():
    env = {k: v for k, v in os.environ.items() if not k.startswith(('FM1', 'G1', 'TRACE_'))}
    with tempfile.TemporaryDirectory(dir=run.ROOT/'build', prefix='cut-') as tmp:
        root = Path(tmp)
        for folder in ('app', 'base', 'core'):
            shutil.copytree(run.STAGE/folder, root/folder,
                            ignore=shutil.ignore_patterns('build', '.git'))
        (root/'docs/img').mkdir(parents=True)
        shutil.copyfile(run.ROOT/'docs/img/cozy.png', root/'docs/img/cozy.png')
        (root/'script').write_text(SCRIPT)
        install(root)
        subprocess.run([sys.executable, 'base/tools/build.py', 'app', '--host'],
                       cwd=root, env=env, check=True, stdout=subprocess.DEVNULL, timeout=120)
        for i in range(2):
            out = root/f'run-{i}'
            log = run.run(root/'app/build/host/g1_host', root/'script', out, env)
            data = (out/'events').read_text()
            if i:
                assert (log, data) == first, 'non-deterministic cut replay'
            else:
                first = log, data
                verify([(event, *map(int, args)) for event, *args in
                        (line.split() for line in data.splitlines())])
    print('cut: stale on/off, pedal and cue skipped; both moves and fresh MIDI pair preserved')


if __name__ == '__main__':
    if not __debug__:
        sys.exit('cut verification requires Python assertions')
    main()
