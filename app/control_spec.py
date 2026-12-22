"""Closed host profile. Names and types here are shared by compiler and adapters.

u is a 32-bit bit pattern: + and - wrap, < > are signed, u> unsigned.
delta is the SELECT encoder in two's complement. flags are exactly 0/1.
Only equality compares tickets. elapsed (now then -- u) wraps at 2**32.
"""

ROOT = {'gate': 'flag', 'ticket': 'ticket', 'waiting-slot': 'u'}
CHILD = {'slot': 'u', 'confirm': 'u', 'confirmed-at': 'ms', 'version': 'u'}
CONSTANTS = {
    'EDIT': 1 << 4, 'SAVE': 1 << 7, 'HOME': 1 << 6, 'REC': 1 << 11,
    'COPY': 2, 'LOAD': 3, 'DELETE': 4, 'OK': 0, 'SPACE': 2, 'CANCEL': 5,
}
# The simulator wait is outside both entries. A barrier never invokes an
# adapter from inside execute. Charge one unit per action (even if gated)
# plus a verified upper bound on the instructions run, including STOP.
ROOTS = {
    'app.scan': ('tick', 'encoders', 'dispatch', 'panel', 'midi', 'master', 'render'),
    'app.resume-services': ('feedback', 'storage', 'finish'),
}
ENTRIES = ('dispatch', 'finish')
WORDS = {
    **{k: ((), ('u',)) for k in ('keys', 'prev-keys', 'buttons', 'prev-buttons', 'delta')},
    'now': ((), ('ms',)),
    **{k: ((), ('flag',)) for k in ('busy?', 'blocked?', 'active?', 'pending?', 'open-child', 'result?')},
    **{k: ((), ()) for k in ('close-child', 'cancel-edit', 'retry-save', 'consume', 'fault')},
    'exists?': (('u',), ('flag',)),
    'revision': (('u',), ('u',)),
    'submit': (('u', 'u', 'u'), ('ticket',)),  # op slot revision; zero on refusal
    'valid?': (('ticket',), ('flag',)),
    'result-ticket': ((), ('ticket',)),
    'result-op': ((), ('u',)),
    'result-status': ((), ('u',)),
    'work-durable?': ((), ('flag',)),
    'ack': (('ticket',), ()),  # matching only; clears root ticket, mismatch traps
    'notice': (('text',), ()),
    'numbered-notice': (('u', 'text'), ()),
}
for field, kind in {**ROOT, **CHILD}.items():
    WORDS[field + '@'] = ((), (kind,))
    WORDS[field + '!'] = ((kind,), ())


def ident(name):
    return name.upper().replace('-', '_').replace('?', '_Q').replace('@', '_GET').replace('!', '_SET')


def validate():
    assert not ROOT.keys() & CHILD.keys()
    assert len(WORDS) <= 255 and len({ident(w) for w in WORDS}) == len(WORDS)
    assert not WORDS.keys() & CONSTANTS.keys()
    assert all(ident(w).isidentifier() for w in WORDS)
    for args, results in WORDS.values():
        assert len(args) <= 9 and len(results) <= 1
        assert set(args + results) <= {'u', 'flag', 'ticket', 'text', 'ms'}
    for field in ROOT.keys() | CHILD.keys():
        assert WORDS[field + '@'][1] == WORDS[field + '!'][0]
    actions = sum(ROOTS.values(), ())
    assert len(set(actions)) == len(actions)
    assert actions.index('tick') < actions.index('dispatch') < actions.index('panel')
    assert actions.index('midi') < actions.index('render') < actions.index('storage')
    assert ROOTS['app.scan'][-1] == 'render' and ROOTS['app.resume-services'][-1] == 'finish'
    assert all(actions.count(k) == 1 for k in ENTRIES)
    assert WORDS['submit'][1] == WORDS['ack'][0] == WORDS['result-ticket'][1]
    assert WORDS['submit'][0] == ('u', 'u', 'u')
    assert len({CONSTANTS[k] for k in ('COPY', 'LOAD', 'DELETE')}) == 3


if __name__ == '__main__':
    validate()
    print(f'{len(WORDS)} words, {len(ROOT) + len(CHILD)} fields, {len(ROOTS)} roots')
