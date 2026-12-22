"""Assemble trusted, whitespace-tokenized animation programs for core/artforth.c.

Definitions precede main; forward calls are OK, recursion isn't. Labels are
body-local. Unless given a declared effect, each reachable exit preserves
entry depth: e.g. `: sq dup * ;` requires one input and replaces it.
Main enters and exits empty. Slots and scratch are
shared, not call frames. Only depths are checked: types, initialization,
addresses, C expressions and valid C arithmetic operands are the producer's job.
"""
from itertools import accumulate
import re


# Opcodes in VM order. Internal names start with '.'.
OPS = {name: i for i, name in enumerate("""
    .stop .ret .call .br .bz .byte .short .high .long .get .set .global .scratch vis .offset .index
    @i !i @b !b @s @p !p dup drop swap over
    f+ f- f* f/ fneg f< f> f<= f>= f= f<> i>f u>f f>i f>u
    + - * / mod u/ umod negate < > <= >= = <> u< u> 0= and or xor lshift rshift
    idx4 idx1 .load4 .load1 .muladd .mulsub .field .inc .address @h !h null .native .offset8 .field8
""".split())}
OPS.update({'@f': OPS['@i'], '!f': OPS['!i'], '!s': OPS['!b']})
OPS.update({'.br8': 254, '.bz8': 255})
# Ranked by occurrence count * bytes saved in bard/cozy/tilt .fs, excluding
# the arithmetic -1..12 encoding. tests/artforth.py checks every VM entry.
LITERALS = (
    0x3f800000, 0x3f000000, 0x3f666666, 0x3f99999a, 0x40000000, 0x3f19999a,
    0x3ecccccd, 0x3fcccccd, 0x40800000, 0x40400000, 0x3e99999a, 0x40a00000,
    0x3f4ccccd, 0x41000000, 0x40e00000, 0x3f333333, 0x40c00000, 0x3fc00000,
    0x43160000, 0x3f59999a, 0x3e4ccccd, 0x43620000, 0x42c40000, 0x41100000,
    0x41c00000, 0x3fb33333, 0x400ccccd, 0x3f0ccccd, 0x41300000, 0x41f00000,
    0x41400000, 0x40200000, 0x3fa66666, 0x41200000, 0x3dcccccd, 0x3e800000,
    0x3f400000, 0x41880000, 0x3eb33333, 0x40266666, 0x41d00000, 0x000000ff,
    0x3ca3d70a, 0x3ee66666, 0x3cf5c28f, 0x41600000, 0x434f0000, 0x3fe66666,
    0x42a40000, 0x41700000, 0x41a00000, 0x4059999a, 0x41800000, 0x3f733333,
    0x3ebd70a4, 0x43700000, 0x43300000, 0x434d0000, 0x42b80000, 0x3df5c28f,
)
SPECIAL = {n: 194 + i for i, n in enumerate(LITERALS)}
SPECIAL.update({n & 0xffffffff: 161 + n for n in range(-1, 13)})


def _bytes(n, size):
    return [(n >> (8 * i)) & 255 for i in range(size)]


def _literal(n):
    if not -(1 << 31) <= n < 1 << 32:
        raise ValueError(f'literal out of range: {n}')
    n &= 0xffffffff
    if n in SPECIAL:
        return [SPECIAL[n]]
    if n < 256:
        return [OPS['.byte'], n]
    if n < 65536:
        return [OPS['.short'], *_bytes(n, 2)]
    if not n & 65535:
        return [OPS['.high'], *_bytes(n >> 16, 2)]
    return [OPS['.long'], *_bytes(n, 4)]


def _operand(expr, size):
    limit = 1 << (size * 8)
    if re.fullmatch(r'[+-]?\d+', expr):
        n = int(expr)
        if not 0 <= n < limit:
            raise ValueError(f'operand out of range: {expr}')
        return _bytes(n, size)
    # Layout is target-specific. A negative array bound rejects truncation.
    low = f'((({expr})&255)+0*sizeof(char[(uint32_t)({expr})<{limit}?1:-1]))'
    return [low] if size == 1 else [low, f'(({expr})>>8)']


def _offset(expr, op):
    # These small record layouts fit on host and target. _operand also
    # checks the exact target offset at C compile time, including padding.
    short = expr.startswith(tuple('offsetof(' + name + ',' for name in (
        'VVoice', 'Shape', 'Ghost', 'ArtParticle', 'Ball', 'LavaBlob', 'ArtSpark',
        'Fish', 'Neume', 'TurboObject', 'OrbitFly', 'TwangString', 'UrchinEcho',
        'Rip', 'PlunkRing', 'StringMotion', 'Sky', 'KAlgo', 'FishKind', 'Col')))
    return [OPS[op + ('8' if short else '')], *_operand(expr, 1 if short else 2)]


def _instruction(t):
    """Return encoding, inputs, outputs for a non-control instruction."""
    if t in OPS and not t.startswith('.'):
        if t in ('vis', 'null'):
            return [OPS[t]], 0, 1
        if t.startswith('!'):
            return [OPS[t]], 2, 0
        if t.startswith('@') or t in ('fneg', 'negate', 'i>f', 'u>f', 'f>i', 'f>u', '0='):
            return [OPS[t]], 1, 1
        pop, push = {'dup': (1, 2), 'drop': (1, 0), 'swap': (2, 2), 'over': (2, 3)}.get(t, (2, 1))
        return [OPS[t]], pop, push
    if re.fullmatch(r'#[+-]?\d+', t):
        return _literal(int(t[1:])), 0, 1
    if re.fullmatch(r'#[A-Z][A-Z_0-9]*', t):
        return [OPS['.byte'], *_operand(t[1:], 1)], 0, 1
    m = re.fullmatch(r'(l@|l!|l&|g|a)(\d+)', t)
    if m:
        kind, n = m[1], int(m[2])
        if n > 255:
            raise ValueError(f'slot out of range: {t}')
        op, base, count = {'l@': ('.get', 79, 41), 'l!': ('.set', 120, 24), 'l&': ('.address', 0, 0),
                           'g': ('.global', 144, 16), 'a': ('.scratch', 0, 0)}[kind]
        data = [base + n] if n < count else [OPS[op], n]
        return data, int(kind == 'l!'), int(kind != 'l!')
    if t.startswith('+') and len(t) > 1:
        return _offset(t[1:], '.offset'), 1, 1
    if t.startswith('idx') and len(t) > 3:
        return [OPS['.index'], *_operand(t[3:], 1)], 2, 1
    raise ValueError(f'unknown word: {t}')


PAIRS = {
    ('idx4', '@f'): ('.load4', 2), ('idx4', '@i'): ('.load4', 2),
    ('idx1', '@b'): ('.load1', 2), ('#1', '+'): ('.inc', 1),
    ('f*', 'f+'): ('.muladd', 3), ('f*', 'f-'): ('.mulsub', 3),
}


def _pair(t, following):
    pair = PAIRS.get((t, following))
    if pair:
        op, pop = pair
        return [OPS[op]], pop, 1
    if t.startswith('+') and len(t) > 1 and following in ('@i', '@f'):
        return _offset(t[1:], '.field'), 1, 1


def _scratch(t, index):
    if re.fullmatch(r'a\d+', t) and re.fullmatch(r'#[+-]?\d+', index):
        base, k = int(t[1:]), int(index[1:])
        if base <= 255 and 0 <= base + k <= 255:
            return [OPS['.scratch'], base + k], 0, 1


def _layout(code, branches, calls, starts):
    # Instruction indices stay stable. Start short and widen until every
    # remaining displacement fits, including across other widened branches.
    while True:
        offsets = list(accumulate(map(len, code), initial=0))
        if offsets[-1] > 65536:
            raise ValueError('program exceeds 64 KiB')
        changed = False
        for pc, dest in branches:
            op = code[pc][0]
            if op in (OPS['.br8'], OPS['.bz8']):
                delta = offsets[dest] - offsets[pc + 1]
                if -128 <= delta <= 127:
                    code[pc][1] = delta & 255
                    continue
                op = OPS['.br'] if op == OPS['.br8'] else OPS['.bz']
                changed = True
            code[pc] = [op, *_bytes(offsets[dest], 2)]
        if not changed:
            break
    for pc, name in calls:
        code[pc][1:] = _bytes(offsets[starts[name]], 2)
    return offsets


def assemble(words, natives, effects=None):
    """Return C byte initializers, peak data cells and peak return addresses."""
    effects = effects or {}
    native = {}
    for i, (name, (argc, results)) in enumerate(natives.items()):
        if i > 255 or not 0 <= argc <= 31 or results not in (0, 1):
            raise ValueError(f'invalid native: {name}')
        effect = 2 * argc + results
        native[name] = ([174 + effect, i] if argc <= 9 else [OPS['.native'], effect, i], argc, results)

    bodies = {}
    pos = 0
    while pos < len(words) and words[pos] == ':':
        end = words.index(';', pos + 1)
        if end == pos + 1:
            raise ValueError('missing definition name')
        name = words[pos + 1]
        if name in bodies or name in native or name in OPS:
            raise ValueError(f'duplicate word: {name}')
        bodies[name] = words[pos + 2:end]
        pos = end + 1
    for name, (inputs, outputs) in effects.items():
        if name not in bodies or not (0 <= inputs <= 32 and 0 <= outputs <= 32):
            raise ValueError(f'invalid stack declaration: {name}')

    code, starts, calls, graphs, targets = [], {}, [], {}, []
    for name, body in [(None, words[pos:]), *bodies.items()]:
        starts[name] = len(code)
        labels, branches, graph = {}, [], {}
        graphs[name] = graph
        tokens = enumerate(body)
        for i, t in tokens:
            pc = len(code)
            if t in (':', ';'):
                raise ValueError('definitions must precede main and cannot nest')
            if t.endswith(':'):
                if t[:-1] in labels:
                    raise ValueError(f'duplicate label: {t}')
                labels[t[:-1]] = pc
                continue
            callee = None
            if t in bodies:
                calls.append((pc, t))
                callee = t
                data, pop, push = [OPS['.call'], 0, 0], 0, 0
            elif t.startswith(('bz:', 'br:')):
                branches.append((pc, t[3:]))
                data, pop, push = [OPS['.' + t[:2] + '8'], 0], int(t.startswith('bz:')), 0
            elif t in native:
                data, pop, push = native[t]
            else:
                # Fuse only adjacent source tokens: a label must always remain
                # a branch target, even between otherwise fusible instructions.
                following = body[i + 1] if i + 1 < len(body) else None
                plain = following not in native and following not in bodies
                folded = (plain and i + 2 < len(body) and body[i + 2] == 'idx4'
                          and 'idx4' not in native and _scratch(t, following))
                pair = plain and _pair(t, following)
                if folded:
                    next(tokens)
                    next(tokens)
                    data, pop, push = folded
                elif pair:
                    next(tokens)
                    data, pop, push = pair
                else:
                    data, pop, push = _instruction(t)
            code.append(data)
            graph[pc] = (pop, push, callee, [] if data[0] == OPS['.br8'] else [len(code)])
        graph[len(code)] = (0, 0, None, [])
        code.append([OPS['.stop' if name is None else '.ret']])
        for pc, label in branches:
            if label not in labels:
                raise ValueError(f'unknown label: {label}')
            graph[pc][3].append(labels[label])
            targets.append((pc, labels[label]))
    offsets = _layout(code, targets, calls, starts)

    summaries = {}

    def verify(name, path):
        if name in path:
            raise ValueError(f'recursive word: {name}')
        if len(path) > 32:
            raise ValueError('return stack overflow')
        if name in summaries:
            return summaries[name]
        graph = graphs[name]
        children = {c: verify(c, path + [name]) for _, _, c, _ in graph.values() if c is not None}
        # Depth relative to entry. A negative trough determines required inputs.
        need = peak = returns = 0
        depths = {starts[name]: 0}
        todo = list(depths)
        while todo:
            pc = todo.pop()
            depth = depths[pc]
            pop, push, callee, edges = graph[pc]
            if callee is not None:
                required, extra, nested = children[callee]
                need = max(need, required - depth)
                peak = max(peak, depth + extra)
                returns = max(returns, nested + 1)
                pop, push = effects.get(callee, (0, 0))
            need = max(need, pop - depth)
            depth += push - pop
            peak = max(peak, depth)
            inputs, outputs = effects.get(name, (0, 0))
            if not edges and depth != outputs - inputs:
                raise ValueError(f'wrong stack effect in {name or "main"}: {depth}, expected {outputs-inputs}')
            for dest in edges:
                if dest not in depths:
                    depths[dest] = depth
                    todo.append(dest)
                elif depths[dest] != depth:
                    raise ValueError(f'inconsistent stack at byte {offsets[dest]}')
        if name is None and need:
            raise ValueError('main stack underflow')
        if name in effects and need > inputs:
            raise ValueError(f'underdeclared inputs in {name}')
        if need + peak > 32 or returns > 32:
            raise ValueError(f'stack overflow in {name or "main"}')
        summaries[name] = need, peak, returns
        return summaries[name]

    for name in graphs:
        verify(name, [])
    _, peak, returns = summaries[None]
    return [str(byte) for instruction in code for byte in instruction], peak, returns
