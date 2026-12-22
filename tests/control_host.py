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
static void control_boot(void)''')
    replace(control, '    switch (word) {', '''    if ((inject == 1 && word == CW_SUBMIT) ||
        (inject == 3 && word == CW_ACK)) { turn.fault = 1; return; }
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
    if (!strcmp(cmd, "deny")) { turn.arena.capacity = 1; return; }
    if (!strcmp(cmd, "mark")) { epoch = turn.arena.last; return; }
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
    else if (!strcmp(cmd, "grants")) actual = turn.arena.last - epoch;
    else if (!strcmp(cmd, "confirm")) actual = control_observe(1);
    else if (!strcmp(cmd, "submitted")) actual = submitted;
    else if (!strcmp(cmd, "ack")) actual = acknowledged;
    else if (!strcmp(cmd, "fault")) actual = turn.fault;
    else if (!strcmp(cmd, "busy")) actual = !!(work_busy() || control_result.ticket);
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
    for point in range(1, 6):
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
