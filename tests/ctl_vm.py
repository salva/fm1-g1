"""CTL1 contract vectors, compiler differential and sanitized execution."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import control_forth as compiler


def image(*defs, entries=(0, 1), texts=()):
    data = b'CTL1' + bytes([len(defs), len(texts), *entries])
    for d in defs:
        args, results, body = d if isinstance(d, tuple) else (0, 0, d)
        data += struct.pack('<HHB', args, results, len(body)) + bytes(body)
    return data + b''.join(t.ljust(17, b'\0') for t in texts)


cases = []


def test(data, expected='bad', fuel=502, fail=0):
    cases.append((f'{len(data)} {fuel} {fail}\n'.encode() + data, expected))


def good(data, cost, trace=''):
    test(data, f'ok{trace} /1 0 0', cost)


empty = image([], [])
good(empty, 2)
test(empty, 'ok /0 0 0', 0)
test(empty, 'ok /0 0 0', 1)
for i in range(len(empty)):
    test(empty[:i])
test(empty + b'\0')
test(image())
test(image([]))
test(image([], [], entries=(1, 1)))
test(image([], [], entries=(0, 2)))
test(image((1, 1, []), []))
test(image([], (1, 1, [])))
good(image(*([[]] * 64)), 2)
test(image(*([[]] * 65)))
for tag in [6, 7, 8, 49, 57, 65, 0x8000, 0xffff]:
    test(image([], [], (tag, tag, [])))
good(image([], [], (0o12345, 0o12345, [])), 2)
good(image([127, 26], [], texts=[b' '*16] * 32), 4, ' 26:31')
test(image([], [], texts=[b''] * 33))
for text in [b'a'*17, b'x\0x', b'\x1f', b'\x7f', b'\x80']:
    test(image([], [], texts=[text]))
for op in [*range(42, 64), *range(86, 96), 96, 128, 129, 191]:
    test(image([op], []))
for body in [
    [64], [65], [192, 66], [192, 67], [80, 80, 68], [192, 80, 73],
    [5, 75], [5, 5, 76], [80, 192, 77], [192, 192, 79], [192, 83, 1, 85],
    [80, 83], [80, 83, 0], [84, 0], [85], [80, 83, 2, 84, 2, 84, 1, 85],
    [81, 83, 2, 65, 85], [80, 83, 2, 192, 85, 65], [81, 83, 2, 84],
    [80, 83, 4, 192, 80, 84, 3, 80, 192, 85, 65, 65],
    [192, 192, 19, 65], [80, 17, 65], [192, 26], [27], [130],
]:
    test(image([], [], body))
for n in range(4):
    test(image([82] + [0]*n, []))
branch = [81, 83, 8, 82, 85, 84, 83, 0, 65, 84, 2, 15, 85]
good(image(branch, []), 6, ' 15')
for index in [2, 10]:
    for val in range(256):
        if val != branch[index]:
            test(image(branch[:index] + [val] + branch[index+1:], []))

for limit in [8, 9]:
    nest = []
    for _ in range(limit):
        nest = [80, 83, len(nest)+1, *nest, 85]
    chain = image([], *[[128+i] for i in range(limit-1)], [], entries=(limit-1, limit))
    peak = image([192]*6 + [65]*6, [128],
                 [80]*(limit-6) + [129] + [65]*(limit-6), [], entries=(2, 3))
    if limit == 8:
        good(image(nest, []), 26)
        good(chain, 16)
        good(peak, 22)
    else:
        test(image(nest, []))
        test(chain)
        test(peak)
test(image([], [], [192]*9 + [65]*9))
test(image([], [], [192]*8 + [0] + [65]*9))
for extra in [0, 1]:
    large = image([], [], *([[15]*255]*15), [15]*(4096-8-18*5-15*255+extra))
    assert len(large) == 4096 + extra
    turn = image([15]*248, [128, 128], [15]*extra, entries=(1, 2))
    dead = image([], [], [15]*253, [130, 130] + [15]*(extra+1))
    if extra:
        test(large)
        test(turn)
        test(dead)
    else:
        good(large, 2)
        good(turn, 502, ' 15'*496)
        good(dead, 2)
test(image([15, 15], [15]), 'ok 15 /0 4 1', 5, 1)
test(image([15, 15], [15]), 'ok 15 15 15 /0 1 1', 5, 3)
test(image([6, 65, 15], []), 'ok 6 /0 3 0', 4, 999)
test(image([15, 15], []), 'ok 15 /0 0 0', 1)

source = (ROOT / 'core/forth/projects.fs').read_text()
browser = compiler.compile_device(source)
good(browser, 47, ' 28 9 8 2 3 3 2 3 3 0 1 11')
# Exercise decode bounds at every truncation, then run all accepted one-bit
# variants with the full turn allowance. Some are valid program edits.
for i in range(len(browser)):
    test(browser[:i])
    for bit in range(8):
        test(browser[:i] + bytes([browser[i] ^ (1 << bit)]) + browser[i+1:], None)
roots = source[source.index(': app.scan'):]


def compiled(body, trace, helpers=''):
    program = helpers + f': dispatch ( -- ) {body} ;\n: finish ( -- ) ;\n' + roots
    _, bounds, _, _ = compiler.compile_program(program, compiler.lower_device)
    good(compiler.compile_device(program), bounds['dispatch'].fuel + 1, trace)


compiled('now now elapsed slot! 4294967295 1 + slot! 0 1 - slot!',
         ' 5 5 35:4294967294 35:0 35:4294967295')
compiled('1 2 over + swap - dup slot! slot! 63 64 65 submit ack',
         ' 35:2 35:2 19:63:64:65 25:42')
compiled('1 true reorder gate! slot! "abc" notice 5 "def" numbered-notice',
         ' 29:1 35:1 26:0 27:5:1', ': reorder ( u flag -- u flag ) swap swap ;\n')
compiled('1 3 or 2 xor 5 and slot! true false xor true and false or gate!',
         ' 35:1 29:1')
for expr in ['2147483648 0 <', '0 4294967295 >', '4294967295 0 u>', '0 0=',
             'false 0=', 'true false <>', 'ticket@ ticket@ =', '"a" "a" =']:
    compiled(expr + ' if consume else fault then', (' 30 30' if 'ticket' in expr else '') + ' 15')
compiled('false if fault else consume consume then', ' 15 15')

with tempfile.TemporaryDirectory(dir=ROOT.parents[1] / 'tmp') as tmp:
    (Path(tmp) / 'control_abi.h').write_text(compiler.device_header())
    exe = Path(tmp) / 'ctl'
    subprocess.run(['cc', '-std=c11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
                    '-O1', '-g', '-no-pie', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I', tmp, ROOT / 'tests/ctl.c', '-o', exe],
                   check=True)
    output = subprocess.run([exe], input=b''.join(data for data, _ in cases),
                            stdout=subprocess.PIPE, check=True).stdout.decode().splitlines()
    assert len(output) == len(cases)
    for line, (data, expected) in zip(output, cases):
        if expected is None:
            assert line == 'bad' or ' /1 ' in line, (data[:80], line)
        else:
            assert line == expected, (data[:80], line, expected)
print(f'CTL1: {len(cases)} sanitized vectors passed')
