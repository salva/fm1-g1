#!/usr/bin/env python3
"""Lower the instrument draw routines to Art Forth. Clang 19 is build-host only.

This is deliberately not a general C compiler. Clang supplies conversions and
declaration identities; addresses and strides are resolved by the target C
compiler. Only trusted, built-in firmware programs use this instruction set.
"""
import argparse
from collections import Counter
import json
import re
import struct
import subprocess
import textwrap
from pathlib import Path
from artpaths import bard_paths

ROOT = Path(__file__).resolve().parents[1]
MODULES = ('cozy', 'bard', 'tilt', 'bonk', 'haunt', 'ink', 'knot', 'koi', 'lava',
           'orbit', 'pip', 'plunk', 'tide', 'turbo', 'twang', 'urchin')
WORDS = {'cozy': ('weather', 'glass', 'pot'),
         'bard': ('leaf', 'vine', 'cr_update', 'creature'),
         'tilt': ('draw_drum', 'draw_ball'),
         'koi': ('fish_place', 'strike_at', 'pad_draw', 'petal', 'stone', 'frog_run'),
         'haunt': ('lancet', 'minster', 'eyes_run'),
         'bonk': ('layout', 'shape'),
         'orbit': ('corners', 'body', 'centre', 'saucer'),
         'urchin': ('eyes',),
         'tide': ('star', 'rain_drop', 'sky'),
         'turbo': ('thing', 'mirror'),
         'twang': ('layout',)}
COMMON = set('absf clampf minf maxf lerpf sin_turns cos_turns sat smooth01 fractf '
             'rng_f rng_s rng_next spring spring_z ifloor iclamp eng_post '
             'sqrtfx rsqrtf exp2fx ease_out art_half_ellipse'.split())


def children(n):
    return n.get('inner', [])


def typ(n):
    return n['type']['qualType'].replace('const', '').strip()


def cell(t):
    if '*' in t:
        return 'p'
    if t in ('float', 'f32'):
        return 'f'
    if t in ('int', 'int32_t', 'int8_t', 'int16_t'):
        return 'i'
    if t in ('unsigned int', 'uint32_t', 'uint8_t', 'unsigned long'):
        return 'u'
    if t == 'void':
        return ''
    raise ValueError(f'unsupported cell: {t}')


def access(t):
    return {'uint8_t': 'b', 'int8_t': 's', 'int16_t': 'h', 'uint32_t': 'i',
            'unsigned int': 'i'}.get(t, cell(t))


def float_bits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def binary(op, t):
    if cell(t) == 'f':
        return 'f' + {'==': '=', '!=': '<>'}.get(op, op)
    if cell(t) == 'u' and op in ('<', '>', '/', '%'):
        return 'u' + ('mod' if op == '%' else op)
    return {'==': '=', '!=': '<>', '%': 'mod', '&': 'and', '|': 'or', '^': 'xor',
            '<<': 'lshift', '>>': 'rshift'}.get(op, op)


class Draw:
    def __init__(self, module):
        self.module = module
        path = f'core/inst_{module}.c'
        self.source = (ROOT / path).read_bytes()
        tree = json.loads(subprocess.check_output(
            ['clang-19', '-std=c99', '-DG1_FORTH=0', '-DG1_ART_PATHS=1', '-fsyntax-only',
             '-Xclang', '-ast-dump=json', path], cwd=ROOT))
        self.enums = {}
        self.words, self.tables = [], []
        self.locals, self.arrays, self.globals, self.calls = {}, {}, {}, {}
        self.scratch = self.labels = self.array_base = 0
        self.breaks, self.continues = [], []
        functions = {}
        for node in children(tree):
            if node['kind'] == 'EnumDecl':
                value = 0
                for e in children(node):
                    if e['kind'] != 'EnumConstantDecl':
                        continue
                    if children(e):
                        expr = children(e)[0]
                        while 'value' not in expr:
                            expr = children(expr)[0]
                        value = int(expr['value'])
                    self.enums[e['id']] = value
                    value += 1
            if node['kind'] == 'FunctionDecl':
                functions[node['name']] = node
        self.params = {}
        self.names = {}
        self.entries = {}
        self.statements = {}
        for name in WORDS.get(module, ()):
            fn = functions[name]
            self.entries[len(self.words)] = fn
            self.names.update({p['id']: p.get('name', 'arg') for p in children(fn) if p['kind'] == 'ParmVarDecl'})
            self.params[name] = [self.slot(p['id']) for p in children(fn) if p['kind'] == 'ParmVarDecl']
            self.emit(':', name)
            self.exit = self.label()
            self.statement(next(x for x in children(fn) if x['kind'] == 'CompoundStmt'))
            self.emit(self.exit + ':', ';')
            self.array_base = self.scratch
        self.exit = None
        self.entries[len(self.words)] = functions[module + '_draw']
        self.statement(next(x for x in children(functions[module + '_draw']) if x['kind'] == 'CompoundStmt'))
        if not self.words or max(len(self.locals), self.scratch, len(self.globals)) > 256:
            raise ValueError(f'{module}: missing code or workspace overflow')
        # Spend single-byte opcodes on the most frequently accessed slots.
        local_ops = ('l@', 'l!', 'l&')
        freq = Counter(w[2:] for w in self.words if w.startswith(local_ops))
        order = {s: str(i) for i, (s, _) in enumerate(freq.most_common())}
        self.slots = {int(order[str(v)]): self.names.get(k, 'switch') for k, v in self.locals.items() if str(v) in order}
        self.words = [w[:2] + order[w[2:]] if w.startswith(local_ops) else w for w in self.words]

    def emit(self, *words):
        self.words.extend(words)

    def label(self):
        self.labels += 1
        return 'L' + str(self.labels)

    def slot(self, key):
        return str(self.locals.setdefault(key, len(self.locals)))

    def address(self, n):
        k, args = n['kind'], children(n)
        if k == 'DeclRefExpr':
            ref = n['referencedDecl']
            if ref['id'] in self.arrays:
                self.emit('a' + str(self.arrays[ref['id']]))
            elif ref['id'] in self.locals and typ(n) in ('uint32_t', 'f32', 'int'):
                self.emit('l&' + str(self.locals[ref['id']]))
            elif ref['id'] in self.locals or ref['kind'] != 'VarDecl':
                raise ValueError(f'cannot take address of {ref}')
            else:
                self.emit('g' + str(self.globals.setdefault(ref['name'], len(self.globals))))
        elif k == 'MemberExpr':
            base = args[0]
            if n['isArrow']:
                self.expr(base)
                owner = typ(base).rstrip(' *')
            elif typ(base).startswith('struct (unnamed'):
                # Nested anonymous Art fields and TILT's file-local machine.
                if base['kind'] == 'MemberExpr':
                    self.address(children(base)[0])
                    self.emit(f"+offsetof(Art,{base['name']}.{n['name']})")
                    return
                self.address(base)
                owner = '__typeof__(' + base['referencedDecl']['name'] + ')'
            else:
                self.address(base)
                owner = typ(base)
            self.emit(f"+offsetof({owner},{n['name']})")
        elif k == 'ArraySubscriptExpr':
            self.expr(args[0])
            self.expr(args[1])
            stride = {'f32': '4', 'uint32_t': '4', 'uint8_t': '1', 'int8_t': '1'}.get(typ(n))
            self.emit('idx' + (stride or f'sizeof({typ(n).replace(" ", "")})'))
        elif k == 'ParenExpr':
            self.address(args[0])
        else:
            raise ValueError(f'unsupported address: {k}')

    def local(self, n):
        while n['kind'] == 'ParenExpr':
            n = children(n)[0]
        if n['kind'] == 'DeclRefExpr':
            return self.locals.get(n['referencedDecl']['id'])

    def assign(self, lhs, rhs, op, keep):
        slot = self.local(lhs)
        kind = access(typ(lhs))
        if slot is None and not keep:
            self.address(lhs)
        if op != '=':
            if keep:
                raise ValueError('compound result used as expression')
            if slot is None:
                self.emit('dup', '@' + kind)
            else:
                self.emit('l@' + str(slot))
        self.expr(rhs)
        if op != '=':
            self.emit(binary(op[:-1], typ(lhs)))
        if keep:
            self.emit('dup')
            if slot is None:
                self.address(lhs)
                self.emit('swap')
        self.emit('!' + kind if slot is None else 'l!' + str(slot))

    def expr(self, n):
        k, args, t = n['kind'], children(n), typ(n)
        op = n.get('opcode')
        if k in ('ImplicitCastExpr', 'CStyleCastExpr'):
            x, cast = args[0], n['castKind']
            if cast == 'ArrayToPointerDecay':
                self.address(x)
            elif cast == 'LValueToRValue':
                if self.local(x) is not None:
                    self.emit('l@' + str(self.local(x)))
                elif x.get('referencedDecl', {}).get('kind') == 'ParmVarDecl' and x['referencedDecl']['name'] == 'vis':
                    self.emit('vis')
                else:
                    self.address(x)
                    self.emit('@' + access(t))
            elif cast == 'NullToPointer':
                self.emit('null')
            elif cast in ('NoOp', 'BitCast', 'IntegralCast', 'IntegralToFloating', 'FloatingToIntegral'):
                self.expr(x)
                if cast in ('IntegralToFloating', 'FloatingToIntegral'):
                    self.emit(cell(typ(x)) + '>' + cell(t))
                elif t == 'uint8_t':
                    self.emit('#255', 'and')
            else:
                raise ValueError(cast)
        elif k == 'DeclRefExpr':
            self.emit('#' + str(self.enums[n['referencedDecl']['id']]))
        elif k in ('ParenExpr', 'ConstantExpr'):
            self.expr(args[0])
        elif k == 'IntegerLiteral':
            self.emit('#' + n['value'])
        elif k == 'FloatingLiteral':
            self.emit('#' + str(float_bits(float(n['value']))))
        elif k == 'UnaryExprOrTypeTraitExpr' and n['name'] == 'sizeof' and args[0]['referencedDecl']['name'] == 'M':
            self.call('machine_bytes', 'u', [])
        elif k == 'BinaryOperator' and op in ('&&', '||'):
            short, end = self.label(), self.label()
            self.expr(args[0])
            if op == '||':
                self.emit('0=')
            self.emit('bz:' + short)
            self.expr(args[1])
            self.emit('0=', '0=', 'br:' + end, short + ':', '#1' if op == '||' else '#0', end + ':')
        elif k == 'BinaryOperator' and op == '+' and t == 'f32 *':
            self.expr(args[0])
            self.expr(args[1])
            self.emit('idx4')
        elif k == 'BinaryOperator' and op == '=':
            self.assign(*args, op, True)
        elif k == 'BinaryOperator':
            self.expr(args[0])
            self.expr(args[1])
            self.emit(binary(op, typ(args[0])))
        elif k == 'ConditionalOperator':
            self.conditional(args, self.expr)
        elif k == 'UnaryOperator' and op == '&':
            self.address(args[0])
        elif k == 'UnaryOperator' and op in ('!', '-'):
            self.expr(args[0])
            self.emit('0=' if op == '!' else 'fneg' if cell(t) == 'f' else 'negate')
        elif k == 'CallExpr':
            name = children(args[0])[0]['referencedDecl']['name']
            for arg in args[1:]:
                self.expr(arg)
            self.call(name, cell(t), args[1:])
        else:
            raise ValueError(f'unhandled expression {k} {op} at {n["range"]}')

    def call(self, name, result, args):
        if name in self.params:
            if result or len(args) != len(self.params[name]):
                raise ValueError(f'wrong word signature: {name}')
            for slot in reversed(self.params[name]):
                self.emit('l!' + slot)
            self.emit(name)
            return
        sig = (result, ''.join(cell(typ(x)) for x in args))
        if self.calls.setdefault(name, sig) != sig:
            raise ValueError(f'inconsistent signature: {name}')
        self.emit(name)

    def conditional(self, args, action):
        alt, end = self.label(), self.label()
        self.expr(args[0])
        self.emit('bz:' + alt)
        action(args[1])
        if len(args) == 3:
            self.emit('br:' + end, alt + ':')
            action(args[2])
            self.emit(end + ':')
        else:
            self.emit(alt + ':')

    def declare(self, n):
        key, t, init = n['id'], typ(n), children(n)
        self.names[key] = n['name']
        if n.get('storageClass') == 'static':
            if '[' not in t or 'const' not in n['type']['qualType']:
                raise ValueError('unexpected static local')
            r = n['range']
            # Multiple declarators can share a single static declaration.
            table = self.source[r['begin']['offset']:r['end']['offset'] + 1].decode() + ';'
            if self.tables and table.startswith(self.tables[-1][:-1] + ','):
                self.tables.pop()
            self.tables.append(table)
        elif m := re.fullmatch(r'(?:f32|int)\[(\d+)\]', t):
            length = int(m[1])
            self.arrays[key] = self.array_base
            if init:
                if not re.fullmatch(rb'\{\s*0\s*\}', self.source[init[0]['range']['begin']['offset']:
                                                                init[0]['range']['end']['offset'] + 1]):
                    raise ValueError('only zero array initializers supported')
                for j in range(length):
                    self.emit('a' + str(self.array_base + j), '#0', '!f')
            self.array_base += length
            self.scratch = max(self.scratch, self.array_base)
        else:
            cell(t)
            slot = self.slot(key)
            if init:
                self.expr(init[0])
                self.emit('l!' + slot)

    def switch(self, args):
        end = self.label()
        slot = self.slot(end)
        self.expr(args[0])
        self.emit('l!' + slot)
        self.breaks.append(end)
        body, default = [], end
        for n in children(args[1]):
            while n['kind'] in ('CaseStmt', 'DefaultStmt'):
                label = self.label()
                if n['kind'] == 'DefaultStmt':
                    default = label
                else:
                    self.emit('l@' + slot)
                    self.expr(children(n)[0])
                    self.emit('<>', 'bz:' + label)
                body.append(label + ':')
                n = children(n)[-1]
            body.append(n)
        self.emit('br:' + default)
        for item in body:
            if isinstance(item, str):
                self.emit(item)
            else:
                self.statement(item)
        self.emit(self.breaks.pop() + ':')

    def statement(self, n):
        k, args, op = n['kind'], children(n), n.get('opcode')
        # Anchor source comments to emitted tokens, not final byte offsets:
        # branch relaxation and instruction fusion change those offsets.
        begin = n.get('range', {}).get('begin', {})
        if 'offset' in begin and k not in ('CompoundStmt', 'DeclStmt'):
            self.statements.setdefault(len(self.words), begin['offset'])
        if k in ('CompoundStmt', 'DeclStmt') or op == ',':
            base = self.array_base
            for arg in args:
                self.statement(arg)
            if k == 'CompoundStmt':
                self.array_base = base
        elif k == 'VarDecl':
            self.declare(n)
        elif k == 'IfStmt':
            self.conditional(args, self.statement)
        elif k == 'SwitchStmt':
            self.switch(args)
        elif k == 'WhileStmt':
            top, end = self.label(), self.label()
            self.breaks.append(end)
            self.continues.append(top)
            self.emit(top + ':')
            self.expr(args[0])
            self.emit('bz:' + end)
            self.statement(args[1])
            self.emit('br:' + self.continues.pop(), self.breaks.pop() + ':')
        elif k == 'ForStmt':
            init, _, cond, inc, body = args
            top, cont, end = self.label(), self.label(), self.label()
            self.breaks.append(end)
            self.continues.append(cont)
            if init:
                self.statement(init)
            self.emit(top + ':')
            if cond:
                self.expr(cond)
                self.emit('bz:' + end)
            self.statement(body)
            self.emit(self.continues.pop() + ':')
            if inc:
                self.statement(inc)
            self.emit('br:' + top, self.breaks.pop() + ':')
        elif k == 'BreakStmt':
            self.emit('br:' + self.breaks[-1])
        elif k == 'ContinueStmt':
            self.emit('br:' + self.continues[-1])
        elif k == 'DoStmt' and self.source[n['range']['begin']['expansionLoc']['offset']:].startswith(b'G_POLL()'):
            self.call('G_POLL', '', [])
        elif op == '=' or k == 'CompoundAssignOperator':
            self.assign(*args, op, False)
        elif op in ('++', '--'):
            self.assign(args[0], {'kind': 'IntegerLiteral', 'type': {'qualType': 'int'}, 'value': '1'}, op[0] + '=', False)
        elif k == 'ReturnStmt' and not args and self.exit:
            self.emit('br:' + self.exit)
        elif k == 'CStyleCastExpr' and n['castKind'] == 'ToVoid' and self.source[n['range']['begin']['offset']:].startswith(b'(void)edge;'):
            pass
        elif k == 'CallExpr':
            self.expr(n)
            if typ(n) != 'void':
                self.emit('drop')
        else:
            raise ValueError(f'unhandled statement {k} {op} at {n["range"]}')


def dispatch(name, calls, shared):
    lines = [f'{"" if shared else "static "}SMALL void {name}(unsigned id, ArtCell *s)', '{', '    switch (id) {']
    for i, (fn, (ret, args)) in enumerate(calls.items()):
        params = ', '.join(f's[{j}].{field}' for j, field in enumerate(args))
        value = f'{fn}({params})' if fn != 'machine_bytes' else 'sizeof M'
        if ret:
            value = f's[0].{ret} = ' + ('(void *)' if ret == 'p' else '') + value
        lines.append(f'    case {i}: {value}; break;')
    if not shared:
        lines.append(f'    default: art_builtin(id - {len(calls)}, s); break;')
    return lines + ['    }', '}']


def listing(d):
    """Keep the optimized tokens intact; add a source map for human readers."""
    yield f'\\ {d.module.upper()} — generated from core/inst_{d.module}.c. Edit that source, not this listing.'
    yield '\\ l@ / l! read and write a numbered local. g addresses a global. a addresses scratch.'
    for entries in ([f'g{i}={name}' for name, i in d.globals.items()],
                    [f'l{i}={name}' for i, name in sorted(d.slots.items())]):
        for line in textwrap.wrap(' '.join(entries), 94, break_long_words=False):
            yield '\\ ' + line
    starts = list(d.entries) + [len(d.words)]
    for start, end in zip(starts, starts[1:]):
        fn = d.entries[start]
        args = [p.get('name', 'arg') for p in children(fn) if p['kind'] == 'ParmVarDecl']
        yield ''
        yield f"\\ {fn['name']}({', '.join(args)}) — source line {fn['loc']['line']}; arguments already in locals or Vis."
        first = fn['loc']['offset']
        last = fn['range']['end']['offset']
        notes = {}
        for match in re.finditer(rb'/\*(.*?)\*/', d.source[first:last], re.S):
            position = first + match.start()
            pc = next((i for i, offset in d.statements.items()
                       if start <= i < end and offset >= position), end)
            note = re.sub(r'\n\s*\* ?', ' ', match[1].decode())
            notes.setdefault(pc, []).append(' '.join(note.split()))
        cursor = start
        for pc in sorted(set(notes) | {end}):
            yield from textwrap.wrap(' '.join(d.words[cursor:pc]), 96, break_long_words=False, break_on_hyphens=False)
            for note in notes.get(pc, []):
                for line in textwrap.wrap(note, 92):
                    yield '\\ ' + line
            cursor = pc


def generate(draws):
    from artforth import assemble
    shared = {}
    for draw in draws:
        for fn, sig in draw.calls.items():
            if fn in COMMON or fn.startswith('g_'):
                if shared.setdefault(fn, sig) != sig:
                    raise ValueError(fn)
    banner = '/* Generated by tools/compile_art.py. Edit the native draw routine, then regenerate. */'
    yield 'builtins.inc', [banner, *dispatch('art_builtin', shared, True)]
    peaks = [1] * 4
    layouts = []
    for d in draws:
        local = {k: v for k, v in d.calls.items() if k not in shared}
        natives = {fn: (len(args), int(bool(ret))) for fn, (ret, args) in (local | shared).items()}
        code, depth, ret = assemble(d.words, natives)
        peaks = list(map(max, peaks, [len(d.locals), d.scratch, depth, ret]))
        layouts.append((d.module, len(d.locals), d.scratch, depth, ret))
        print(f'{d.module}: {len(code)} B, stack {depth}/{ret}, locals {len(d.locals)}, scratch {d.scratch}')
        lines = [banner, f'/* core/inst_{d.module}.c: {d.module}_draw(Vis); {len(code)} flash bytes, peak {depth} cells / {ret} returns.',
                 ' * Forth helpers: ' + (', '.join(d.params) or 'none') + '.',
                 ' * Native calls below consume arguments in stack order. See --listing for named slots. */',
                 '#include "../artforth.h"', 'void art_builtin(unsigned, ArtCell *);',
                 *dispatch('art_native', local, False), f'static void {d.module}_draw(const Vis *vis)', '{']
        lines += ['    ' + line for line in d.tables]
        lines.append('    static void *const globals[] = {')
        lines += [f'        (void *)&{name},' for name in d.globals]
        lines += ['    };', '#ifdef G1_SYSTEM',
                  f'    const uint8_t *code = g1_forth_file(SYS_{d.module.upper()});',
                  '    if (!code) return;', '#else', '    static const uint8_t code[] = {']
        for start in range(0, len(code), 16):
            lines.append('        ' + ','.join(map(str, code[start:start+16])) + ',')
        lines += ['    };', '#endif', f'    ART_INVOKE({d.module}, code, vis, globals, art_native);', '}']
        yield d.module + '.inc', lines
    import panel_forth
    yield from panel_forth.policy(ROOT / 'core/forth')
    for name, lines, limits in panel_forth.generate(ROOT / 'core/forth', shared, dispatch):
        peaks = list(map(max, peaks, limits))
        if name == 'transport.inc':
            layouts.append(('transport', *limits))
        yield name, lines
    yield 'limits.inc', [banner] + [f'#define ART_{k} {v}' for k, v in
                                    zip(('LOCALS', 'SCRATCH', 'DATA', 'RETURN'), peaks)] + [
        '#define ART_LAYOUTS(X) \\',
        ' \\\n'.join(f'    X({name}, {n}, {max(1, scratch)}, {depth}, {max(1, ret)})'
                     for name, n, scratch, depth, ret in layouts)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='fail on stale generated files')
    parser.add_argument('--listing', type=Path, help='also dump the intermediate Forth programs')
    args = parser.parse_args()
    dest = ROOT / 'core/forth'
    dest.mkdir(exist_ok=True)

    def output(name, lines):
        path, text = dest / name, '\n'.join(lines) + '\n'
        if args.check:
            if not path.exists() or path.read_text() != text:
                raise SystemExit(f'Stale {path}: run python3 tools/compile_art.py')
        else:
            path.write_text(text)

    # Clang must see the same assets as the native bindings.
    output('paths.inc', bard_paths())
    draws = [Draw(m) for m in MODULES]
    if args.listing:
        args.listing.mkdir(parents=True, exist_ok=True)
        for d in draws:
            (args.listing / (d.module + '.fs')).write_text('\n'.join(listing(d)) + '\n')
    for name, lines in generate(draws):
        output(name, lines)


if __name__ == '__main__':
    main()
