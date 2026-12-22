"""Own staged core/synth.c, including the Render cue handoff to Audio.

View owns picture selection; here cues share the real Control command FIFO.
"""
from collections import deque

from run import replace

# core/internal.h EV_* and synth.c post() word layout
ON, OFF, PANIC, CUE, SUSTAIN = 1, 2, 3, 12, 13
MIDI = 1 << 23


def install(root):
    synth = root / 'core/synth.c'

    def after(anchor, event, fields):
        indent = ' ' * (len(anchor) - len(anchor.lstrip()) or 4)
        replace(synth, anchor, anchor + f'\n{indent}g1_probe("audio.{event}", blkno, {fields});')

    after('    ev_w = nx;', 'post', 'w, e, nx')
    after('        ev_overflows++;', 'overflow', 'w, e, ev_r')
    after('    ev_cut = ev_w + 1u;', 'cut', 'ev_r, ev_w, ev_cut')
    after('        ev_skip = (ev_cut - 1u - ev_r) & 63u;', 'apply', 'ev_r, ev_cut, ev_skip')
    after('    ev_r = ev_w;                                 /* (and whatever the panel had asked for is not done) */',
          'reset', 'ev_r, ev_cut, ev_skip')
    after('        uint32_t e = evq[ev_r];', 'pop', 'ev_r, e, ev_skip')
    after('static void handle(uint32_t e)\n{', 'handle', 'ev_r, e, ev_skip')
    after('static void panic(int from_midi)\n{', 'panic', 'from_midi, ev_r, ev_skip')
    after('static void route(int note, int on, int vel, int from_midi)\n{',
          'note', 'note, on, vel | (from_midi << 8)')
    # cue_start decrements i while finding the segment.
    anchor = '    const uint8_t *p = CUES;'
    replace(synth, anchor, anchor + '\n    const int trace_cue = i;')
    after('    cue_count++;', 'cue', 'trace_cue, cue_count, ev_r')


def verify(records, delayed):
    fifo, expected = deque(), deque()
    read = write = cut = skip = cues = 0
    midi = []
    for row in records:
        event, block, a, b, c = row
        if not event.startswith('audio.'):
            continue
        if expected:
            want = expected.popleft()
            assert row == want, (want, row)
            if event == 'audio.note':
                midi.append(row)
            continue
        if event == 'audio.reset':
            assert (a, b, c) == (write, cut, skip), row
            fifo.clear()
            read, cut, skip = write, 0, 0
        elif event == 'audio.post':
            assert a == write and c == (write + 1) % 64 and c != read, row
            fifo.append((block, b))
            write = c
        elif event == 'audio.cut':
            cut = write + 1
            assert (a, b, c) == (read, write, cut), row
        elif event == 'audio.apply':
            assert cut and (a, b, c) == (read, cut, (cut - 1 - read) % 64), row
            cut, skip = 0, c
            expected.append(('audio.panic', block, 0, read, skip))
        elif event == 'audio.pop':
            assert fifo and not cut and (a, c) == (read, skip), row
            posted, word = fifo.popleft()
            assert posted < block and b == word, (posted, word, row)
            read = (read + 1) % 64
            kind, arg = (word >> 8) & 255, word & 255
            if skip:
                skip -= 1
                if kind in (ON, OFF, SUSTAIN, CUE):
                    continue
            expected.append(('audio.handle', block, read, word, skip))
            if kind == CUE:
                cues += 1
                expected.append(('audio.cue', block, arg, cues, read))
            elif kind == PANIC:
                expected.append(('audio.panic', block, arg & 1, read, skip))
            elif kind in (ON, OFF) and word & MIDI:
                velocity = (word >> 16) & 127 if kind == ON else 0
                expected.append(('audio.note', block, arg, int(kind == ON), 256 | velocity))
        elif event != 'audio.note' or c & 256:
            raise AssertionError(('unexpected audio event', row))

    assert not (fifo or expected or cut or skip), (fifo, expected, cut, skip)
    # Require the MIDI-originated pair at the actual voice/arp router.
    assert [r[2:] for r in midi] == [(60, 1, 256 | 100), (60, 0, 256)], midi
    assert midi[0][1] < midi[1][1], midi
    # COZY's repeated key cue, a channel-filtered CC123 and the emergency
    # USB disconnect cut must actually exercise both command paths.
    observed = [(r[0], r[2]) for r in records if r[0] in ('audio.cue', 'audio.panic')]
    assert observed == [('audio.cue', 4), ('audio.panic', 1), ('audio.panic', 0)], observed
    assert sum(r[0] == 'audio.apply' for r in records) == 1
