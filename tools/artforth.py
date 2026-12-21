"""Assemble trusted, whitespace-tokenized animation programs for core/artforth.c.

Definitions precede main; forward calls are OK, recursion isn't. Labels are
body-local. Each reachable exit preserves entry depth: e.g. `: sq dup * ;`
requires one input and replaces it. Main enters empty. Slots and scratch are
shared, not call frames. Only depths are checked: types, initialization,
addresses, C expressions and valid C arithmetic operands are the producer's job.
"""
import re


# Opcodes 0..63 in VM order. Internal names start with '.'.
OPS = {name: i for i, name in enumerate("""
    .stop .ret .call .br .bz .byte .short .high .long .get .set .global .scratch vis .offset .index
    @i !i @b !b @s @p !p dup drop swap over
    f+ f- f* f/ fneg f< f> f<= f>= f= f<> i>f u>f f>i f>u
    + - * / mod u/ umod negate < > <= >= = <> u< u> 0= and or xor lshift rshift
""".split())}
OPS.update({'@f': OPS['@i'], '!f': OPS['!i'], '!s': OPS['!b']})
SPECIAL = [0xffffffff, *range(13), 0x3f000000, 0x3f800000]


def _bytes(n, size):
    return [(n >> (8 * i)) & 255 for i in range(size)]


def _literal(n):
    if not -(1 << 31) <= n < 1 << 32:
        raise ValueError(f'literal out of range: {n}')
    n &= 0xffffffff
    if n in SPECIAL:
        return [160 + SPECIAL.index(n)]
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


def _instruction(t, natives):
    """Return encoding, inputs, outputs for a non-control instruction."""
    if t in natives:
        return natives[t]
    if t in OPS and not t.startswith('.'):
        if t == 'vis':
            return [OPS[t]], 0, 1
        if t.startswith('!'):
            return [OPS[t]], 2, 0
        if t.startswith('@') or t in ('fneg', 'negate', 'i>f', 'u>f', 'f>i', 'f>u', '0='):
            return [OPS[t]], 1, 1
        pop, push = {'dup': (1, 2), 'drop': (1, 0), 'swap': (2, 2), 'over': (2, 3)}.get(t, (2, 1))
        return [OPS[t]], pop, push
    if re.fullmatch(r'#[+-]?\d+', t):
        return _literal(int(t[1:])), 0, 1
    m = re.fullmatch(r'(l@|l!|g|a)(\d+)', t)
    if m:
        kind, n = m[1], int(m[2])
        if n > 255:
            raise ValueError(f'slot out of range: {t}')
        op, base, count = {'l@': ('.get', 64, 48), 'l!': ('.set', 112, 32),
                           'g': ('.global', 144, 16), 'a': ('.scratch', 0, 0)}[kind]
        data = [base + n] if n < count else [OPS[op], n]
        return data, int(kind == 'l!'), int(kind != 'l!')
    if t.startswith('+') and len(t) > 1:
        return [OPS['.offset'], *_operand(t[1:], 2)], 1, 1
    if t.startswith('idx') and len(t) > 3:
        return [OPS['.index'], *_operand(t[3:], 1)], 2, 1
    raise ValueError(f'unknown word: {t}')


def assemble(words, natives):
    """Return C byte initializers, peak data cells and peak return addresses."""
    native = {}
    for i, (name, (argc, results)) in enumerate(natives.items()):
        if i > 255 or not 0 <= argc <= 32 or results not in (0, 1):
            raise ValueError(f'invalid native: {name}')
        native[name] = ([176 + 2 * argc + results, i], argc, results)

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

    code, starts, calls, graphs = [], {}, [], {}
    for name, body in [(None, words[pos:]), *bodies.items()]:
        starts[name] = len(code)
        labels, branches, graph = {}, [], {}
        graphs[name] = graph
        for t in body:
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
                data, pop, push = [OPS['.' + t[:2]], 0, 0], int(t.startswith('bz:')), 0
            else:
                data, pop, push = _instruction(t, native)
            code.extend(data)
            graph[pc] = (pop, push, callee, [] if data[0] == OPS['.br'] else [len(code)])
        graph[len(code)] = (0, 0, None, [])
        code.append(OPS['.stop' if name is None else '.ret'])
        for pc, label in branches:
            if label not in labels:
                raise ValueError(f'unknown label: {label}')
            graph[pc][3].append(labels[label])
            code[pc + 1:pc + 3] = _bytes(labels[label], 2)
    if len(code) > 65536:
        raise ValueError('program exceeds 64 KiB')
    for pc, name in calls:
        code[pc + 1:pc + 3] = _bytes(starts[name], 2)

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
            need = max(need, pop - depth)
            depth += push - pop
            peak = max(peak, depth)
            if not edges and depth:
                raise ValueError(f'nonzero stack effect in {name or "main"}: {depth}')
            for dest in edges:
                if dest not in depths:
                    depths[dest] = depth
                    todo.append(dest)
                elif depths[dest] != depth:
                    raise ValueError(f'inconsistent stack at byte {dest}')
        if name is None and need:
            raise ValueError('main stack underflow')
        if need + peak > 32 or returns > 32:
            raise ValueError(f'stack overflow in {name or "main"}')
        summaries[name] = need, peak, returns
        return summaries[name]

    for name in graphs:
        verify(name, [])
    _, peak, returns = summaries[None]
    return list(map(str, code)), peak, returns
