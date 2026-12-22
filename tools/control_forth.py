"""Compile typed Control to a host ArtForth header or a device CTL1 image."""
import argparse
from collections import namedtuple
from pathlib import Path
import re
import struct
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


def checked(body, effect, effects, texts):
    """Yield source word, assembler spelling, retained cells and live cells."""
    stack = list(effect[0])
    blocks = []
    for word in body:
        if word == 'if':
            if not stack or stack.pop() != 'flag':
                raise ValueError('if requires flag')
            blocks.append((stack.copy(), False))
        elif word in ('else', 'then'):
            if not blocks:
                raise ValueError(f'unmatched {word}')
            other, taken = blocks.pop()
            if word == 'else':
                if taken:
                    raise ValueError('duplicate else')
                blocks.append((stack, True))
                stack = other
            elif stack != other:
                raise ValueError(f'incompatible branch stacks {stack} and {other}')
        else:
            op, args, results = instruction(word, stack, effects, texts)
            if args:
                if tuple(stack[-len(args):]) != args:
                    raise ValueError(f'{word} requires {args}, got stack {stack}')
                del stack[-len(args):]
            stack.extend(results)
            yield word, op, len(stack) - len(results), len(stack)
            continue
        yield word, word, len(stack), len(stack)
    if blocks:
        raise ValueError('unfinished if')
    if tuple(stack) != effect[1]:
        raise ValueError(f'expected {effect[1]}, got {stack}')


def lower(body, effect, effects, costs, texts):
    code, blocks = [], []
    fuel = 0
    for i, (word, op, _, _) in enumerate(checked(body, effect, effects, texts)):
        label = f'L{i}'
        if word == 'if':
            code.append('bz:' + label)
            fuel += 1
            blocks.append((label, fuel, None))
        elif word in ('else', 'then'):
            target, start, taken = blocks.pop()
            if word == 'else':
                code.append('br:' + label)
                blocks.append((label, start, fuel + 1))
                fuel = start
            else:
                fuel = max(fuel, start if taken is None else taken)
            code.append(target + ':')
        else:
            # The only fusible pair in this vocabulary is #1 + (INC).
            if not (op == '+' and code[-1:] == ['#1']):
                fuel += 1 + costs.get(word, 0)
            code.append(op)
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


def compile_program(source, backend):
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
            code, costs[name] = backend(body, effect, effects, costs, texts)
        except ValueError as exc:
            raise ValueError(f'{name}: {exc}') from exc
        bodies[name] = code
        if name not in spec.ENTRIES:
            effects[name] = effect
    missing = (spec.ROOTS.keys() - roots) | (set(spec.ENTRIES) - costs.keys())
    if missing:
        raise ValueError(f'missing definitions: {sorted(missing)}')
    return bodies, costs, effects, texts


def abi_lines():
    lines = ['/* Generated by tools/control_forth.py. */', '#pragma once', '#include <stdint.h>']
    for prefix, names in [('CW', spec.WORDS), ('CF', spec.ROOT), ('CF', spec.CHILD), ('CA', ACTIONS)]:
        lines.append('enum {')
        lines.extend(f'    {prefix}_{spec.ident(name)} = {i},' for i, name in enumerate(names))
        lines.append('};')
    for name, actions in spec.ROOTS.items():
        array = name.split('.')[1].split('-')[0]
        ids = ', '.join('CA_' + spec.ident(action) for action in actions)
        lines.append(f'static const uint8_t control_{array}[] = {{ {ids} }};')
    return lines


def compile_source(source):
    bodies, costs, effects, texts = compile_program(source, lower)
    lines = abi_lines()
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


CTL_TAG = {'u': 1, 'flag': 2, 'ms': 3, 'ticket': 4, 'text': 5}
CTL_NATIVE = {word: i for i, word in enumerate(spec.WORDS)}
CTL_OP = {word: i for i, word in enumerate(
    'dup drop swap over + - < > u> = <> 0= and or xor elapsed true false '
    'literal32 if else then'.split(), 64)}
Bounds = namedtuple('Bounds', 'index fuel peak depth')


def vector(types):
    if len(types) > 5:
        raise ValueError('CTL1 signature exceeds five cells')
    value = 0
    for kind in types:
        value = (value << 3) | CTL_TAG[kind]
    return value


def device_header() -> str:
    spec.validate()
    if len(spec.WORDS) > 64:
        raise ValueError('too many CTL1 natives')
    lines = abi_lines()
    lines.append('static const uint16_t ctl_types[][2] = {')
    for args, results in spec.WORDS.values():
        lines.append(f'    {{ {vector(args)}, {vector(results)} }},')
    lines.extend(['};', f'#define CONTROL_ROOT_CELLS {len(spec.ROOT)}',
                  f'#define CONTROL_CHILD_CELLS {len(spec.CHILD)}'])
    return '\n'.join(lines) + '\n'


def lower_device(body, effect, effects, costs, texts):
    if len(costs) >= 64 or len(body) > 255:
        raise ValueError('too many CTL1 definitions or instructions')
    inputs, outputs = map(vector, effect)
    code = bytearray()
    blocks = []
    fuel, peak, depth = 1, len(effect[0]), 1  # Include implicit return and own frame.
    for word, op, retained, live in checked(body, effect, effects, texts):
        fuel += 1
        peak = max(peak, live)
        if word in costs:
            callee = costs[word]
            code.append(128 + callee.index)
            fuel += callee.fuel
            peak = max(peak, retained + callee.peak)
            depth = max(depth, 1 + callee.depth)
        elif word in CTL_NATIVE:
            code.append(CTL_NATIVE[word])
        elif word in CTL_OP:
            code.append(CTL_OP[word])
            if word == 'if':
                if len(blocks) == 8:
                    raise ValueError('CTL1 nesting exceeds eight')
                code.append(0)
                blocks.append((len(code), fuel))
            elif word in ('else', 'then'):
                # Only the true arm executes ELSE; only fallthrough executes THEN.
                base, other = blocks.pop()
                if word == 'else':
                    code.append(0)
                    blocks.append((len(code), fuel))
                    fuel = other
                else:
                    fuel = max(fuel, other)
                code[base - 1] = len(code) - base
        elif word.startswith('"'):
            if len(texts) > 32:
                raise ValueError('too many CTL1 strings')
            code.append(96 + texts[word[1:-1]])
        else:
            value = int(op[1:])
            if not 0 <= value <= 0xffffffff:
                raise ValueError('literal outside uint32')
            if value < 64:
                code.append(192 + value)
            else:
                code.append(CTL_OP['literal32'])
                code.extend(struct.pack('<I', value))
        if len(code) > 255 or peak > 8 or depth > 8 or fuel > 512:
            raise ValueError('CTL1 body, stack, call depth or fuel limit exceeded')
    record = struct.pack('<HHB', inputs, outputs, len(code)) + code
    return record, Bounds(len(costs), fuel, peak, depth)


def compile_device(source: str) -> bytes:
    bodies, costs, _, texts = compile_program(source, lower_device)
    entries = [costs[name] for name in spec.ENTRIES]
    fuel = len(ACTIONS) + sum(entry.fuel for entry in entries)
    if fuel > 512:
        raise ValueError(f'turn fuel {fuel} exceeds CTL1 limit 512')
    header = b'CTL1' + bytes([len(bodies), len(texts), *(entry.index for entry in entries)])
    strings = b''.join(text.encode('ascii').ljust(17, b'\0') for text in texts)
    image = header + b''.join(bodies.values()) + strings
    if len(image) > 4096:
        raise ValueError('CTL1 image exceeds 4096 bytes')
    return image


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
