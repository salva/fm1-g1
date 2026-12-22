/* Host ticket fixture. Use real G1FS, the mailbox worker and checkpoint peers. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../app/bytes.h"

static uint8_t flash[1048576];
static unsigned ops, inject, reject_slot;
static void check_io(int erase);
static uint32_t plat_ticks24(void) { return 0; }
#define US(t) (t)
static const uint8_t *plat_data(unsigned off) { assert(off < sizeof flash); return flash + off; }
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    check_io(0);
    assert(n == 256 && off % n == 0 && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, n);
    ++ops;
    return 0;
}
static int plat_data_erase(unsigned off)
{
    check_io(1);
    memset(flash + off, 255, 4096);
    ++ops;
    return 0;
}
#include "../app/g1fs.h"

static int publish(unsigned dst, int src)
{
    if (reject_slot && dst == reject_slot) return FS_SPACE;
    return fs_publish(dst, src);
}
static int compare_irq(const void *, const void *, size_t);
#define fs_publish publish
#define memcmp compare_irq
#include "storage.h"
#undef memcmp
#undef fs_publish

static int compare_irq(const void *a, const void *b, size_t n)
{
    if (inject && storage.done && b == work_image.state) {
        --inject;
        ++pf_blocks;
    }
    return memcmp(a, b, n);
}

static void boot(void)
{
    control_storage_reset();
    work_boot(0);
    assert(!control_restart_due() && !work_busy() && !fs.blocked && !posted);
}

static void outcome(unsigned ticket, unsigned op, int status, unsigned durable, unsigned same)
{
    assert(ticket && work_busy() && !posted && !storage.op);
    assert(control_result.ticket == ticket && control_result.op == op && control_result.slot == 32);
    assert(control_result.status == status && control_result.durable == durable && control_result.same == same);
    assert(!control_ack(0) && !control_ack(ticket + 1));
    assert(!control_submit(WORK_COPY, 32, control_revision(32)));
    now += 500;
    work_service();
    assert(!posted && control_result.ticket == ticket);
    assert(control_ack(ticket) && !control_ack(ticket) && !work_busy());
}

int main(void)
{
    memset(flash, 255, sizeof flash);
    boot();
    assert(sizeof work_image == 22600);
    assert(!control_submit(WORK_COPY, 0, 0) && !control_submit(WORK_COPY, 33, 0));
    assert(!control_submit(WORK_LOAD, 32, 0) && !control_submit(WORK_GC, 32, 0));
    interrupted = 1;
    unsigned first = control_submit(WORK_COPY, 32, 0);
    assert(first && !posted && !control_ack(first));
    quiet = 0;
    now += 16;
    work_service();
    quiet = 1;
    outcome(first, WORK_COPY, CONTROL_CANCEL, 0, 0);
    assert(!control_revision(32));

    interrupted = dirty = asked = 1;
    state_bytes[0]++;
    unsigned copy = control_submit(WORK_COPY, 32, 0);
    assert(copy && copy != first && !posted && !control_submit(WORK_COPY, 1, 0));
    now += 16;
    work_service();
    run_worker();
    unsigned writes = ops;
    inject = 1;
    work_service();
    assert(!inject && storage.done && !control_result.ticket && !acks && dirty);
    song[0]++;
    work_service();
    outcome(copy, WORK_COPY, FS_OK, 1, 0);
    assert(ops == writes && !acks && dirty && control_revision(32) == 1 && project_exists(32));
    assert(!control_submit(WORK_DELETE, 32, 0));

    /* Work commits even though publication of the replacement fails. */
    reject_slot = 32;
    unsigned partial = control_submit(WORK_COPY, 32, 1);
    run_worker();
    work_service();
    outcome(partial, WORK_COPY, FS_SPACE, 1, 1);
    assert(ops > writes && acks == 1 && !dirty && control_revision(32) == 1);
    reject_slot = 0;
    unsigned load = control_submit(WORK_LOAD, 32, 1);
    run_worker();
    assert(control_restart_due() && fs.blocked && !restarts);
    work_service();
    outcome(load, WORK_LOAD, FS_OK, 0, 0);
    control_drain();
    assert(control_restart_due() && !restarts);
    boot();
    assert(!song[0]); /* original slot survived the partial COPY */

    interrupted = 1;
    assert(control_submit(WORK_COPY, 32, 0) && !posted);
    writes = ops;
    control_drain();
    dirty = asked = 1;
    now += 500;
    work_service();
    assert(!posted && !work_busy() && ops == writes && !control_submit(WORK_LOAD, 32, 0));
    boot();

    assert(control_submit(WORK_LOAD, 32, 0));
    storage_pause(1);
    run_worker(); /* fault while parked */
    control_drain();
    assert(parks == 1 && !work_busy() && !control_result.ticket && control_restart_due() && !restarts);
    boot();
    unsigned del = control_submit(WORK_DELETE, 32, 0);
    run_worker();
    work_service();
    outcome(del, WORK_DELETE, FS_OK, 0, 0);
    assert(control_revision(32) == 1 && !project_exists(32));

    /* Leave obsolete records for a real erase, including the silence wait. */
    for (unsigned i = 0; i < 8; ++i) {
        state_bytes[0]++;
        dirty = asked = 1;
        now += 16;
        work_service();
        run_worker();
        work_service();
        assert(!dirty);
    }
    storage_post(WORK_GC, 0);
    control_drain();
    run_worker();
    control_drain();
    assert(erase_waits == 1 && parks == 2 && !work_busy() && !storage.waiting && !posted);
    puts("Control Storage: tickets, interrupted comparison, partial COPY, fault drain and LOAD latch OK");
    return 0;
}
