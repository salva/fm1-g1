"""Compile the closed, typed host Control profile to an ArtForth header."""
import argparse
from pathlib import Path
import re
import sys

from artforth import OPS, assemble

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'app'))
import control_spec as spec


ACTIONS = sum(spec.ROOTS.values(), ())
HOST_TURN_LIMIT = 512  # Independent of the generated image's fuel reservation.
TYPES = {'u', 'flag', 'ms', 'ticket', 'text'}
RESERVED = (set(OPS) | set(spec.WORDS) | set(spec.CONSTANTS) | set(ACTIONS)
            | {'if', 'else', 'then', 'elapsed', 'true', 'false'})
TOKEN = re.compile(r'("[ -!#-~]{0,16}"|[!#-~]+)(?=[ \t\r]|$)')


def tokens(source):
    for number, line in enumerate(source.split('\n'), 1):
        pos = 0
        while pos < len(line):
            if line[pos] in ' \t\r':
                pos += 1
                continue
            if line[pos] == '\\':
                break
            match = TOKEN.match(line, pos)
            if not match:
                raise ValueError(f'line {number}: invalid token or string')
            yield match[0]
            pos = match.end()


def definitions(source):
    stream = iter(tokens(source))
    for start in stream:
        name = next(stream, '')
        if start != ':' or not re.fullmatch(r'[A-Za-z][A-Za-z0-9.-]*\??', name):
            raise ValueError(f'expected : name, got {start} {name}')
        if next(stream, '') != '(':
            raise ValueError(f'{name}: missing stack declaration')
        inputs, outputs = [], []
        dest = inputs
        for token in stream:
            if token == '--' and dest is inputs:
                dest = outputs
            elif token == ')' and dest is outputs:
                break
            elif token in TYPES:
                dest.append(token)
            else:
                raise ValueError(f'{name}: invalid stack declaration at {token}')
        else:
            raise ValueError(f'{name}: unfinished stack declaration')
        body = []
        for token in stream:
            if token == ';':
                break
            body.append(token)
        else:
            raise ValueError(f'{name}: missing ;')
        yield name, (tuple(inputs), tuple(outputs)), body


def instruction(word, stack, effects, texts):
    """Return only trusted assembler tokens and concrete typed effects."""
    if word in effects:
        return word, *effects[word]
    if word in spec.CONSTANTS:
        return f'#{spec.CONSTANTS[word]}', (), ('u',)
    if word.isdecimal():
        return f'#{int(word)}', (), ('u',)
    if word.startswith('"'):
        index = texts.setdefault(word[1:-1], len(texts))
        return f'#{index}', (), ('text',)
    if word in ('true', 'false'):
        return ('#1' if word == 'true' else '#0'), (), ('flag',)
    if word == 'elapsed':
        return '-', ('ms', 'ms'), ('u',)
    if word in ('+', '-', '<', '>', 'u>'):
        return word, ('u', 'u'), ('u' if word in ('+', '-') else 'flag',)
    if stack:
        top = stack[-1]
        if word == 'dup':
            return word, (top,), (top, top)
        if word == 'drop':
            return word, (top,), ()
        if word in ('swap', 'over') and len(stack) >= 2:
            pair = tuple(stack[-2:])
            return word, pair, pair[::-1] if word == 'swap' else pair + pair[:1]
        if word in ('=', '<>'):
            return word, (top, top), ('flag',)
        if top in ('u', 'flag'):
            if word == '0=':
                return word, (top,), ('flag',)
            if word in ('and', 'or', 'xor'):
                return word, (top, top), (top,)
    raise ValueError(f'invalid word {word} on stack {stack}')


def lower(body, effect, effects, costs, texts):
    stack = list(effect[0])
    code, blocks = [], []
    fuel = 0
    for i, word in enumerate(body):
        label = f'L{i}'
        if word == 'if':
            if not stack or stack.pop() != 'flag':
                raise ValueError('if requires flag')
            code.append('bz:' + label)
            fuel += 1
            blocks.append((label, stack.copy(), fuel, None))
        elif word in ('else', 'then'):
            if not blocks:
                raise ValueError(f'unmatched {word}')
            target, other, start, taken = blocks.pop()
            if word == 'else':
                if taken is not None:
                    raise ValueError('duplicate else')
                code.append('br:' + label)
                blocks.append((label, stack, start, fuel + 1))
                stack, fuel = other, start
            else:
                if stack != other:
                    raise ValueError(f'incompatible branch stacks {stack} and {other}')
                fuel = max(fuel, start if taken is None else taken)
            code.append(target + ':')
        else:
            op, args, results = instruction(word, stack, effects, texts)
            if args:
                if tuple(stack[-len(args):]) != args:
                    raise ValueError(f'{word} requires {args}, got stack {stack}')
                del stack[-len(args):]
            stack.extend(results)
            # The only fusible pair in this vocabulary is #1 + (INC).
            if not (op == '+' and code[-1:] == ['#1']):
                fuel += 1 + costs.get(word, 0)
            code.append(op)
    if blocks:
        raise ValueError('unfinished if')
    if tuple(stack) != effect[1]:
        raise ValueError(f'expected {effect[1]}, got {stack}')
    return code, fuel + 1  # RET


def arities(effects):
    return {name: (len(args), len(results)) for name, (args, results) in effects.items()}


def entry_names(entry, bodies):
    # Calls only target earlier definitions, so one reverse pass closes the graph.
    needed = {entry}
    for name in reversed(bodies):
        if name in needed:
            needed.update(token for token in bodies[name] if token in bodies)
    return [name for name in bodies if name in needed]


def compile_source(source):
    spec.validate()
    effects = dict(spec.WORDS)
    costs, texts, roots = {}, {}, set()
    bodies = {}
    for name, effect, body in definitions(source):
        if name in roots or name in costs:
            raise ValueError(f'duplicate definition: {name}')
        if name in spec.ROOTS:
            if any(effect) or tuple(body) != spec.ROOTS[name]:
                raise ValueError(f'{name}: invalid action sequence or effect')
            roots.add(name)
            continue
        if name in spec.ENTRIES:
            if any(effect):
                raise ValueError(f'{name}: entry must have empty effect')
        elif name in RESERVED:
            raise ValueError(f'reserved word: {name}')
        try:
            code, costs[name] = lower(body, effect, effects, costs, texts)
        except ValueError as exc:
            raise ValueError(f'{name}: {exc}') from exc
        bodies[name] = code
        if name not in spec.ENTRIES:
            effects[name] = effect
    missing = (spec.ROOTS.keys() - roots) | (set(spec.ENTRIES) - costs.keys())
    if missing:
        raise ValueError(f'missing definitions: {sorted(missing)}')

    lines = ['/* Generated by tools/control_forth.py. */', '#pragma once', '#include <stdint.h>']
    for prefix, names in [('CW', spec.WORDS), ('CF', spec.ROOT), ('CF', spec.CHILD), ('CA', ACTIONS)]:
        lines.append('enum {')
        lines.extend(f'    {prefix}_{spec.ident(name)} = {i},' for i, name in enumerate(names))
        lines.append('};')
    for name, actions in spec.ROOTS.items():
        array = name.split('.')[1].split('-')[0]
        ids = ', '.join('CA_' + spec.ident(action) for action in actions)
        lines.append(f'static const uint8_t control_{array}[] = {{ {ids} }};')

    fuel = len(ACTIONS)
    data = ret = 1
    declared = arities({name: effects.get(name, ((), ())) for name in costs})
    natives = arities(spec.WORDS)

    def image(names, entry):
        words = []
        for name in names:
            words.extend([':', name, *bodies[name], ';'])
        return assemble(words + [entry], natives, {name: declared[name] for name in names})

    # Retain assembler checks (including literal, stack and layout limits)
    # even for definitions unreachable from either entry.
    image(bodies, spec.ENTRIES[0])
    for entry in spec.ENTRIES:
        code, d, r = image(entry_names(entry, bodies), entry)
        data, ret = max(data, d), max(ret, r)
        fuel += costs[entry] + 2  # main CALL and STOP
        lines.append(f'static const uint8_t control_{entry}[] = {{')
        lines.extend('    ' + ','.join(code[i:i+16]) + ',' for i in range(0, len(code), 16))
        lines.append('};')
    if fuel > HOST_TURN_LIMIT:
        raise ValueError(f'turn fuel {fuel} exceeds host limit {HOST_TURN_LIMIT}')
    lines.append('static const char *const control_text[] = {')
    for text in texts or ['']:
        escaped = text.replace('\\', '\\\\').replace('?', '\\?')
        lines.append(f'    "{escaped}",')
    lines.extend(['};', f'#define CONTROL_ROOT_CELLS {len(spec.ROOT)}',
                  f'#define CONTROL_CHILD_CELLS {len(spec.CHILD)}',
                  f'#define CONTROL_DATA {data}', f'#define CONTROL_RET {ret}',
                  f'#define CONTROL_FUEL {fuel}u'])
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    try:
        header = compile_source(args.source.read_text(encoding='ascii'))
        args.output.write_text(header, encoding='ascii')
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
