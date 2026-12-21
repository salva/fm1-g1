/* One CPU0 mailbox. Control fills the image, posts op and leaves it alone
 * through completion. Storage owns all runtime filesystem calls. No switches
 * within a message transition; a notification is a doorbell, not a count. */
static struct {
    enum WorkOp op;
    unsigned slot, size, song_at, done, durable, waiting, stalled, reclaim, free;
    uint32_t slots, scan;
    int status;
} storage;

static int work_busy(void) { return storage.op || storage.reclaim || project_save; }
static int project_exists(unsigned k) { return (storage.slots >> (k - 1)) & 1u; }

static void storage_refresh(void)
{
    uint32_t slots = 0;
    if (!fs.blocked) for (unsigned k = 1; k <= 32; k++)
        if (fs.root[k] && fs_at(fs.root[k])[4] == FS_ROOT) slots |= 1u << (k - 1);
    storage.slots = slots;
    storage.free = fs_free();
    storage.reclaim = fs.reclaim != 0;
}

static void fs_checkpoint(void)
{
    if (storage.op) g1_pass(); /* Control stays ready; boot has no worker */
}

static int work_idle(void)
{
    return !keys_was && !btn_was && h1_loop_quiet() && h1_silent() && !h1_voices_active();
}

/* GC can lose silence across any checkpoint. Sleep on the durable intent,
 * not a polling loop. Recheck even after Control observed a quiet panel. */
static void fs_erase_permission(void)
{
    while (!work_idle()) {
        storage.waiting = 1;
        (void)g1_wait(UINT32_MAX);
    }
    storage.waiting = 0;
}

void g1_storage_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)g1_wait(UINT32_MAX);
        if (!storage.op || storage.done) continue;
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
    p = h1_loop(&loop);
    if (loop > H1_LOOP_MAX) return 0;
    memcpy(image + 12 + state, p, loop);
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

/* A newer edit must stay dirty even if publication succeeded. h1_loop()
 * captured the engine's save token; h1_song() only serializes bytes. */
static int work_ack(void)
{
    uint32_t n, before = pf_blocks;
    const void *p;
    __asm__ volatile ("" ::: "memory");
    if (h1_taking() || h1_loop_gen() != work_gen) return 0;
    p = h1_state(&n);
    if (n != rd32(work_head + 4) || memcmp(p, work_state, n)) return 0;
    p = h1_song(&n);
    if (n != storage.size - storage.song_at ||
        memcmp(p, (const uint8_t *)&work_image + storage.song_at, n)) return 0;
    __asm__ volatile ("" ::: "memory");
    if (before != pf_blocks) return 0;
    h1_loop_saved();
    h1_state_saved();
    return 1;
}

static void storage_post(enum WorkOp op, unsigned slot)
{
    storage.op = op;
    storage.slot = slot;
    storage.done = storage.durable = 0;
    g1_wake(G1_STORAGE);
}

static int project_submit(enum WorkOp op)
{
    project_save = project; /* latch selection, consume keys until completion */
    if (op != WORK_COPY || work_capture()) storage_post(op, project_save);
    return FS_OK; /* interrupted capture retries on the next Control scan */
}

static void storage_complete(void)
{
    enum WorkOp op = storage.op;
    int rc = storage.status;
    storage.op = WORK_NONE;
    storage.done = 0;
    if (op == WORK_GC) {
        storage.stalled = rc == FS_SPACE;
        if (rc == FS_OK) work_pending = 0;
        else if (rc != FS_SPACE) h1_toast("G1FS SAVE ERROR");
        return;
    }
    if (storage.durable) {
        int asked = h1_state_asked();
        if (work_ack() && asked && op == WORK_SAVE) h1_toast("SAVED");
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
    project_save = project = 0;
    wait_release = 1;
    if (rc == FS_OK && op == WORK_LOAD) service_restart();
    else h1_toast(rc == FS_SPACE ? "NO SPACE" : rc != FS_OK ? "G1FS ERROR" :
                  op == WORK_COPY ? "PROJECT SAVED" : "DELETED");
}

static void work_service(void)
{
    uint32_t now = plat_ms();
    if (storage.done) { storage_complete(); return; }
    if (storage.op && !storage.waiting) return;
    if (now - storage.scan < 16u) return;
    storage.scan = now;
    if (storage.waiting) {
        if (work_idle()) { storage.waiting = 0; g1_wake(G1_STORAGE); }
        return;
    }
    if (fs.blocked) {
        if (h1_state_asked()) h1_toast("G1FS READ ONLY");
        return;
    }
    if (project_save) {
        if (!h1_loop_quiet() || h1_voices_active()) {
            project_save = project = 0;
            wait_release = 1;
            h1_toast("SAVE CANCELLED");
        } else if (work_capture()) storage_post(WORK_COPY, project_save);
        return;
    }
    int idle = work_idle();
    if (storage.reclaim || (!storage.stalled && storage.free < FS_KEEP + FS_WORK_PAGES + 14)) {
        if (idle) { storage_post(WORK_GC, 0); return; }
        if (storage.reclaim) return;
    }
    if (h1_taking()) return;
    /* A shorter take can fit even before the next successful collection. */
    if (work_pending == 2 && h1_loop_gen() == work_gen) return;
    int loop = h1_loop_dirty();
    if (!loop && !h1_state_dirty()) { work_pending = 0; return; }
    if (!work_pending) { work_pending = 1; work_wait = now; }
    if (!h1_state_asked() && (now - work_wait < 350u || (!idle && !loop))) return;
    if (work_capture()) storage_post(WORK_SAVE, 0);
}
