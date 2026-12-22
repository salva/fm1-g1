"""Replay a private, instrumented copy of the scheduled Forth host."""
import argparse
import hashlib
import importlib
import os
from pathlib import Path
import resource
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
STAGE = ROOT / 'build/freertos-forth-host'
CASES = ROOT / 'tests/browser'
MODULES = ('audio', 'view', 'store')
# Verified separately on a rebuilt e2cf5a3 host. Compare within schedules:
# moving LOAD across a physical release changes the reference semantics.
GOLDEN = {
    'sync': 'f9133968f0096a13267da56e2f22474c5a78fee44de45365c2c9d42b22392afd',
    'delayed': '745c734ab375bbaea01559a8c23118e46c840382e50c7c1356a52be42259b2e8',
}
TAIL = """wait 200
midi 90 3C 64
wait 180
midi 80 3C 00
wait 350
turn K1 3
tap SAVE
turn K1 3
wait 800
""" + 'key 7 down\nwait 80\nkey 7 up\nwait 60\n' * 14 + """wait 1000
midi B0 7B 00
wait 50
usb unplug
wait 50
usb plug
wait 100
"""
DECL = """
extern int g1_delayed;
void g1_probe(const char *, unsigned, unsigned, unsigned, unsigned);
"""
# Workers append to host memory. Formatting and filesystem calls run only
# when exiting, never on a worker stack or in an observed audio callback.
PROBES = r"""
#include <stdio.h>
#include <stdlib.h>
int g1_delayed;
struct TraceRow { const char *name; unsigned a,b,c,d; };
static struct TraceRow rows[200000];
static unsigned used;
void g1_probe(const char *name, unsigned a, unsigned b, unsigned c, unsigned d)
{
    if (used == sizeof rows / sizeof *rows) abort();
    rows[used++] = (struct TraceRow){name, a,b,c,d};
}
static void dump_rows(void)
{
    FILE *f = fopen("events", "w");
    if (!f) abort();
    for (unsigned i = 0; i < used; ++i) {
        struct TraceRow *r = &rows[i];
        fprintf(f, "%s %u %u %u %u\n", r->name, r->a, r->b, r->c, r->d);
    }
    if (fclose(f)) abort();
}
static void start_trace(void)
{
    static int started;
    if (!started && atexit(dump_rows)) abort();
    started = 1;
    g1_delayed = getenv("TRACE_DELAY") != NULL;
}
"""


def replace(file, old, new):
    text = file.read_text()
    if text.count(old) != 1:
        raise ValueError(f'{file}: expected one occurrence of {old!r}')
    file.write_text(text.replace(old, new))


def instrument(root):
    app = root / 'app/app.c'
    internal = root / 'core/internal.h'
    internal.write_text(DECL + internal.read_text())
    app.write_text(DECL + PROBES + app.read_text())
    replace(app, 'void app_init(void)\n{', 'void app_init(void)\n{\n    start_trace();')
    replace(app, 'static void input(void)', 'static void input(unsigned frame)')
    replace(app, '    scr_clock();\n    input();', '    scr_clock();\n    input(1);')
    replace(app, '    input();', '    input(0);')
    sample = 'uint32_t keys = plat_keys(), btn = plat_buttons(), k;'
    replace(app, sample, sample + '\n    g1_probe("input.scan", plat_ms(), frame, keys, btn);')
    replace(app, 'h1_encoder((int)k, (int)d);',
            'g1_probe("input.turn", plat_ms(), k, d, 0);\n            h1_encoder((int)k, (int)d);')
    replace(app, '    render_request();',
            '    if (!g1_delayed || (picture.state == FREE && !g1_lcd_pending())) render_request();')
    if '#define G1_APP_HOST 1' in (root/'app/app.h').read_text():
        control = root/'app/control.h'
        replace(control, '                h1_encoder(k, turn.delta[k]);',
                '                g1_probe("input.turn", plat_ms(), k, turn.delta[k], 0);\n'
                '                h1_encoder(k, turn.delta[k]);')
        replace(control, 'if (!turn.fault && frame) render_request();',
                'if (!turn.fault && frame && (!g1_delayed || '
                '(picture.state == FREE && !g1_lcd_pending()))) render_request();')


def limit_output():
    cap = 16 * 1024 * 1024
    resource.setrlimit(resource.RLIMIT_FSIZE, (cap, cap))


def run(host, script, out, env):
    out.mkdir()
    with (out / 'log').open('w') as log:
        subprocess.run([host, script, out], cwd=out, env=env, stdout=log,
                       stderr=subprocess.STDOUT, preexec_fn=limit_output,
                       timeout=30, check=True)
    lines = (out / 'log').read_text().splitlines(True)
    assert lines[-1].startswith('host: '), lines[-3:]
    return ''.join(lines[:-1])


def replay(root, modules, env, delayed, output):
    if delayed:
        env = dict(env, TRACE_DELAY='1')
    for i in range(2):
        out = root / f'run-{int(delayed)}-{i}'
        log = run(root/'app/build/host/g1_host', root/'script', out, env)
        if not delayed:
            assert log == (CASES/'trace.expected').read_text(), log
        data = (out/'events').read_bytes()
        if i:
            assert log == first_log and data == first, 'non-deterministic replay'
        else:
            first, first_log = data, log
    records = [(event, *map(int, args)) for event, *args in
               (line.split() for line in data.decode().splitlines())]
    assert {r[2] for r in records if r[0] == 'input.scan'} == {0, 1}
    for module in modules:
        module.verify(records, delayed)
    schedule = 'delayed' if delayed else 'sync'
    if output:
        (output / (schedule + '.txt')).write_bytes(data)
    digest = hashlib.sha256(data).hexdigest()
    print(schedule, len(records), digest)
    if len(modules) == len(MODULES):
        assert digest == GOLDEN[schedule], f'{schedule}: differs from e2cf5a3'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('name', choices=(*MODULES, 'input', 'all'))
    parser.add_argument('--stage', type=Path, default=STAGE,
                        help='host tree from ./build.sh --freertos --forth --host')
    parser.add_argument('--output', type=Path, help='new directory for verified transcripts')
    args = parser.parse_args()
    name = args.name
    stage = args.stage.resolve()
    if not (stage/'app/build/host/g1_host').is_file():
        parser.error('build the Forth RTOS host first')
    if args.output:
        args.output.mkdir()
    modules = [importlib.import_module(n) for n in MODULES if name in ('all', n)]
    env = {k: v for k, v in os.environ.items() if not k.startswith(('FM1', 'G1', 'TRACE_'))}
    with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='trace-') as tmp:
        root = Path(tmp)
        for folder in ('app', 'base', 'core'):
            shutil.copytree(stage/folder, root/folder, ignore=shutil.ignore_patterns('build', '.git'))
        (root/'docs/img').mkdir(parents=True)
        shutil.copyfile(ROOT/'docs/img/cozy.png', root/'docs/img/cozy.png')
        (root/'script').write_text((CASES/'trace.txt').read_text() + TAIL)
        plain = run(stage/'app/build/host/g1_host', root/'script', root/'plain',
                    dict(env, G1_SYNC_REPLAY='1'))
        assert plain == (CASES/'trace.expected').read_text(), plain
        instrument(root)
        for module in modules:
            module.install(root)
        subprocess.run([sys.executable, 'base/tools/build.py', 'app', '--host'],
                       cwd=root, env=env, check=True, stdout=subprocess.DEVNULL, timeout=120)
        for delayed in (False, True):
            replay(root, modules, env, delayed, args.output)


if __name__ == '__main__':
    if not __debug__:
        sys.exit('trace verification requires Python assertions')
    main()
