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

static uint32_t now = 3000, session = 1, room = 384, generation;
static uint32_t g1_activity, keys_was, btn_was;
static int busy, dirty, reads, flash_ok = 1, fail_tx, frames, fences, releases;
static struct { int ota_req, uboot_req; } usb;
static const char *toast;
static uint8_t blob[197], reply[320];
static const uint8_t *pending;
static uint32_t length;

uint32_t plat_ms(void) { return now; }
void g1_stack_floor(uintptr_t low) { assert(low); }
void g1_lcd_task(void *arg) { (void)arg; for (;;) g1_wait(UINT32_MAX); }
void g1_storage_task(void *arg) { (void)arg; for (;;) g1_wait(UINT32_MAX); }
static void g1_lcd_fence(void) { ++fences; }
static void h1_frame(uint32_t t) { assert(t == now && fences == frames + 1); }
static void present_picture(void) { ++frames; }
static void h1_toast(const char *s) { toast = s; }
static int work_busy(void) { return busy; }
static int h1_loop_quiet(void) { return 1; }
static int h1_voices_active(void) { return 0; }
static int h1_loop_dirty(void) { return dirty == 1; }
static int h1_state_dirty(void) { return dirty == 2; }
static uint32_t h1_loop_gen(void) { return generation; }
static const void *h1_loop_export(uint32_t *n, uint8_t *meta)
{
    *n = sizeof blob;
    memset(meta, 0, H1_META_N);
    return blob;
}
static uint32_t plat_usb_session(void) { return session; }
static uint32_t plat_sysex_room(void) { return room; }
static int plat_sysex_send(const uint8_t *p, uint32_t n)
{
    assert(n <= room && n <= sizeof reply && p[0] == 0xf0 && p[n-1] == 0xf7);
    if (fail_tx) return -1;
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
#include "../app/comms.h"

static void pump(const uint8_t *p, uint32_t n)
{
    int before = releases;
    pending = p;
    length = n;
    assert(comms_exclusive());
    assert(!pending && releases == before + 1);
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

int main(void)
{
    const uint8_t loop[] = {0x7d, 'h', '1', 'L'};
    app_boot();
    comms_reset();
    busy = 1;
    request('B');
    assert(reply[12] == 1 && !g1_hold());
    busy = 0;
    for (dirty = 2; dirty; --dirty) {
        request('B');
        assert(reply[12] == 1 && !g1_hold());
    }
    request('B');
    assert(g1_hold() && frames == 1);
    pump(loop, sizeof loop);
    assert(!ex.usb && frames == 1);
    room = 0;
    request('R');
    room = 384;
    request('R');
    assert(reads == 1 && reply[5] == 'r' && reply[12] == 0);
    usb.ota_req = 1;
    assert(comms_exclusive() && !comms_exclusive() && !g1_hold());
    usb.ota_req = 0;
    request('B');
    flash_ok = 0;
    request('R');
    assert(reply[12] == 4 && !comms_exclusive());

    assert(app_sysex(loop, sizeof loop));
    tick();
    assert(reply[4] == 'H');
    ++generation;
    tick();
    assert(reply[4] == 'X' && !ex.usb);
    assert(app_sysex(loop, sizeof loop));
    tick();
    tick();
    assert(reply[4] == 'D' && reply[5] == 0);
    request('B');
    assert(reply[12] == 1 && !g1_live());
    assert(app_sysex(loop, sizeof loop));
    tick();
    assert(reply[4] == 'H');
    tick();
    assert(reply[4] == 'D' && reply[5] == 0);
    tick();
    assert(reply[4] == 'D' && reply[5] == 1);
    fail_tx = 1;
    tick();
    assert(!ex.usb && !strcmp(toast, "LOOP NOT SENT"));
    fail_tx = 0;
    room = 0;
    assert(app_sysex(loop, sizeof loop));
    for (int i = 0; i < 5001; ++i) tick();
    assert(!ex.usb);
    assert(app_sysex(loop, sizeof loop));
    ++session;
    tick();
    assert(!ex.usb);
    room = 384;
    assert(app_sysex(loop, sizeof loop));
    tick();
    comms_cancel();
    tick();
    assert(reply[4] == 'H' && !ex.usb);
    request('B');
    assert(g1_live());
    comms_cancel();
    assert(!comms_exclusive());
    puts("Comms: exclusive pump, retries, guarded draw, timed export and cancellation OK");
}
