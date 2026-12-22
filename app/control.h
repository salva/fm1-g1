/* The supervisor owns physical leases; the compiled
 * program chooses when to acquire and retire its child. No worker borrows
 * these cells: notices and storage requests are copied at the boundary. */
#include "rtos/arena.h"
#if !G1_CTL_VM
#include "../core/artcell.h"
#include "control_image.h"
#endif

static struct {
    Arena arena;
    ArenaGrant grants[2];
    ArenaId root, child;
    uint32_t keys, buttons, now;
    int32_t delta[NE];
    unsigned consume, cancel, fault, drained, restarted;
#if G1_CTL_VM
    uint32_t span[CONTROL_ROOT_CELLS + CONTROL_CHILD_CELLS];
    unsigned enter, release, armed, revision, permit;
    uint32_t armed_at, held_keys, held_buttons, called;
    unsigned calls, notices;
#else
    /* Host stand-in for linker bounds. Only committed intervals count as
     * live storage. This array is never part of a device build. */
    unsigned char span[8192];
#endif
} turn;

static void control_boot(void)
{
    memset(&turn, 0, sizeof turn);
#if G1_CTL_VM
    project = 0;
#endif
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
#if G1_CTL_VM
    const char *label = ctl_text(text);
#else
    const char *label = text < sizeof control_text / sizeof control_text[0] ? control_text[text] : NULL;
#endif
    if (!label || number > 99) {
        turn.fault = 1;
        return;
    }
    if (!number) h1_toast(label);
    else {
        char line[17] = {'0' + number / 10, '0' + number % 10, ' '};
        for (unsigned i = 3; i < 16 && *label; ++i) line[i] = *label++;
        h1_toast(line);
    }
}

#if G1_CTL_VM
static int control_chord(void)
{
    return turn.buttons == ((1u << B_EDIT) | (1u << B_SAVE)) &&
           !(btn_was & ~(1u << B_EDIT)) && !turn.keys && !keys_was;
}

/* Writable child fields are presentation, never authority. Derive a
 * single-use grant from the real panel before dispatch, not from calls
 * made by the program (which could repeat within one sample). */
static void control_authorize(void)
{
    unsigned down = turn.buttons & ~btn_was;
    if (!turn.child) {
        turn.enter = control_chord() && !fs.blocked && !work_busy() &&
                     h1_loop_quiet() && !h1_voices_active();
        return;
    }
    if (turn.release) {
        turn.release = !!(turn.buttons | turn.keys);
        return;
    }
    if (down & (1u << B_HOME)) {
        project = 0;
        return;
    }
    if (!project) return;
    int32_t d = turn.delta[EN_SELECT];
    if (d) {
        int next = (int)project + (d < -31 ? -31 : d > 31 ? 31 : d);
        project = next < 1 ? 1 : next > 32 ? 32 : next;
        turn.armed = 0;
    }
    if (turn.now - turn.armed_at > 3000u || turn.revision != control_revision(project))
        turn.armed = 0;
    unsigned op = down == (1u << B_SAVE) ? WORK_COPY :
                  down == (1u << B_EDIT) ? WORK_LOAD :
                  down == (1u << B_REC) ? WORK_DELETE : WORK_NONE;
    if (!op || work_busy() || h1_voices_active() || !h1_loop_quiet()) return;
    if (!project_exists(project)) {
        turn.armed = 0;
        if (op == WORK_COPY) turn.permit = op;
    } else if (turn.armed == op) {
        turn.permit = op;
        turn.armed = 0;
    } else {
        turn.armed = op;
        turn.armed_at = turn.now;
        turn.revision = control_revision(project);
    }
}
#endif

static void control_word(unsigned word, ArtCell *s)
{
#if G1_CTL_VM
    /* One budget across both entries. Bound even cheap field traffic;
     * reserve two toasts for a pending request and its completion. */
    const uint32_t once = (1u << CW_BUSY_Q) | (1u << CW_OPEN_CHILD) |
        (1u << CW_CLOSE_CHILD) | (1u << CW_CANCEL_EDIT) | (1u << CW_RETRY_SAVE) |
        (1u << CW_SUBMIT) | (1u << CW_ACK);
    uint32_t bit = word < 32 ? (1u << word) & once : 0;
    if (++turn.calls > 64 || (turn.called & bit) ||
        ((word == CW_NOTICE || word == CW_NUMBERED_NOTICE) && ++turn.notices > 2)) {
        turn.fault = 1;
        return;
    }
    turn.called |= bit;
#endif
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
#if G1_CTL_VM
        if (!turn.enter || !turn.consume) { s->u = 0; break; }
        turn.enter = 0;
#endif
        turn.child = arena_open(&turn.arena, turn.root, 4 * CONTROL_CHILD_CELLS, 4);
#if G1_CTL_VM
        if (turn.child) project = turn.release = 1;
#endif
        s->u = !!turn.child;
        break;
    case CW_CLOSE_CHILD:
        if (!arena_close(&turn.arena, turn.child)) turn.fault = 1;
        turn.child = 0;
#if G1_CTL_VM
        project = turn.armed = turn.permit = 0;
#endif
        break;
    case CW_CONSUME: turn.consume = 1; break;
    case CW_FAULT: turn.fault = 1; break;
    case CW_CANCEL_EDIT:
#if G1_CTL_VM
        /* EDIT was delivered before SAVE completed the chord. Even a
         * busy or read-only browser must cancel that pending tap. */
        if (!turn.consume || !control_chord() || !(turn.held_buttons & (1u << B_EDIT))) break;
#endif
        turn.cancel = 1;
        break;
    case CW_RETRY_SAVE:
#if G1_CTL_VM
        if (!(turn.held_buttons & ~turn.buttons & (1u << B_SAVE))) break;
#endif
        storage.retry = 1;
        break;
    case CW_EXISTS_Q:
    case CW_REVISION:
        if (s->u < 1 || s->u > 32) { turn.fault = 1; break; }
        s->u = word == CW_EXISTS_Q ? (unsigned)project_exists(s->u) : control_revision(s->u);
        break;
#if G1_CTL_VM
    case CW_SUBMIT:
        if (!turn.consume || !turn.permit || s->u != turn.permit || s[1].u != project)
            s->u = 0;
        else s->u = control_submit(s->u, project, s[2].u);
        turn.permit = 0;
        break;
#else
    case CW_SUBMIT: s->u = control_submit(s[0].u, s[1].u, s[2].u); break;
#endif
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
#if G1_CTL_VM
    /* Only the physical down edge can acquire a press. Its owner keeps
     * the matching up edge even if the program changes its mind mid-hold. */
    uint32_t keys = turn.held_keys & ~turn.keys;
    uint32_t buttons = turn.held_buttons & ~turn.buttons;
    if (!turn.consume) {
        keys |= turn.keys & ~keys_was;
        buttons |= turn.buttons & ~btn_was;
    }
    turn.held_keys ^= keys;
    turn.held_buttons ^= buttons;
#else
    uint32_t keys = turn.consume ? 0 : turn.keys ^ keys_was;
    uint32_t buttons = turn.consume ? 0 : turn.buttons ^ btn_was;
#endif
    for (unsigned k = 0; k < NKEYS; k++)
        if (keys >> k & 1u) h1_key(k, turn.keys >> k & 1u);
    for (unsigned k = 0; k < NB; k++)
        if (buttons >> k & 1u) h1_button(k, turn.buttons >> k & 1u);
    if (!turn.consume) {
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
#if !G1_CTL_VM
    ArtCell data[CONTROL_DATA];
    const uint8_t *ret[CONTROL_RET];
#endif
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
#if G1_CTL_VM
            if (actions[i] == CA_DISPATCH) control_authorize();
            if (!ctl_run(actions[i] == CA_FINISH, control_word, fuel, &turn.fault)) turn.fault = 1;
            turn.enter = turn.permit = 0;
            /* A child may not count ordinary instrument input as a
             * confirmation. Losing modal ownership requires a new chord. */
            if (turn.child && !turn.consume) project = 0;
#else
            if (!control_run(actions[i] == CA_DISPATCH ? control_dispatch : control_finish,
                             control_word, data, ret, fuel, &turn.fault)) turn.fault = 1;
#endif
            break;
        case CA_PANEL: control_panel(); break;
        case CA_MIDI: midi_in(); break;
        case CA_MASTER:
            if (frame) h1_master((int)(plat_master() * 1000u / 4096u));
            break;
        case CA_RENDER: return; /* simulator drain outside both roots */
        case CA_FEEDBACK: control_feedback(); break;
        case CA_STORAGE:
            work_service();
#ifdef G1_MTP
            service_mtp();
#endif
            break;
        default: turn.fault = 1;
        }
    }
}

static void control_turn(unsigned frame, uint32_t keys, uint32_t btn, uint32_t now)
{
#if G1_CTL_VM
    unsigned fuel = 512;
    turn.calls = turn.notices = turn.called = 0;
#else
    unsigned fuel = CONTROL_FUEL;
    if (fuel < CONTROL_FUEL) turn.fault = 1;
#endif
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
#if G1_CTL_VM
            project = 0;
#endif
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
