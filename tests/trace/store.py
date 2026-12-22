"""Storage mailbox and save tokens in the private scheduled host.

Control owns capture, comparison and acknowledgement. Storage owns writes;
the first ordinary save yields with its image frozen while Control edits K1.
The view module owns UI dirty transitions; sample eligibility and SAVE intent
here so the mailbox checks also stand alone.
"""
from run import replace


def install(root):
    core = root/'core/h1.c'
    work = root/'app/work.h'
    storage = root/'app/rtos/storage.h'

    def after(file, anchor, code):
        replace(file, anchor, anchor + '\n' + code)

    after(core, 'static uint32_t loop_saved_gen, loop_given_gen;', """
void trace_k1(const char *event, const uint8_t *image)
{
    const uint8_t *k = &KNOBS_NOW(st.inst)[0];
    g1_probe(event, st.inst, st.ip[st.inst].algo,
             image[k - (const uint8_t *)&st], *k);
}""")
    after(core, 'int h1_loop_copy(uint8_t *dst, uint32_t *size)\n{\n'
          '    loop_given_gen = eng_loop_gen();\n    song_given = song_hash();',
          '    g1_probe("store.token", loop_given_gen, song_given, loop_saved_gen, song_saved);')
    replace(core, 'loop_saved_gen = loop_given_gen; song_saved = song_given; }',
            '''loop_saved_gen = loop_given_gen; song_saved = song_given;
    g1_probe("store.ack", loop_given_gen, song_given, loop_saved_gen, song_saved);
}''')
    after(work, 'static uint32_t work_gen, work_wait;',
          'void trace_k1(const char *, const uint8_t *);')
    candidate = '#define G1_APP_HOST 1' in (root/'app/app.h').read_text()
    initial = 'control_observe(0)' if candidate else 'project'
    after(work, '    work_mount(safe);',
          f'    g1_probe("store.boot", safe, fs.blocked, !!fs.root[FS_WORK], {initial});')
    after(storage, '    storage.size = storage.song_at + song;', """
    g1_probe("store.capture", work_gen, state, loop, song);
    trace_k1("store.k1", (const uint8_t *)work_state);""")
    after(storage, '        storage.retry = 0;\n    }', """
    g1_probe("store.dirty", h1_state_dirty(), h1_state_asked(), h1_loop_dirty(), work_gen);
    g1_probe("store.submit", op, slot, storage.size, storage.asked);""")
    after(storage, 'void g1_storage_task(void *arg)\n{', '    static unsigned holds;')
    after(storage, '        case WORK_SAVE:\n        case WORK_COPY:', """
            if (g1_delayed && storage.op == WORK_SAVE && !(holds & (1u << !!storage.asked))) {
                holds |= 1u << !!storage.asked;
                /* The autosave precedes K1 by ~756 ms. The explicit SAVE
                 * precedes the next turn by at most 40 ms. Cap both waits. */
                uint32_t start = plat_ms(), delay = storage.asked ? 64u : 800u;
                g1_probe("store.hold", storage.op, start, storage.done, storage.durable);
                for (unsigned i = 0; i < 4096 && plat_ms() - start < delay; ++i) g1_pass();
                trace_k1("store.resume", (const uint8_t *)work_state);
            }""")
    after(storage, '    if (!storage.op) return; /* synchronous boot */',
          '    g1_probe("store.checkpoint", storage.op, storage.done, storage.durable, fs.blocked);')
    after(storage, '        storage.status = rc;\n        storage.done = 1;',
          '        g1_probe("store.done", storage.op, storage.status, storage.durable, storage.slots);')
    after(storage, '    int same = storage.durable ? work_compare() : 0;', """
    if (storage.durable) trace_k1("store.live", (const uint8_t *)work_state);
    g1_probe("store.compare", op, same, work_gen, h1_loop_gen());""")
    after(storage, '        h1_state_saved();\n    }', """
    g1_probe("store.outcome", op, h1_state_dirty(), h1_state_asked(), h1_loop_dirty());""")
    if candidate:
        after(root/'app/control.h', '        turn.restarted = 1;',
              '        g1_probe("store.restart", storage.slot, fs.blocked, storage.op, project_save);')
        return
    replace(storage, 'if (rc == FS_OK && op == WORK_LOAD) service_restart();', """
    if (rc == FS_OK && op == WORK_LOAD) {
        g1_probe("store.restart", storage.slot, fs.blocked, storage.op, project_save);
        service_restart();
    }""")


def verify(records, delayed):
    save, copy, load, delete = range(1, 5)
    events = [r for r in records if r[0].startswith('store.') or r[0] == 'input.turn']
    pos = 0

    def take(name):
        nonlocal pos
        assert pos < len(events) and events[pos][0] == name, (pos, name, events[pos:pos+1])
        pos += 1
        return events[pos-1][1:]

    def capture():
        token = take('store.token')
        gen, state, loop, song = take('store.capture')
        assert token[:2] == token[2:] and gen == token[0], token
        k1 = take('store.k1')
        assert k1[2] == k1[3], k1
        return token, k1, 12 + state + loop + song

    def turns(n):
        for _ in range(n):
            assert take('input.turn')[1:] == (3, 1, 0)

    capture()  # synchronous first mount
    assert take('store.boot') == (0, 0, 1, 0)
    # In the original host the LOAD restart can precede the release of
    # EDIT. The rebooted UI sees a new EDIT tap and dirties the project.
    # With async Render, LOAD finishes after release. Record this defect
    # explicitly; do not silently make the autosave optional.
    async_view = delayed and any(r[0] == 'view.start' for r in records)
    restart = next(i for i, r in enumerate(records) if r[0] == 'store.restart')
    scan = next(r for r in records[restart:] if r[0] == 'input.scan')
    assert scan[4] == (0 if async_view else 1 << 4), scan
    operations = [(copy, 0), (load, 0), (delete, 0)]
    if not async_view:
        operations.append((save, 0))
    operations.append((save, 1))
    if delayed:
        operations.append((save, 1))  # retained request after the dirty debounce
    for index, (op, asked) in enumerate(operations):
        durable = op in (copy, save)
        retry = delayed and index == len(operations) - 1
        stale = delayed and op == save and not retry
        if async_view and op == save and not retry:
            turns(3)
        if durable:
            token, k1, size = capture()
            if retry:
                assert k1[:2] == resumed[:2] and k1[3] > resumed[3], (resumed, k1)
        assert take('store.dirty') == (op == save, asked, 0, token[0])
        posted, slot, length, intent = take('store.submit')
        assert (posted, slot, intent) == (op, op != save, asked)
        if durable:
            assert length == size
        if stale:
            active, _, done, written = take('store.hold')
            assert (active, done, written) == (save, 0, 0)
            turns(1)
            resumed = take('store.resume')
            # Same instrument, algorithm and frozen K1 byte; live value moved.
            assert resumed[:3] == k1[:3] and resumed[3] > k1[3], (k1, resumed)

        # COPY publishes its slot only after writing durable work.
        phases = []
        while pos < len(events) and events[pos][0] == 'store.checkpoint':
            active, done, written, blocked = take('store.checkpoint')
            assert (active, done, blocked) == (op, 0, 0)
            if not phases or phases[-1] != written:
                phases.append(written)
        assert phases == ([0, 1] if op == copy else [0]), (op, phases)
        assert take('store.done') == (op, 0, durable, op == copy)
        if durable:
            assert take('store.live') == (resumed if stale else k1)
        compared, same, frozen, current = take('store.compare')
        assert (compared, same) == (op, durable and not stale)
        if durable:
            assert frozen == current == token[0]
        if same:
            assert take('store.ack') == token
        # A stale image must never acknowledge the token or clear SAVE.
        assert take('store.outcome') == (op, 0, stale and asked, 0)
        if op == load:
            assert take('store.restart') == (1, 1, 0, 0)
            assert take('store.boot') == (0, 0, 1, 0)
        if op == save and not retry:
            turns(2 if stale else 3)
    assert pos == len(events), events[pos:pos+1]
