#!/usr/bin/env python3
"""Standalone assembler + host VM test: python3 tests/artforth.py."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from artforth import LITERALS, OPS, assemble


def chain(n):
    return ' '.join(f': w{i} w{i+1} ;' for i in range(n - 1)) + f' : w{n-1} ; w0'


def encoded(src):
    return list(map(int, assemble(src.split(), {})[0]))


def padding(n):
    if n % 2:
        return '#13 drop ' + padding(n - 3)
    return '#0 drop ' * (n // 2)


def verify():
    assert len(set(LITERALS)) == 60
    effects = {'choose': (0, 1), 'consume': (1, 0)}
    assert assemble(': choose #1 ; : consume drop ; choose consume'.split(), {}, effects)[1:] == (1, 1)
    for bad in (': choose ; : consume drop ;', ': choose dup ; : consume drop ;',
                ': choose #1 ; : consume drop ; consume', ': choose #1 ; : consume drop ; choose'):
        try:
            assemble(bad.split(), {}, effects)
        except ValueError:
            continue
        raise AssertionError(bad)
    for op, cond in [('br', ''), ('bz', '#0 ')]:
        short, long = OPS['.' + op + '8'], OPS['.' + op]
        start = int(bool(cond))
        for n in (127, 128):
            code = encoded(f'{cond}{op}:end {padding(n)}end:')
            assert code[start:-n-1] == ([short, 127] if n == 127 else [long, start + 131, 0])
        for n in (126, 127):
            code = encoded(f'loop: {padding(n - start)}{cond}{op}:loop')
            assert code[n:-1] == ([short, 128] if n == 126 else [long, 0, 0])
    # Widening the inner jump pushes the outer one past +127.
    code = encoded(f'br:a br:b {padding(125)}a: {padding(3)}b:')
    assert code[:6] == [OPS['.br'], 131, 0, OPS['.br'], 134, 0]
    assert encoded('a2 #253 idx4 @i drop') == encoded('a255 @i drop')
    assert encoded('a2 #-2 idx4 drop') == encoded('a0 drop')
    for addr in ('a255 #1 idx4', 'a0 #-1 idx4', 'a1 here: #1 idx4', 'a1 #1 here: idx4'):
        assert encoded(addr + ' drop')[3] == OPS['idx4']
    for n in LITERALS:
        assert len(assemble([f'#{n}', 'drop'], {})[0]) == 3
    assert assemble('#1 #1 + drop'.split(), {})[1:] == (1, 0)
    assert assemble(['#1'] * 9 + ['nine', 'drop'], {'nine': (9, 1)})[1:] == (9, 0)
    try:
        assemble([], {'large': (32, 0)})
    except ValueError:
        pass
    else:
        raise AssertionError('excessive native arity')
    assert assemble(chain(32).split(), {})[1:] == (0, 32)
    assert assemble(['#1'] * 32 + ['drop'] * 32, {})[1:] == (32, 0)
    for bad in [
        ': x y ; : y x ;', ': x #1 ;', ': x drop ;', ': x swap ; #1 x drop',
        '#1 + drop', '#1 #2 f* f+ drop', 'g0 idx4 @f drop',
        '#1 bz:end #2 end:', 'loop: #1 br:loop', 'br:missing', 'x: x:',
        'l@256 drop', 'l&256 drop', 'a256 drop', 'a256 #-1 idx4 drop', 'g256 drop', '#4294967296 drop',
        '#-2147483649 drop', 'vis +65536 drop', 'vis #0 idx256 drop',
        ': x dup drop ; ' + '#1 ' * 32 + 'x ' + 'drop ' * 32, chain(33),
    ]:
        try:
            assemble(bad.split(), {})
        except ValueError:
            continue
        raise AssertionError(bad)


def run():
    src = """
        : twice-square square square ;
        : square dup * ;
        #2 #3 twice-square + #83 check
        #3 l!255 loop: l@255 bz:done l@255 #1 - l!255 br:loop done:
        l@255 #0 check
        l&255 #91 !i l@255 #91 check
        g1 #-32768 !h g1 @h #-32768 check
        g2 +offsetof(ArtParticle,life) #7 !i g2 +offsetof(ArtParticle,life) @i #7 check
        #99 #1 #2 #3 #4 #5 #6 #7 #8 #9 null wide #45 check #99 check
        vis +offsetof(Vis,k) #2 idxsizeof(f32) @f #1065353216 f+ f>i #4 check
        a255 #10 i>f !f a255 @f #1056964608 f* f>u #5 check
        g0 a255 !p g0 @p @f f>i #10 check
        g16 +1 #4294967295 !i g16 +1 @i #-1 check
        g16 #255 !b g16 @s #-1 check g16 #-2 !s g16 @b #254 check
        seed #4 add l!0 l@0 #11 check
        #2 #3 over swap - + #1 check
        #32769 #1 lshift #65538 check #-1 #31 rshift #1 check
        #-9 #4 / #-2 check #-9 #4 mod #-1 check
        #-1 #2 u/ #2147483647 check #-1 #2 umod #1 check
        #1 negate #2 u> #1 check #1 #2 u< #1 check
        #128 #256 or #255 and #255 xor #127 check
        #0 0= #1 check #12 u>f fneg f>i #-12 check
        a0 #2 idx4 #42 !i a0 #2 idx4 @i #42 check a0 +8 @f #42 check
        a2 br:index a0 index: #0 idx4 @i #42 check
        a0 #2 br:load a0 #0 load: idx4 @i #42 check
        g16 #3 idx1 #97 !b g16 #3 idx1 @b #97 check
        #5 #1 + #6 check #-1 #1 + #0 check
        #5 #3 br:join #1 join: + #8 check
        #10 i>f #2 i>f #3 i>f f* f+ f>i #16 check
        #10 i>f #2 i>f #3 i>f f* f- f>i #4 check
        #1065353216 #1065353217 #1065353214 f* f- #0 check
    """
    for n in (0, 130):
        src += f' #0 l!1 again{n}: l@1 #1 + l!1 {padding(n)}l@1 #2 = bz:again{n} '
        src += f' #0 bz:end{n} {padding(n)}#0 l!1 end{n}: l@1 #2 check '
    src += ' '.join(f'#{n} literal' for n in LITERALS)
    for prefix in ('', 'f'):
        convert = 'i>f' if prefix else ''
        for op, result in zip(('<', '>', '<=', '>=', '=', '<>'), (1, 0, 1, 0, 0, 1)):
            src += f' #-1 {convert} #1 {convert} {prefix}{op} #{result} check'
    src += ' #8 i>f #2 i>f f/ #1 i>f f- f>i #3 check'
    code, data, ret = assemble(src.split(), {'seed': (0, 1), 'add': (2, 1), 'check': (2, 0),
                                            'literal': (1, 0), 'wide': (10, 1)})
    assert (data, ret) == (11, 2)
    c = r'''
#include "artforth.h"
#include <assert.h>
static unsigned checks, seen;
static const uint32_t expected[] = {LITERALS};
static void native(unsigned id, ArtCell *s) {
    switch (id) {
    case 0: s->i = 7; break;
    case 1: s->i += s[1].i; break;
    case 2: assert(s->u == s[1].u); ++checks; break;
    case 3: assert(s->u == expected[seen++]); break;
    case 4:
        assert(!s[9].p);
        for (int i = 1; i < 9; i++) s->i += s[i].i;
        break;
    default: assert(0);
    }
}
int main(void) {
    static const uint8_t code[] = {CODE};
    Vis vis = {.k = {0, 0, 3}};
    unsigned char buf[5];
    int16_t small;
    ArtParticle particle;
    void *p, *globals[] = {&p, &small, &particle, [16] = buf};
    art_run(code, &vis, globals, native);
    assert(checks == COUNT);
    assert(seen == sizeof expected / sizeof expected[0]);
    return 0;
}
'''.replace('CODE', ','.join(code)).replace('COUNT', str(src.split().count('check')))
    c = c.replace('LITERALS', ','.join(map(str, LITERALS)))
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'test'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-ffp-contract=off',
                        '-Wall', '-Wextra', '-Werror', '-DG1_FORTH=1', '-DART_STANDALONE',
                        '-Icore', 'core/artforth.c',
                        '-x', 'c', '-', '-o', exe], input=c, text=True, cwd=root, check=True)
        subprocess.run([exe], check=True, timeout=5)


if __name__ == '__main__':
    verify()
    run()
    print('artforth OK')
