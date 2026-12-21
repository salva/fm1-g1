/* Standalone Linux test. Link like tests/rtos.c with the real scheduler,
 * tasks and list. Exercise device dispatch against a mock USB/flash BSP. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../app/rtos/scheduler.h"
#undef PLAT_HOST
#define G1_FREERTOS 1
#define APP_VERSION "test"
#define H1_META_N 54
#define H1_LOOP_MAX 16396u

static uint32_t now = 3000, session = 1, room = 384;
static uint32_t g1_activity, keys_was, btn_was;
static int busy, dirty, reads, flash_ok = 1, fail_tx, frames, fences, releases;
static int discarded, fail_copy, sent, quiet = 1;
static struct { int ota_req, uboot_req; } usb;
static const char *toast;
static uint8_t blob[204], reply[320];
static const uint8_t *pending;
static uint32_t length;

uint32_t plat_ms(void) { return now; }
void g1_stack_floor(uintptr_t low) { assert(low); }
void g1_lcd_task(void *arg) { (void)arg; for (;;) g1_wait(UINT32_MAX); }
void g1_storage_task(void *arg) { (void)arg; for (;;) g1_wait(UINT32_MAX); }
void g1_render_task(void *arg) { (void)arg; for (;;) g1_wait(UINT32_MAX); }
static void g1_lcd_fence(void) { ++fences; }
static void discard_midi(void) { ++discarded; }
static void h1_frame(uint32_t t) { assert(t == now && fences == frames + 1); }
static void present_picture(void) { ++frames; }
static void h1_toast(const char *s) { toast = s; }
static int work_busy(void) { return busy; }
static int backup_quiet(void) { return quiet; }
static int h1_loop_quiet(void) { return 1; }
static int h1_voices_active(void) { return 0; }
static int h1_loop_dirty(void) { return dirty == 1; }
static int h1_state_dirty(void) { return dirty == 2; }
static int export_copy(uint8_t *dst, uint32_t *n, uint8_t *meta)
{
    if (fail_copy) return -1;
    *n = sizeof blob;
    memcpy(dst, blob, *n);
    memset(meta, 0, H1_META_N);
    return 0;
}
static uint32_t plat_usb_session(void) { return session; }
static uint32_t plat_sysex_room(void) { return room; }
static int plat_sysex_send(const uint8_t *p, uint32_t n)
{
    assert(n <= room && n <= sizeof reply && p[0] == 0xf0 && p[n-1] == 0xf7);
    if (fail_tx) return -1;
    ++sent;
    memcpy(reply, p, n);
    return 0;
}
static int ota_frame_get(const uint8_t **p, uint32_t *n)
{
    *p = pending;
    *n = length;
    return pending != NULL;
}
static void ota_frame_done(void) { assert(pending); pending = NULL; ++releases; }
static int st_read(uint32_t addr, uint8_t *out, uint32_t n)
{
    ++reads;
    memset(out, addr >> 8, n);
    return 0;
}
static void wr32(uint8_t *d, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i) d[i] = v >> (8*i);
}
static uint32_t crc32_run(uint32_t v, const uint8_t *p, uint32_t n)
{
    while (n--) {
        v ^= *p++;
        for (int i = 0; i < 8; ++i) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
    }
    return v;
}
static uint32_t crc32_of(const uint8_t *p, uint32_t n) { return ~crc32_run(~0u, p, n); }
int app_sysex(const uint8_t *p, uint32_t n);
static unsigned waits;
static uint32_t last_wait;
static unsigned comm_wait(uint32_t ms)
{
    ++waits;
    last_wait = ms;
    return g1_wait(ms);
}
#define g1_wait comm_wait
#include "../app/comms.h"
#undef g1_wait

static void pump(const uint8_t *p, uint32_t n)
{
    int before = releases, drains = discarded;
    pending = p;
    length = n;
    assert(comms_exclusive());
    assert(!pending && releases == before + 1);
    assert(discarded == drains + 1);
}

static void request(uint8_t op)
{
    uint8_t p[16] = {0x7d, 'g', '1', 1, op, 1};
    g1_crc7(p+11, crc32_of(p, 11));
    if (op == 'B') assert(app_sysex(p, sizeof p));
    else pump(p, sizeof p);
}

static void tick(void)
{
    ++now;
    g1_clock();
    g1_pass();
}

static void packet_interval(void)
{
    int before = sent;
    for (int i = 0; i < 5; ++i) tick();
    assert(sent == before);
    tick();
}

static void unpack(uint8_t *out, unsigned count, const uint8_t *wire)
{
    for (unsigned i = 0; i < count; ++i) {
        unsigned group = 8 * (i / 7), bit = i % 7;
        out[i] = wire[group+1+bit] | (((wire[group] >> bit) & 1u) << 7);
    }
}

int main(void)
{
    const uint8_t loop[] = {0x7d, 'h', '1', 'L'};
    const uint8_t other[] = {0x7d, 'h', '1', 'X'};
    const uint8_t malformed[] = {0x7d, 'g', '1'};
    uint8_t data[sizeof blob], checksum[4], expected[4];
    app_boot();
    comms_reset();
    assert(!app_sysex(other, sizeof other) && !app_sysex(loop, 3));
    assert(!waits && !incoming.p);
    assert(app_sysex(malformed, sizeof malformed) && !sent && !incoming.p);
    busy = 1;
    request('B');
    assert(reply[12] == 1 && !g1_hold());
    busy = 0;
    quiet = 0;
    request('B');
    assert(reply[12] == 1 && !g1_hold());
    quiet = 1;
    for (dirty = 2; dirty; --dirty) {
        request('B');
        assert(reply[12] == 1 && !g1_hold());
    }
    request('B');
    assert(g1_hold() && frames == 1 && discarded == 1);
    assert(comms_exclusive() && discarded == 2);
    unsigned before = waits;
    assert(app_sysex(other, sizeof other));
    pump(other, sizeof other);
    assert(waits == before && !incoming.p && g1_live());
    pump(loop, sizeof loop);
    assert(!ex.usb && frames == 1);
    room = 0;
    request('R');
    room = 384;
    request('R');
    assert(reads == 1 && reply[5] == 'r' && reply[12] == 0);
    usb.ota_req = 1;
    int drains = discarded;
    assert(comms_exclusive() && !comms_exclusive() && !g1_hold());
    assert(discarded == drains + 1);
    usb.ota_req = 0;
    request('B');
    flash_ok = 0;
    request('R');
    assert(reply[12] == 4 && !comms_exclusive());

    toast = NULL;
    fail_copy = 1;
    assert(app_sysex(loop, sizeof loop) && !ex.usb && !toast);
    comms_feedback();
    assert(!strcmp(toast, "LOOP NOT SENT"));
    fail_copy = 0;
    memset(blob, 0xa5, sizeof blob);
    assert(app_sysex(loop, sizeof loop));
    memset(blob, 0, sizeof blob); /* playback and subsequent edits cannot alter the snapshot */
    comms_feedback();
    assert(!strcmp(toast, "SENDING LOOP"));
    packet_interval();
    assert(reply[4] == 'H');
    packet_interval();
    assert(reply[4] == 'D' && reply[5] == 0);
    unpack(data, 196, reply+7);
    request('B');
    assert(reply[12] == 1 && !g1_live());
    packet_interval();
    assert(reply[4] == 'D' && reply[5] == 1);
    unpack(data+196, sizeof data - 196, reply+7);
    for (unsigned i = 0; i < sizeof data; ++i)
        assert(data[i] == (i >= 15 && (i-15) % 8 == 0 ? 0x25 : 0xa5));
    packet_interval();
    assert(reply[4] == 'E' && !ex.usb && !strcmp(toast, "SENDING LOOP"));
    unpack(checksum, 4, reply+5);
    wr32(expected, crc32_of(data, sizeof data));
    assert(!memcmp(checksum, expected, sizeof checksum));
    comms_feedback();
    assert(!strcmp(toast, "LOOP SENT"));

    /* A request wakes Comms early, without moving the packet deadline. */
    assert(app_sysex(loop, sizeof loop));
    assert(last_wait == 6);
    before = waits;
    tick();
    tick();
    assert(waits == before);
    request('B');
    assert(reply[12] == 1 && last_wait == 4 && !incoming.p);
    for (int i = 0; i < 3; ++i) tick();
    assert(reply[4] == 1);
    tick();
    assert(reply[4] == 'H');
    packet_interval();
    assert(reply[4] == 'D' && reply[5] == 0);
    assert(app_sysex(loop, sizeof loop));
    packet_interval();
    assert(reply[4] == 'H');
    packet_interval();
    assert(reply[4] == 'D' && reply[5] == 0);
    packet_interval();
    assert(reply[4] == 'D' && reply[5] == 1);
    fail_tx = 1;
    packet_interval();
    comms_feedback();
    assert(!ex.usb && !strcmp(toast, "LOOP NOT SENT"));
    fail_tx = 0;
    room = 0;
    assert(app_sysex(loop, sizeof loop));
    for (int i = 0; i < 5000; ++i) tick();
    assert(ex.usb && last_wait == 1);
    tick();
    assert(!ex.usb);
    assert(app_sysex(loop, sizeof loop));
    ++session;
    tick();
    comms_feedback();
    assert(!ex.usb && !strcmp(toast, "LOOP NOT SENT"));
    room = 384;
    assert(app_sysex(loop, sizeof loop));
    packet_interval();
    comms_cancel();
    packet_interval();
    toast = NULL;
    comms_feedback();
    assert(!toast);
    assert(reply[4] == 'H' && !ex.usb);
    request('B');
    assert(g1_live());
    drains = discarded;
    comms_cancel();
    assert(!comms_exclusive() && discarded == drains + 1);
    puts("Comms: backup MIDI drain, retries, snapshot, normalized CRC, pacing and cancellation OK");
}
