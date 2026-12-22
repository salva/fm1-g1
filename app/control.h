/* Opt-in host only. The supervisor owns physical leases; the compiled
 * program chooses when to acquire and retire its child. No worker borrows
 * these cells: notices and storage requests are copied at the boundary. */
#include "rtos/arena.h"
#include "../core/artcell.h"
#include "control_image.h"

static struct {
    Arena arena;
    ArenaGrant grants[2];
    ArenaId root, child;
    uint32_t keys, buttons, now;
    int32_t delta[NE];
    unsigned consume, cancel, fault, drained, restarted;
    /* Host stand-in for linker bounds. Only committed intervals count as
     * live storage. This array is never part of a device build. */
    unsigned char span[8192];
} turn;

static void control_boot(void)
{
    memset(&turn, 0, sizeof turn);
    if (arena_init(&turn.arena, turn.span, sizeof turn.span, turn.grants, 2, NULL, 0))
        turn.root = arena_open(&turn.arena, 0, CONTROL_ROOT_CELLS * 4, 4);
    turn.fault = !turn.root;
}

static uint32_t control_cell(ArenaId id, unsigned field, int write, uint32_t value)
{
    uint32_t result = 0;
    void *p = arena_at(&turn.arena, id, field * 4u, sizeof result);
    if (!p) turn.fault = 1;
    else if (write) memcpy(p, &value, sizeof value);
    else memcpy(&result, p, sizeof result);
    return result;
}

/* Debugger/host observability only. A retired page has no field storage. */
static unsigned control_observe(unsigned confirmation)
{
    return turn.child ? control_cell(turn.child, confirmation ? CF_CONFIRM : CF_SLOT, 0, 0) : 0;
}

static void control_notice(unsigned number, unsigned text)
{
    if (text >= sizeof control_text / sizeof control_text[0] || number > 99) {
        turn.fault = 1;
        return;
    }
    if (!number) h1_toast(control_text[text]);
    else {
        char line[17];
        snprintf(line, sizeof line, "%02u %.13s", number, control_text[text]);
        h1_toast(line);
    }
}

static void control_word(unsigned word, ArtCell *s)
{
#define FIELD(owner, name) \
    case CW_##name##_GET: s->u = control_cell(turn.owner, CF_##name, 0, 0); break; \
    case CW_##name##_SET: control_cell(turn.owner, CF_##name, 1, s->u); break
    switch (word) {
    FIELD(root, GATE);
    FIELD(root, TICKET);
    FIELD(root, WAITING_SLOT);
    FIELD(child, SLOT);
    FIELD(child, CONFIRM);
    FIELD(child, CONFIRMED_AT);
    FIELD(child, VERSION);
    case CW_KEYS: s->u = turn.keys; break;
    case CW_PREV_KEYS: s->u = keys_was; break;
    case CW_BUTTONS: s->u = turn.buttons; break;
    case CW_PREV_BUTTONS: s->u = btn_was; break;
    case CW_DELTA: s->i = turn.delta[EN_SELECT]; break;
    case CW_NOW: s->u = turn.now; break;
    case CW_BUSY_Q: s->u = work_busy() || h1_voices_active() || !h1_loop_quiet(); break;
    case CW_BLOCKED_Q: s->u = !!fs.blocked; break;
    case CW_ACTIVE_Q: s->u = !!turn.child; break;
    case CW_PENDING_Q: s->u = project_save || control_result.ticket; break;
    case CW_OPEN_CHILD:
        if (turn.child) { turn.fault = 1; break; }
        turn.child = arena_open(&turn.arena, turn.root, 4 * CONTROL_CHILD_CELLS, 4);
        s->u = !!turn.child;
        break;
    case CW_CLOSE_CHILD:
        if (!arena_close(&turn.arena, turn.child)) turn.fault = 1;
        turn.child = 0;
        break;
    case CW_CONSUME: turn.consume = 1; break;
    case CW_FAULT: turn.fault = 1; break;
    case CW_CANCEL_EDIT: turn.cancel = 1; break;
    case CW_RETRY_SAVE: storage.retry = 1; break;
    case CW_EXISTS_Q:
    case CW_REVISION:
        if (s->u < 1 || s->u > 32) { turn.fault = 1; break; }
        s->u = word == CW_EXISTS_Q ? (unsigned)project_exists(s->u) : control_revision(s->u);
        break;
    case CW_SUBMIT: s->u = control_submit(s[0].u, s[1].u, s[2].u); break;
    case CW_VALID_Q: s->u = !!s->u; break;
    case CW_RESULT_Q: s->u = !!control_result.ticket; break;
    case CW_RESULT_TICKET: s->u = control_result.ticket; break;
    case CW_RESULT_OP: s->u = control_result.op; break;
    case CW_RESULT_STATUS: s->u = control_result.status; break;
    case CW_WORK_DURABLE_Q: s->u = !!control_result.durable; break;
    case CW_ACK:
        if (!control_ack(s->u)) turn.fault = 1;
        else control_cell(turn.root, CF_TICKET, 1, 0);
        break;
    case CW_NOTICE: control_notice(0, s->u); break;
    case CW_NUMBERED_NOTICE: control_notice(s[0].u, s[1].u); break;
    default: turn.fault = 1;
    }
#undef FIELD
}

/* Unconverted panel adapter. Capture all deltas once, even if the
 * program takes ownership of this sample. */
static void control_panel(void)
{
    if (turn.cancel) h1_cancel_edit();
    if (!turn.consume) {
        for (unsigned k = 0; k < NKEYS; k++)
            if ((turn.keys ^ keys_was) >> k & 1u) h1_key(k, turn.keys >> k & 1u);
        for (unsigned k = 0; k < NB; k++)
            if ((turn.buttons ^ btn_was) >> k & 1u) h1_button(k, turn.buttons >> k & 1u);
        for (unsigned k = 0; k < NE; k++)
            if (turn.delta[k]) {
                g1_activity = turn.now;
                h1_encoder(k, turn.delta[k]);
            }
    }
    keys_was = turn.keys;
    btn_was = turn.buttons;
}

static void control_actions(const uint8_t *actions, unsigned count, unsigned frame, unsigned *fuel)
{
    ArtCell data[CONTROL_DATA];
    const uint8_t *ret[CONTROL_RET];
    for (unsigned i = 0; i < count && !turn.fault; i++) {
        if (!*fuel) { turn.fault = 1; break; }
        --*fuel;
        switch (actions[i]) {
        case CA_TICK:
            if (turn.now != input_ms) h1_control_tick(input_ms = turn.now);
            if (turn.keys != keys_was || turn.buttons != btn_was) g1_activity = turn.now;
            break;
        case CA_ENCODERS:
            for (unsigned k = 0; k < NE; k++) turn.delta[k] = plat_enc(k);
            break;
        case CA_DISPATCH:
        case CA_FINISH:
            if (!control_run(actions[i] == CA_DISPATCH ? control_dispatch : control_finish,
                             control_word, data, ret, fuel, &turn.fault)) turn.fault = 1;
            break;
        case CA_PANEL: control_panel(); break;
        case CA_MIDI: midi_in(); break;
        case CA_MASTER:
            if (frame) h1_master((int)(plat_master() * 1000u / 4096u));
            break;
        case CA_RENDER: return; /* simulator drain outside both roots */
        case CA_FEEDBACK: control_feedback(); break;
        case CA_STORAGE: work_service(); break;
        default: turn.fault = 1;
        }
    }
}

static void control_turn(unsigned frame, uint32_t keys, uint32_t btn, uint32_t now)
{
    unsigned fuel = CONTROL_FUEL;
    if (fuel < CONTROL_FUEL) turn.fault = 1;
    turn.keys = keys;
    turn.buttons = btn;
    turn.now = now;
    turn.consume = turn.cancel = 0;
    control_actions(control_scan, sizeof control_scan, frame, &fuel);
    if (!turn.fault && frame) render_request();
    control_actions(control_resume, sizeof control_resume, frame, &fuel);
    if (turn.fault) {
        if (!turn.drained) {
            turn.drained = 1;
            arena_close(&turn.arena, turn.root);
            turn.root = turn.child = 0;
            h1_control_fault();
        }
        keys_was = keys;
        btn_was = btn;
        discard_midi();
        control_drain();
    }
    if (!turn.restarted && control_restart_due()) {
        turn.restarted = 1;
        service_restart();
    }
}
