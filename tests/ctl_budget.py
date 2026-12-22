"""Strict simulator: install a valid, native-heavy 512-unit turn on a PLUNK copy."""
from pathlib import Path
import subprocess
import sys

from c4_replay import migrate, root
from control_forth import compile_device


def source(extra):
    # 62 arena reads, two notices. The remainder is straight-line arithmetic.
    actions = (root/'core/forth/projects.fs').read_text().partition(': app.scan')[2]
    return (': busy-loop ( -- ) ' + 'gate@ drop '*31 + ';\n'
            ': compute ( -- ) ' + '63 62 + drop '*44 + ';\n'
            ': dispatch ( -- ) busy-loop busy-loop compute compute '
            '"0123456789ABCDEF" notice 32 "0123456789ABC" numbered-notice '
            + extra + ' ;\n: finish ( -- ) ;\n: app.scan' + actions)


if __name__ == '__main__':
    build, plunk, out = (Path(arg).resolve() for arg in sys.argv[1:])
    out.mkdir()
    update, = build.glob('*.g1update')
    stress = out/'budget.fs'
    # 10 actions + 2 returns + 4 calls/returns + 124 checks + 352 arithmetic
    # + 5 notice tokens = 501; add 11 more opcodes.
    extra = '1 1 + drop '*2 + '1 0= drop'
    program = source(extra)
    compile_device(program)
    try:
        compile_device(source(extra+' 1 drop'))
    except ValueError as err:
        assert '514 exceeds' in str(err), err
    else:
        raise AssertionError('turn limit not enforced')
    stress.write_text(program)
    migrate(plunk, update, out/'job', '--control-source', stress)
    subprocess.run([sys.executable,root/'tests/startup_boot.py',out/'job',build,out/'boot'],check=True)
