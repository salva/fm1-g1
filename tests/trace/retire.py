"""Three delayed pictures: stale selection, exclusive discard, drained redraw."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import run
import view


def install(root):
    run.instrument(root)
    view.install(root)
    run.replace(root/'core/ui.c', '    st.inst = (uint8_t)i;', '''    st.inst = (uint8_t)i;
    g1_probe("retire.select", selection, st.inst, drawing, page);''')
    # Control takes an exclusive fence on the first READY, then services
    # the next submission to completion before returning to the simulator.
    run.replace(root/'app/rtos/control.h', '    publish_ready();', '''    static int fenced;
    if (!fenced && picture.state == READY) {
        fenced = 1;
        render_fence();
        g1_probe("retire.fenced", picture.state == FREE, g1_lcd_pending(), 0, 0);
    }
    publish_ready();
    if (g1_lcd_pending()) {
        g1_probe("retire.drain", picture.state == FREE, g1_lcd_pending(), 0, 0);
        g1_lcd_fence();
        g1_probe("retire.done", picture.state == FREE, g1_lcd_pending(), h1_present_left(), 0);
    }''')


def verify(records, delayed):
    state, _, _, traffic, images, _ = view.verify_frames(records, delayed)
    assert state == 'idle' and traffic and len(images) == 1, state
    events = [row for row in records if row[0] not in ('input.scan', 'view.edit')]
    # Exact lifecycle excludes any late submission of either retired frame.
    draw = ['view.start', 'view.snapshot', 'view.pause']
    finish = ['view.resume', 'view.result', 'view.finish']
    expected = (draw + ['input.turn', 'retire.select'] + finish
                + draw + finish + ['view.discard', 'retire.fenced']
                + draw + finish + ['view.submit', 'retire.drain', 'view.present', 'retire.done'])
    assert [row[0] for row in events] == expected, events

    def rows(name):
        return [row[1:] for row in events if row[0] == name]

    before, discarded, redraw = rows('view.snapshot')
    (generation, instrument, drawing, page), = rows('retire.select')
    assert rows('input.turn')[0][1:3] == (2, 1)  # PRESET +1
    assert drawing and generation == before[0] + 1 and page == before[2]
    assert discarded[:3] == redraw[:3] == (generation, instrument, page)
    stale, valid, final = rows('view.result')
    assert stale[:3] == (generation, 0, 1), stale  # preserve fresh on cancellation
    assert valid[:3] == final[:3] == (generation, 1, 0)
    assert rows('view.finish')[0][:3] == (0, 1, 0)
    assert rows('retire.fenced') == rows('retire.done') == [(1, 0, 0, 0)]
    assert rows('retire.drain') == [(1, 1, 0, 0)]


def main():
    env = {k: v for k, v in os.environ.items() if not k.startswith(('FM1', 'G1', 'TRACE_'))}
    with tempfile.TemporaryDirectory(dir=run.ROOT/'build', prefix='retire-') as tmp:
        root = Path(tmp)
        for folder in ('app', 'base', 'core'):
            shutil.copytree(run.STAGE/folder, root/folder, ignore=shutil.ignore_patterns('build', '.git'))
        (root/'docs/img').mkdir(parents=True)
        shutil.copyfile(run.ROOT/'docs/img/cozy.png', root/'docs/img/cozy.png')
        # Frame requests at 1, 17 and 33 ms. The encoder reaches input-only
        # Control at 2 ms, between the first checkpoint and its continuation.
        (root/'script').write_text('wait 1\nturn PRESET 1 34\n')
        install(root)
        subprocess.run([sys.executable, 'base/tools/build.py', 'app', '--host'],
                       cwd=root, env=env, check=True, stdout=subprocess.DEVNULL, timeout=120)
        run.replay(root, [sys.modules[__name__]], env, delayed=True, output=None)


if __name__ == '__main__':
    if not __debug__:
        sys.exit('trace verification requires Python assertions')
    main()
