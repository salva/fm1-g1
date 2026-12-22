/* One CPU0 mailbox. Control fills the image, posts op and leaves it alone
 * through completion. Storage owns all runtime filesystem calls. No switches
 * within a message transition; a notification is a doorbell, not a count. */
static struct {
    enum WorkOp op;
    unsigned slot, size, song_at, done, durable, waiting, stalled, reclaim, free;
    unsigned paused, parked, retry, asked, after_gc;
    /* Debugger-visible high water marks since work_boot, including IRQ time. */
    volatile uint32_t program_max_us, erase_max_us;
    uint32_t slots, scan;
    int status;
#ifdef G1_MTP
    struct {
        uint64_t id;
        uint32_t crc;
        unsigned offset, length;
        uint8_t key, part, phase, yield;
        uint8_t data[MTP_CHUNK];
    } read;
#endif
} storage;

static void fs_timing(int erase, uint32_t elapsed)
{
    volatile uint32_t *peak = erase ? &storage.erase_max_us : &storage.program_max_us;
    uint32_t us = US(elapsed);
    if (us > *peak) *peak = us;
#ifdef PLAT_HOST
    /* wait_write stops at the physical boundary even if the simulator
     * schedules several render/LCD passes within one millisecond. */
    if (storage.op && host_stop_after_write) host_stop_after_write = 2;
#endif
}

static int work_busy(void) { return storage.op || storage.reclaim || project_save; }
static int project_exists(unsigned k) { return (storage.slots >> (k - 1)) & 1u; }

#if defined(G1_APP_HOST) || G1_CTL_VM
enum { CONTROL_CANCEL = 5 };
static struct control_result {
    unsigned ticket, op, slot, durable, same;
    int status;
} control_result;
static struct {
    unsigned ticket, revision[33], restart, draining;
} control_store;

static void control_storage_reset(void)
{
    memset(&control_store, 0, sizeof control_store);
    memset(&control_result, 0, sizeof control_result);
    project_save = 0;
}

static unsigned control_revision(unsigned slot)
{
    return slot <= 32 ? control_store.revision[slot] : 0;
}

static int control_restart_due(void) { return control_store.restart; }

/* project_save owns the slot from reservation through matching ack. */
static void control_finish_request(unsigned op, int status, unsigned durable, unsigned same)
{
    control_result = (struct control_result){
        control_store.ticket, op, project_save, durable, same, status
    };
}

static int control_ack(unsigned ticket)
{
    if (!ticket || ticket != control_result.ticket) return 0;
    memset(&control_result, 0, sizeof control_result);
    project_save = 0;
    return 1;
}
#endif

#ifdef G1_MTP
#include "../mtp_store.h"
#endif

static void storage_refresh(void)
{
#ifdef G1_MTP
    mtp_refresh();
#endif
    uint32_t slots = 0;
    if (!fs.blocked) for (unsigned k = 1; k <= 32; k++)
#ifdef G1_MTP
        if (mtp_catalog[k].id) slots |= 1u << (k - 1);
#else
        if (fs.root[k] && fs_at(fs.root[k])[4] == FS_ROOT) slots |= 1u << (k - 1);
#endif
    storage.slots = slots;
    storage.free = fs_free();
    storage.reclaim = fs.reclaim != 0;
}

/* Control sets the gate before fencing LCD. A wake is needed only if the
 * worker actually reached the gate (not if idle or awaiting silence). */
static void storage_pause(int on)
{
    storage.paused = on;
    if (!on && storage.parked) g1_wake(G1_STORAGE);
}

static void storage_gate(void)
{
    while (storage.paused) {
        storage.parked = 1;
        (void)g1_wait(UINT32_MAX);
        storage.parked = 0;
    }
}

static void fs_checkpoint(void)
{
    if (!storage.op) return; /* synchronous boot */
    g1_pass();
#ifdef PLAT_HOST
    while (host_stop_after_write == 2) g1_pass();
#endif
    storage_gate();
}

static int work_idle(void)
{
    return !keys_was && !btn_was && h1_loop_quiet() && h1_silent() && !h1_voices_active();
}

/* GC can lose silence across any checkpoint. Sleep on the durable intent,
 * not a polling loop. Recheck even after Control observed a quiet panel. */
static void fs_erase_permission(void)
{
    /* Check queued commands first: an IRQ can consume a pending note
     * between these checks, in which case the voice check must see it. */
    while (!erase_quiet() || !work_idle()) {
        storage.waiting = 1;
        (void)g1_wait(UINT32_MAX);
        storage_gate();
    }
    storage.waiting = 0;
}

void g1_storage_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)g1_wait(UINT32_MAX);
        if (!storage.op || storage.done) continue;
        storage_gate();
#ifdef G1_MTP
        if (storage.op == WORK_MTP) {
            mtp_fetch();
            storage.done = 1;
            continue;
        }
#endif
        int rc;
        switch (storage.op) {
        case WORK_SAVE:
        case WORK_COPY:
            rc = fs_write(FS_WORK, (const uint8_t *)&work_image, storage.size);
            storage.durable = rc == FS_OK;
            if (storage.durable && storage.op == WORK_COPY)
                rc = fs_publish(storage.slot, FS_WORK);
            break;
        case WORK_LOAD:
            rc = fs_publish(FS_WORK, (int)storage.slot);
            if (rc == FS_OK) fs.blocked = 1; /* no autosave before deferred restart */
            break;
        case WORK_DELETE:
            rc = fs_publish(storage.slot, -1);
            break;
        case WORK_GC:
            rc = fs_gc(); /* one victim, including interrupted intent recovery */
            break;
        default:
            rc = FS_BAD;
            break;
        }
#if defined(G1_APP_HOST) || G1_CTL_VM
        /* Publication, unlike comparison or ack, is irreversible. */
        if (rc == FS_OK) {
            if (storage.op == WORK_LOAD) control_store.restart = 1;
            if (storage.op == WORK_COPY || storage.op == WORK_DELETE)
                ++control_store.revision[storage.slot];
        }
#endif
        storage_refresh();
        storage.status = rc;
        storage.done = 1;
    }
}

/* Audio is the only possible concurrent writer. pf_blocks advances after
 * every render; Control cannot reset it in this non-yielding interval. */
static int work_capture(void)
{
    uint8_t *image = (uint8_t *)&work_image;
    uint32_t state, loop, song, before = pf_blocks;
    const void *p;
    __asm__ volatile ("" ::: "memory");
    if (h1_taking()) return 0;
    work_gen = h1_loop_gen();
    p = h1_state(&state);
    if (state > sizeof work_state) return 0;
    memcpy(work_state, p, state);
#ifdef G1_LIBRARY
    if (state != 3344 || state + 4 > sizeof work_state) return 0;
    work_state[state/4] = sound_selected();
    state += 4;
#endif
    if (h1_loop_copy(image + 12 + state, &loop) || loop > H1_LOOP_MAX) return 0;
    storage.song_at = 12 + state + loop;
    p = h1_song(&song);
    if (song > H1_SONG_MAX) return 0;
    memcpy(image + storage.song_at, p, song);
    __asm__ volatile ("" ::: "memory");
    if (before != pf_blocks || h1_taking() || work_gen != h1_loop_gen()) return 0;
    wr32(work_head, WORK_MAGIC);
    wr32(work_head + 4, state);
    wr32(work_head + 8, loop + song);
    storage.size = storage.song_at + song;
    return 1;
}

/* Compare without changing the save token captured by h1_loop_copy().
 * If interrupted neither acknowledge nor infer that an edit happened. */
static int work_compare(void)
{
    uint32_t n, before = pf_blocks;
    const void *p;
    int same;
    __asm__ volatile ("" ::: "memory");
    if (h1_taking() || h1_loop_gen() != work_gen) return 0;
    p = h1_state(&n);
#ifdef G1_LIBRARY
    same = n + 4 == rd32(work_head + 4) && sound_selected() == work_state[n/4] && !memcmp(p, work_state, n);
#else
    same = n == rd32(work_head + 4) && !memcmp(p, work_state, n);
#endif
    if (same) {
        p = h1_song(&n);
        same = n == storage.size - storage.song_at &&
               !memcmp(p, (const uint8_t *)&work_image + storage.song_at, n);
    }
    __asm__ volatile ("" ::: "memory");
    return before == pf_blocks ? same : -1;
}

static void storage_post(enum WorkOp op, unsigned slot)
{
    storage.op = op;
    storage.slot = slot;
    storage.done = storage.durable = 0;
    if (op == WORK_SAVE) {
        storage.asked = h1_state_asked();
        storage.retry = 0;
    }
    g1_wake(G1_STORAGE);
}

#if defined(G1_APP_HOST) || G1_CTL_VM
static unsigned control_submit(unsigned op, unsigned slot, unsigned revision)
{
    if (op < WORK_COPY || op > WORK_DELETE || !slot || slot > 32 ||
        control_store.draining || control_store.ticket == ~0u ||
        storage.paused || work_busy() || fs.blocked ||
        revision != control_revision(slot) || (op != WORK_COPY && !project_exists(slot)) ||
        !h1_loop_quiet() || h1_voices_active()) return 0;
    ++control_store.ticket;
    project_save = slot;
    if (op != WORK_COPY || work_capture()) storage_post((enum WorkOp)op, slot);
    return control_store.ticket;
}
#else
static int project_submit(enum WorkOp op)
{
    project_save = project; /* latch selection, consume keys until completion */
    if (op != WORK_COPY || work_capture()) storage_post(op, project_save);
    return FS_OK; /* interrupted capture retries on the next Control scan */
}
#endif

static void storage_complete(void)
{
    enum WorkOp op = storage.op;
#ifdef G1_MTP
    if (op == WORK_MTP) {
        if (storage.read.phase == MTP_POSTED) storage.read.phase = MTP_READY;
        storage.op = WORK_NONE;
        storage.done = 0;
        return;
    }
#endif
    int rc = storage.status;
    int same = storage.durable ? work_compare() : 0;
    /* Keep the completed mailbox and loop save token through an IRQ.
     * Only Control retries the comparison; Storage stays asleep. */
    if (same < 0) return;
    storage.op = WORK_NONE;
    storage.done = 0;
    storage.after_gc = op == WORK_GC && rc == FS_OK;
    if (op == WORK_GC) {
        storage.stalled = rc == FS_SPACE;
        if (rc == FS_OK) work_pending = 0;
        else if (rc != FS_SPACE) h1_toast("G1FS SAVE ERROR");
        return;
    }
    if (same) {
        if (h1_state_asked() && op == WORK_SAVE) h1_toast("SAVED");
        h1_loop_saved();
        h1_state_saved();
    }
    if (rc == FS_OK || storage.durable) {
        storage.stalled = 0;
        work_pending = 0;
    }
    if (op == WORK_SAVE) {
        if (rc == FS_SPACE) {
            if (work_pending != 2) h1_toast("STOP TO SAVE");
            work_pending = 2;
        } else if (rc != FS_OK) h1_toast("G1FS SAVE ERROR");
        return;
    }
#if defined(G1_APP_HOST) || G1_CTL_VM
    control_finish_request(op, rc, storage.durable, same);
#else
    project_save = project = 0;
    wait_release = 1;
    if (rc == FS_OK && op == WORK_LOAD) service_restart();
    else h1_toast(rc == FS_SPACE ? "NO SPACE" : rc != FS_OK ? "G1FS ERROR" :
                  op == WORK_COPY ? "PROJECT SAVED" : "DELETED");
#endif
}

#if defined(G1_APP_HOST) || G1_CTL_VM
/* Fault mode has no VM consumer. Retire results locally and cancel only
 * unposted reservations. A parked worker may also be waiting for silence. */
static void control_drain(void)
{
    control_store.draining = 1;
    if (storage.paused) storage_pause(0);
    if (storage.done) storage_complete();
    if (storage.op) {
        if (!storage.parked && storage.waiting && work_idle() && erase_quiet()) {
            storage.waiting = 0;
            g1_wake(G1_STORAGE);
        }
        return;
    }
    if (control_result.ticket) control_ack(control_result.ticket);
    else project_save = 0;
}
#endif

static void work_service(void)
{
    uint32_t now = plat_ms();
#if defined(G1_APP_HOST) || G1_CTL_VM
    if (control_store.draining) { control_drain(); return; }
    if (control_result.ticket) return;
#endif
    if (storage.paused) return;
    if (storage.done) { storage_complete(); return; }
    if (storage.op && !storage.waiting) return;
    if (now - storage.scan < 16u) return;
    storage.scan = now;
#ifdef G1_MTP
    /* Even an orphaned request must leave a normal admission turn. */
    storage.read.yield = 0;
#endif
    if (storage.waiting) {
        if (work_idle() && erase_quiet()) { storage.waiting = 0; g1_wake(G1_STORAGE); }
        return;
    }
#if defined(G1_APP_HOST) || G1_CTL_VM
    if (project_save) {
        if (fs.blocked || !h1_loop_quiet() || h1_voices_active())
            control_finish_request(WORK_COPY, CONTROL_CANCEL, 0, 0);
        else if (work_capture()) storage_post(WORK_COPY, project_save);
        return;
    }
#endif
    if (fs.blocked) {
        if (h1_state_asked()) h1_toast("G1FS READ ONLY");
        return;
    }
#if !defined(G1_APP_HOST) && !G1_CTL_VM
    if (project_save) {
        if (!h1_loop_quiet() || h1_voices_active()) {
            project_save = project = 0;
            wait_release = 1;
            h1_toast("SAVE CANCELLED");
        } else if (work_capture()) storage_post(WORK_COPY, project_save);
        return;
    }
#endif
    int idle = work_idle();
    /* Give a dirty image one admission turn between victims. A durable
     * reclaim intent always takes precedence, even over an explicit SAVE. */
    int save_turn = storage.after_gc && (h1_loop_dirty() || h1_state_dirty());
    storage.after_gc = 0;
    if (policy_collect(storage.reclaim, save_turn, storage.stalled, storage.free < FS_KEEP + FS_WORK_PAGES + 14)) {
        if (idle && erase_quiet()) { storage_post(WORK_GC, 0); return; }
        if (storage.reclaim) return;
    }
    if (h1_taking()) return;
    /* A failed request retains its image. Retry once per SAVE or actual
     * change, even if GC found no victim and loop generation did not move. */
    if (work_pending == 2) {
        if (!policy_retry(storage.retry, h1_state_asked(), storage.asked) && work_compare() != 0) return;
        work_pending = 1;
    }
    int loop = h1_loop_dirty();
    if (!loop && !h1_state_dirty()) { work_pending = 0; return; }
    if (!work_pending) { work_pending = 1; work_wait = now; }
    if (!policy_autosave(loop, idle, h1_state_asked(), now - work_wait)) return;
    if (work_capture()) storage_post(WORK_SAVE, 0);
}
