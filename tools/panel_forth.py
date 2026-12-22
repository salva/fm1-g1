"""Source vocabulary for handwritten panel programs. No C translation.

Expose values rather than addresses. In particular a Control word cannot
address the suspended Render VM, call a graphics primitive or start a loop.
"""
import re
import struct
from artforth import assemble


def lower(source, vocabulary, definitions, control=False):
    words, blocks, slots = [], [], {}
    serial = 0
    for number, line in enumerate(source.splitlines(), 1):
        line = re.sub(r'\([^()]*\)', '', line.partition('\\')[0])
        for token in line.split():
            serial += 1
            label = f'L{serial}'
            if token == 'if':
                words.append('bz:' + label)
                blocks.append(('if', label))
            elif token == 'else' and blocks and blocks[-1][0] == 'if':
                words.extend(['br:' + label, blocks.pop()[1] + ':'])
                blocks.append(('else', label))
            elif token == 'then' and blocks and blocks[-1][0] in ('if', 'else'):
                words.append(blocks.pop()[1] + ':')
            elif token == 'begin' and not control:
                blocks.append(('begin', label))
                words.append(label + ':')
            elif token == 'while' and blocks and blocks[-1][0] == 'begin':
                blocks.append(('while', label))
                words.append('bz:' + label)
            elif token == 'repeat' and blocks and blocks[-1][0] == 'while':
                end = blocks.pop()[1]
                words.extend(['br:' + blocks.pop()[1], end + ':'])
            elif token in vocabulary:
                words.extend(vocabulary[token].split())
            elif re.fullmatch(r'[a-z][a-z0-9-]*[!@]', token):
                slot = slots.setdefault(token[:-1], len(slots))
                words.append('l' + token[-1] + str(slot))
            elif re.fullmatch(r'-?\d+', token):
                words.append('#' + token)
            elif re.fullmatch(r'-?\d+\.\d+', token):
                words.append('#' + str(struct.unpack('<I', struct.pack('<f', float(token)))[0]))
            elif re.fullmatch(r'[A-Z][A-Z_0-9]*', token):
                words.append('#' + token)
            elif token in ': ; dup swap drop over + - * / mod < > <= >= = <> 0= and or xor lshift f+ f- f* f/ f< i>f'.split():
                if blocks and token in (':', ';'):
                    raise ValueError(f'line {number}: unfinished block')
                words.append(token)
            elif token in definitions:
                words.append(token)  # assembler resolves colon definitions
            else:
                raise ValueError(f'line {number}: unexpected {token}')
    if blocks:
        raise ValueError('unfinished block')
    return words, slots


def generate(root, shared, dispatch):
    for name in ('buttons', 'transport'):
        control = name == 'buttons'
        globals_ = []

        def addr(expr):
            if expr not in globals_:
                globals_.append(expr)
            return f'g{globals_.index(expr)}'

        vocab = {key.replace('_', '-'): addr('seq') + f' +offsetof(SeqInfo,{key}) @i'
                 for key in 'mode playing write loop_state loop_pos nsteps per_bar bars at cursor'.split()}
        vocab.update({'page': addr('page') + ' @i', 'seconds': addr('tsec') + ' @f',
                      'fraction': 'fractf'})
        local = {}
        if control:
            vocab.update({'page-button': addr('page_button') + ' swap idx1 @b',
                          'arp?': addr('st.ip') + ' ' + addr('st.inst') + ' @b idxsizeof(InstParams) +offsetof(InstParams,arp) @b',
                          'beat': addr('vis.beat') + ' @f', 'hud?': addr('st.hud') + ' @b',
                          'hold?': addr('st.keys[3]') + ' @b', 'octave': addr('st.octave') + ' @s'})
        else:
            local = {'loop_light': ('', ['i']), 'seq_accent': ('i', ['i']), 'seq_grid_ticks': ('i', [])}
            vocab.update({'layers?': addr('st.seq[6]') + ' @b', 'layer-count': addr('layers_n') + ' @i',
                          'taking?': addr('layer_rec_was') + ' @i',
                          'note?': addr('st.steps') + ' swap idxsizeof(st.steps[0]) @b',
                          'lamp': 'loop_light', 'accent': 'seq_accent', 'grid': 'seq_grid_ticks',
                          'floor': 'ifloor i>f', 'maximum': 'maxf', 'clamp': 'clampf',
                          'disc': 'g_disc', 'line': 'g_line', 'rect': 'g_rect', 'blend': 'g_mode'})
        source = (root / f'{name}.fs').read_text()
        effects = {word: (len(before.split()), len(after.split()))
                   for word, before, after in re.findall(r'^:\s+(\S+)\s+\(([^()]*)--([^()]*)\)', source, re.M)}
        words, slots = lower(source, vocab, effects, control)
        if set(effects) != {words[i+1] for i, w in enumerate(words) if w == ':'}:
            raise ValueError(f'{name}: every definition needs a stack comment')
        natives = {fn: (len(args), int(bool(ret))) for fn, (ret, args) in (local | shared).items()}
        code, depth, ret = assemble(words, natives, effects)
        print(f'{name}: {len(code)} B, stack {depth}/{ret}, locals {len(slots)}')
        lines = [f'/* Generated from {name}.fs by tools/compile_art.py. {len(code)} bytes in XIP flash. */',
                 '#include "../artforth.h"', 'void art_builtin(unsigned, ArtCell *);']
        if control:
            lines += ['uint32_t h1_button_leds(void)', '{']
        else:
            lines += dispatch('transport_native', local, False) + ['static void draw_seq_mark(void)', '{']
        lines += ['    static void *const globals[] = {', *[f'        (void *)&{g},' for g in globals_],
                  '    };', '#ifdef G1_SYSTEM', f'    const uint8_t *code = g1_forth_file(SYS_{name.upper()});',
                  '    if (!code) return 0;' if control else '    if (!code) return;',
                  '#else', '    static const uint8_t code[] = {']
        for i in range(0, len(code), 16):
            lines.append('        ' + ','.join(code[i:i+16]) + ',')
        lines += ['    };', '#endif']
        if control:
            lines += [f'    ArtCell local[{len(slots)}] = {{{{0}}}}, data[{max(depth, 1)}];',
                      f'    const uint8_t *ret[{max(ret, 1)}];',
                      '    panel_run(code, globals, art_builtin, local, data, ret);',
                      f'    return local[{slots["mask"]}].u;']
        else:
            lines.append('    ART_INVOKE(transport, code, NULL, globals, transport_native);')
        yield name + '.inc', lines + ['}'], [len(slots), 0, depth, ret]
