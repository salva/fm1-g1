/* Standalone real CTL1 turns with instrument/storage spies.
 * PYTHONPATH=tools python3 -c 'import control_forth as c; print(c.device_header())' > build/control_abi.h
 * cc -std=c99 -Ibuild tests/ctl_panel.c -o build/ctl_panel && build/ctl_panel */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/artcell.h"
#include "control_abi.h"

#define G1_CTL_VM 1
static struct { uint8_t raw[1640]; unsigned blocked; } fs;
#include "../app/ctl.h"

enum { B_EDIT = 4, B_HOME = 6, B_SAVE = 7, B_REC = 11, NB = 12,
       NKEYS = 16, EN_SELECT = 0, NE = 1, WORK_NONE = 0, WORK_COPY = 2,
       WORK_LOAD, WORK_DELETE };
static uint32_t keys_was, btn_was, input_ms, g1_activity;
static unsigned project, project_save, keys, buttons, cancels, notices, faults;
static struct { unsigned retry; } storage;
static struct { unsigned ticket, op, status, durable; } control_result;

static void edge(unsigned *held, unsigned k, unsigned down)
{
    assert(((*held >> k) & 1u) != down);
    *held ^= 1u << k;
}
static void h1_key(unsigned k, unsigned down) { edge(&keys, k, down); }
static void h1_button(unsigned k, unsigned down) { edge(&buttons, k, down); }
static void h1_cancel_edit(void) { ++cancels; }
static void h1_toast(const char *s) { assert(*s); ++notices; }
static void h1_control_fault(void) { ++faults; }
static void h1_control_tick(unsigned ms) { (void)ms; }
static int h1_voices_active(void) { return 0; }
static int h1_loop_quiet(void) { return 1; }
static int work_busy(void) { return 0; }
static int control_restart_due(void) { return 0; }
#define control_revision(k) 0u
#define project_exists(k) 0
#define control_submit(op, slot, version) (assert(0), 0u)
#define control_ack(ticket) (assert(0), 0)
#define plat_enc(k) 0
#define h1_encoder(k, d) assert(0)
#define h1_master(v) assert(0)
#define render_request() assert(0)
#define service_restart() assert(0)
#define midi_in() ((void)0)
#define discard_midi() ((void)0)
#define control_drain() ((void)0)
#define control_feedback() ((void)0)
#define work_service() ((void)0)
#include "../app/control.h"

static void start(const uint8_t *dispatch, unsigned n, const uint8_t *finish, unsigned m)
{
    static uint8_t image[545] = "CTL1\2\1\0\1";
    ctl_bind(NULL, 0);
    assert(n <= 255 && m <= 255);
    memset(image + 8, 0, sizeof image - 8);
    image[12] = n;
    memcpy(image + 13, dispatch, n);
    image[17 + n] = m;
    if (m) memcpy(image + 18 + n, finish, m);
    image[18 + n + m] = 'X';
    assert(ctl_bind(image, 35 + n + m));
    keys_was = btn_was = keys = buttons = cancels = notices = faults = storage.retry = 0;
    control_boot();
}

static void scan(unsigned k, unsigned b)
{
    control_turn(0, k, b, input_ms + 1);
    assert(!faults && !turn.fault);
}

static void trap(void)
{
    control_turn(0, 0, 0, input_ms + 1);
    control_turn(0, 0, 0, input_ms + 1);
    assert(faults == 1 && turn.fault && !turn.root);
}

int main(void)
{
    const unsigned edit = 1u << B_EDIT, save = 1u << B_SAVE, rec = 1u << B_REC;
    /* Consume whenever key zero is held, and ask to retry on every scan. */
    const uint8_t grab[] = {CW_KEYS, 193, CT_AND, 192, CT_NE, CT_IF, 2, CW_CONSUME, CT_THEN, CW_RETRY_SAVE};
    start(grab, sizeof grab, NULL, 0);
    scan(2, rec);
    assert(keys == 2 && buttons == rec);
    scan(3, rec | save);
    assert(keys == 2 && buttons == rec);
    scan(5, save);
    assert(!keys && !buttons);
    scan(4, save);
    scan(0, 0);
    assert(!keys && !buttons && !storage.retry);
    scan(0, save);
    assert(!storage.retry);
    scan(1, 0);
    assert(storage.retry && !buttons);

    /* Consume on SAVE down. Only a delivered EDIT immediately preceding
     * the exact chord can be cancelled, including in read-only mode. */
    const uint8_t cancel[] = {CW_BUTTONS, CT_LITERAL, 128, 0, 0, 0, CT_AND,
                              192, CT_NE, CT_IF, 2, CW_CONSUME, CT_THEN, CW_CANCEL_EDIT};
    start(cancel, sizeof cancel, NULL, 0);
    scan(0, edit);
    scan(2, edit | save);
    scan(0, 0);
    scan(0, edit | save);
    scan(0, 0);
    assert(!cancels);
    fs.blocked = 1;
    scan(0, edit);
    scan(0, edit | save);
    scan(0, 0);
    assert(cancels == 1 && !buttons);
    fs.blocked = 0;

    const uint8_t open[] = {CW_CONSUME, CW_OPEN_CHILD, CT_IF, 3, 193, CW_SLOT_SET, CT_THEN};
    start(open, sizeof open, NULL, 0);
    scan(0, edit | save);
    assert(control_observe(0) == 1);
    const uint8_t retry[] = {CW_RETRY_SAVE, CW_RETRY_SAVE};
    start(retry, sizeof retry, NULL, 0);
    trap();
    assert(!storage.retry);

    const uint8_t notice[] = {96, CW_NOTICE};
    const uint8_t pair[] = {193, 96, CW_NUMBERED_NOTICE, 96, CW_NOTICE};
    start(notice, sizeof notice, notice, sizeof notice);
    scan(0, 0);
    scan(0, 0);
    assert(notices == 4);
    start(pair, sizeof pair, notice, sizeof notice);
    trap();
    assert(notices == 2);
    const uint8_t submit[] = {194, 193, 192, CW_SUBMIT, CT_DROP};
    start(submit, sizeof submit, submit, sizeof submit);
    trap();
    const uint8_t busy[] = {CW_BUSY_Q, CT_DROP, CW_BUSY_Q, CT_DROP};
    start(busy, sizeof busy, NULL, 0);
    trap();
    uint8_t reads[128];
    for (unsigned i = 0; i < sizeof reads; ++i) reads[i] = i & 1 ? CT_DROP : CW_GATE_GET;
    start(reads, sizeof reads, NULL, 0);
    scan(0, 0);
    start(reads, sizeof reads, reads, 2);
    trap();
    puts("CTL1 panel: paired edges, physical gestures and shared callback limits OK");
}
