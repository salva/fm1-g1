"""Private UI, Render and LCD probes. Control supplies input; Audio owns cues."""
from run import replace


def install(root):
    ui = root/'core/ui.c'
    render = root/'app/rtos/render.h'
    lcd = root/'app/rtos/lcd.h'

    # Sample the actual flags, including edits too young for h1_state_dirty().
    for event, anchor in (
        ('edit', '    dirty_ms = now;'),
        ('save', '            dirty_ms = now - 5000u;'),
    ):
        indent = anchor[:len(anchor) - len(anchor.lstrip())]
        replace(ui, anchor, anchor + f'\n{indent}g1_probe("view.{event}", dirty, save_asked, dirty_ms, now);')
    replace(ui, 'void h1_state_saved(void) { dirty = save_asked = 0; }', '''void h1_state_saved(void) {
    dirty = save_asked = 0;
    g1_probe("view.clear", dirty, save_asked, dirty_ms, now);
}''')
    replace(ui, '    unsigned generation = selection;', '''    unsigned generation = selection;
    g1_probe("view.snapshot", selection, st.inst, page, vrng);''')
    replace(ui, '    g_poll_fn = saved_poll;\n    drawing = 0;', '''    g_poll_fn = saved_poll;
    g1_probe("view.result", selection, frame_ready, vis.fresh, vrng);
    drawing = 0;''')

    replace(render, '    uint32_t start, finish, slice;', '    uint32_t start, finish, slice, yielded;')
    replace(render, '        picture.slice = scan.last;', '''        picture.slice = scan.last;
        picture.yielded = 0;
        g1_probe("view.start", plat_ms(), 0, 0, 0);''')
    replace(render, '    if (US(plat_ticks24() - picture.slice) < 1500u) return;',
            '''    if (!g1_delayed || picture.yielded) return;
    picture.yielded = 1;
    g1_probe("view.pause", plat_ms(), picture.state == DRAWING, 0, 0);''')
    replace(render, '    /* Exclusive drains', '''    g1_probe("view.resume", plat_ms(), picture.state == DRAWING, 0, 0);
    /* Exclusive drains''')
    replace(render, '        picture.state = valid ? READY : FREE;', '''        picture.state = valid ? READY : FREE;
        g1_probe("view.finish", picture.state == READY, picture.yielded,
                 valid ? view_digest(h1_framebuffer(), h1_palette()) : 0, plat_ms());''')
    replace(render, '    picture.state = FREE;\n}', '''    if (picture.state == READY) g1_probe("view.discard", 0, 0, 0, 0);
    picture.state = FREE;
}''')
    replace(render, '    g1_lcd_submit();', '''    g1_probe("view.submit", plat_ms(), 0, 0, 0);
    g1_lcd_submit();''')
    replace(render, '    while (picture.state == DRAWING) g1_pass();\n    publish_ready();\n    g1_lcd_fence();',
            '''    if (!g1_delayed) {
        while (picture.state == DRAWING) g1_pass();
        publish_ready();
        g1_lcd_fence();
    }''')

    # lcd.h precedes render.h in app.c. Hash both indices and palette before
    # submission and independently from the panel after the buffer swap.
    replace(lcd, 'static int lcd_owned;', '''static int lcd_owned;
static uint32_t view_digest(const uint8_t *pixels, const uint16_t *palette)
{
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < H1_FB_BYTES; ++i)
        hash = (hash ^ pixels[i]) * 16777619u;
    for (unsigned i = 0; i < H1_PALETTE_SIZE; ++i)
        hash = (hash ^ palette[i]) * 16777619u;
    return hash;
}''')
    replace(lcd, '        lcd_complete();', '''        lcd_complete();
        g1_probe("view.present", view_digest(h1_panel(), h1_panel_palette()),
                 h1_present_rects(), h1_present_bytes(), h1_present_left());''')


def verify(records, delayed):
    state, edited, asked, traffic, images, overlap = verify_frames(records, delayed)
    # The delayed script can exit while the last LCD lease is outstanding.
    assert state == 'idle' or (delayed and state == 'submitted'), state
    assert edited and asked, (edited, asked)
    assert traffic and len(images) > 1, len(images)
    assert overlap == delayed, 'expected active input during a presented frame suspension'


def verify_frames(records, delayed):
    state = 'idle'
    overlap = edited = asked = traffic = False
    images = set()
    for row in records:
        event, a, b, c, d = row
        if event == 'input.scan' and state == 'paused':
            # The fixed one-pass pause can fall inside a held chord. Require
            # live keys/buttons, not merely an idle Control pass.
            if c or d:
                active = True
        elif event == 'input.turn' and state == 'paused' and c:
            active = True
        elif event == 'view.edit':
            assert a and c == d, row
            edited = True
        elif event == 'view.save':
            assert a and b, row
            asked = True
        elif event == 'view.clear':
            assert not (a or b), row
        elif event == 'view.start':
            assert state == 'idle', (state, row)
            state = 'drawing'
            yielded = active = False
            snapshot = result = None
        elif event == 'view.pause':
            assert delayed and state == 'drawing' and not yielded and b, row
            state = 'paused'
            yielded = True
        elif event == 'view.resume':
            assert state == 'paused' and b, row
            state = 'drawing'
        elif event == 'view.snapshot':
            assert state == 'drawing' and snapshot is None, row
            snapshot = a
        elif event == 'view.result':
            assert state == 'drawing' and snapshot is not None, row
            assert not b or (snapshot == a and not c), row
            result = b
        elif event == 'view.finish':
            assert state == 'drawing' and b == yielded, row
            assert (snapshot is None) == (result is None) and a == (result or 0), row
            state = 'ready' if a else 'idle'
            digest = c
        elif event == 'view.discard':
            assert state == 'ready', row
            state = 'idle'
        elif event == 'view.submit':
            assert state == 'ready', row
            state = 'submitted'
        elif event == 'view.present':
            assert state == 'submitted' and a == digest and not d, row
            images.add(a)
            traffic |= bool(b and c)
            overlap |= active
            state = 'idle'
    return state, edited, asked, traffic, images, overlap
