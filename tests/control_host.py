"""Exercise the actual opt-in browser with private, test-only fault hooks."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tests/trace'))
from run import replace, run

STAGE = ROOT/'build/freertos-forth-app-host'
ENTER = 'press EDIT\ntap SAVE\nrelease EDIT\nwait 100\n'
SAVE = 'wait 1000\n' + ENTER + 'tap SAVE\nwait 900\nexpect project1 1\n'


def hooks(root):
    app = root/'app/app.c'
    control = root/'app/control.h'
    replace(app, 'static int host_stop_after_write;', '''static int host_stop_after_write;
static void check_control(const char *, unsigned);''')
    replace(app, '    if (!strcmp(cmd, "wait_write")) {', '''    if (!strcmp(cmd, "probe")) {
        check_control(a, (unsigned)strtoul(b, 0, 0));
        return 1;
    }
    if (!strcmp(cmd, "wait_write")) {''')
    replace(control, 'static void control_boot(void)', '''static unsigned inject, epoch, submitted, acknowledged;
static ArenaId preparing;
static unsigned load_start, load_ms, copied, prepared;
static void deliver_chunk(void)
{
    if (!preparing) return;
    unsigned elapsed = plat_ms() - load_start;
    unsigned n = sizeof control_dispatch;
    unsigned end = elapsed >= load_ms ? n : n * elapsed / load_ms;
    uint8_t *image = arena_at(&turn.arena, preparing, 0, n);
    if (!image || end < copied || end - copied > 16) abort();
    memcpy(image + copied, control_dispatch + copied, end - copied);
    copied = end;
    if (end == n) {
        if (memcmp(image, control_dispatch, n) || !arena_close(&turn.arena, preparing)) abort();
        preparing = 0;
        prepared++;
    }
}
static void control_boot(void)''')
    replace(control, '    turn.keys = keys;', '    deliver_chunk();\n    turn.keys = keys;')
    replace(control, '    switch (word) {', '''    if ((inject == 1 && word == CW_SUBMIT) ||
        (inject == 3 && word == CW_ACK)) { turn.fault = 1; return; }
    if (inject == 6 && word == CW_RESULT_TICKET) { s->u = 0; return; }
    switch (word) {''')
    replace(control, 'case CW_SUBMIT: s->u = control_submit(s[0].u, s[1].u, s[2].u); break;',
            '''case CW_SUBMIT:
        s->u = control_submit(s[0].u, s[1].u, s[2].u);
        submitted++;
        if (inject == 2) turn.fault = 1;
        break;''')
    replace(control, 'case CW_ACK:', '''case CW_ACK:
        acknowledged++;''')
    replace(control, 'else control_cell(turn.root, CF_TICKET, 1, 0);',
            '''else control_cell(turn.root, CF_TICKET, 1, 0);
        if (inject == 4) turn.fault = 1;''')
    replace(control, 'unsigned fuel = CONTROL_FUEL;',
            'unsigned fuel = inject == 5 ? CONTROL_FUEL - 1 : CONTROL_FUEL;')
    # Inject a wrapped timestamp without advancing platform services.
    with control.open('a') as f:
        f.write(r'''
static void check_control(const char *cmd, unsigned n)
{
    unsigned actual;
    if (!strcmp(cmd, "inject")) { inject = n; return; }
    if (!strcmp(cmd, "gc")) {
        if (work_busy() || h1_loop_quiet()) abort();
        storage_post(WORK_GC, 0);
        return;
    }
    if (!strcmp(cmd, "deny")) { turn.arena.capacity = 1; return; }
    if (!strcmp(cmd, "mark")) { epoch = turn.arena.last; return; }
    if (!strcmp(cmd, "prepare")) {
        if (preparing || !n) abort();
        preparing = arena_open(&turn.arena, turn.root, sizeof control_dispatch, 4);
        if (!preparing) abort();
        load_start = plat_ms();
        load_ms = n;
        copied = 0;
        return;
    }
    if (!strcmp(cmd, "elapsed")) {
        if (!turn.child || !control_observe(1)) abort();
        unsigned fuel = CONTROL_FUEL;
        turn.now = 12;
        control_cell(turn.child, CF_CONFIRMED_AT, 1, turn.now - n);
        control_actions(control_scan + 2, 1, 0, &fuel);
        if (turn.fault) abort();
        return;
    }
    if (!strcmp(cmd, "count")) actual = turn.arena.count;
    else if (!strcmp(cmd, "ready")) actual = prepared;
    else if (!strcmp(cmd, "grants")) actual = turn.arena.last - epoch;
    else if (!strcmp(cmd, "confirm")) actual = control_observe(1);
    else if (!strcmp(cmd, "submitted")) actual = submitted;
    else if (!strcmp(cmd, "ack")) actual = acknowledged;
    else if (!strcmp(cmd, "fault")) actual = turn.fault;
    else if (!strcmp(cmd, "busy")) actual = !!(work_busy() || control_result.ticket);
    else if (!strcmp(cmd, "waiting")) actual = storage.waiting;
    else if (!strcmp(cmd, "quiet")) actual = work_idle() && !h1_events_pending();
    else abort();
    if (actual != n) {
        fprintf(stderr, "%s expected %u got %u\n", cmd, n, actual);
        exit(1);
    }
}
''')


def exercise(root, timeout):
    subprocess.run([sys.executable, 'base/tools/build.py', 'app', '--host'],
                   cwd=root, check=True, stdout=subprocess.DEVNULL, timeout=120)
    host = root/'app/build/host/g1_host'

    def check(name, text):
        script = root/name
        script.write_text(text)
        out = root/f'{name}-out'
        try:
            run(host, script, out, dict(os.environ, G1_SYNC_REPLAY='1'))
        except subprocess.CalledProcessError:
            print((out/'log').read_text()[-800:], file=sys.stderr)
            raise

    check(f'expiry-{timeout}', SAVE + ENTER + f'''tap SAVE
probe elapsed {timeout}
probe confirm 1
probe elapsed {timeout + 1}
probe confirm 0
tap SAVE
turn SELECT -1
probe confirm 0
''')
    if timeout != 3000:
        return
    check('leases', 'wait 1000\nprobe count 1\nprobe mark 0\nwait 500\nprobe grants 0\n' +
          (ENTER + 'probe count 2\nprobe mark 0\nwait 300\nprobe grants 0\ntap HOME\nprobe count 1\n') * 5)
    check('deny', 'wait 1000\nprobe deny 1\n' + ENTER + 'probe count 1\nprobe fault 0\n')
    for point in range(1, 7):
        check(f'fault-{point}', 'wait 1000\n' + ENTER + f'''probe inject {point}
tap SAVE
wait 1000
probe fault 1
probe count 0
probe busy 0
probe submitted {int(point not in (1, 5))}
probe ack {int(point == 4)}
expect project1 {int(point not in (1, 5))}
''')
    for point in (2, 3, 4):
        check(f'load-{point}', SAVE + ENTER + f'''tap EDIT
probe inject {point}
tap EDIT
wait 1000
expect restarts 1
probe submitted 2
probe busy 0
''')
    check('fault-gc', 'wait 600\n' + 'turn K1 1\ntap SAVE\nwait 600\n' * 8 + '''tap REC
key 12 down
wait 100
probe gc 0
wait 300
probe waiting 1
probe inject 5
wait 5
probe fault 1
key 12 up
wait 5000
probe waiting 0
probe busy 0
probe quiet 1
''')
    # Simulate a slow reader delivering an inactive program over many
    # turns. Compare recording, playback, physical releases and MIDI.
    phrase = '''wav live.wav
tap REC
key 12 down
wait 150
key 12 up
key 16 down
wait 150
key 16 up
wait 1500
tap REC
''' + ''.join(f'midi 90 {k:02X} 60\n' for k in range(60, 68)) + 'wait 220\n' + ''.join(
        f'midi 80 {k:02X} 00\n' for k in range(60, 68)) + '''wait 1800
wavstop
sysex_log out:loop.syx
sysex F0 7D 68 31 4C F7
wait 1500
sysex_log off
'''
    for slow in (0, 1):
        check(f'music-{slow}', 'wait 600\n' + ('probe prepare 3500\n' if slow else '') +
              phrase + f'probe ready {slow}\nprobe count 1\nprobe fault 0\n')
    for file in ('live.wav', 'midi_out.txt', 'loop.syx'):
        baseline = (root/'music-0-out'/file).read_bytes()
        assert baseline and baseline == (root/'music-1-out'/file).read_bytes(), file
        if file == 'live.wav':
            assert any(baseline[44:])
        print(f'3500 ms staged read: identical {file} ({len(baseline)} bytes)')


with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='control-') as tmp:
    root = Path(tmp)
    for folder in ('app', 'base', 'core'):
        shutil.copytree(STAGE/folder, root/folder, ignore=shutil.ignore_patterns('build', '.git'))
    (root/'docs/img').mkdir(parents=True)
    shutil.copyfile(ROOT/'docs/img/cozy.png', root/'docs/img/cozy.png')
    hooks(root)
    exercise(root, 3000)
    source = root/'core/forth/projects.fs'
    replace(source, 'elapsed 3000 u>', 'elapsed 1750 u>')
    subprocess.run([sys.executable, ROOT/'tools/control_forth.py', source,
                    root/'app/control_image.h'], check=True)
    exercise(root, 1750)
    print('Control: lifetime, faults, committed LOAD, wrap and .fs-only expiry passed')
