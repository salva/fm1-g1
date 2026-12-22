/* cc -std=c99 -O2 -DG1_FREERTOS tests/g1fs.c -o build/storage-test
 * Drive the actual Storage entry with deterministic peer/checkpoint hooks.
 * The NOR power-cut suite above also runs against the sequential writer. */
#include "../app/rtos/scheduler.h"
#define PLAT_STORE_MAX 3840u
#define H1_LOOP_MAX 16396u
#define H1_SONG_MAX 2352u
#define H1_FB_BYTES 28800u
enum { B_EDIT, B_SAVE, B_HOME, B_REC, EN_SELECT, NE, OBJ_STATE, OBJ_LOOP, RING_SLOTS = 1, RING_BODY = 12 };
static volatile uint32_t pf_blocks;
static uint32_t keys_was, btn_was, now, generation;
static unsigned quiet = 1, interrupted, dirty, asked, acks, restarts;
static unsigned permit = 1, notes_n = H1_LOOP_MAX;
static int erase_quiet(void) { return permit; }
static uint8_t state_bytes[3344], notes[H1_LOOP_MAX], song[H1_SONG_MAX], scratch[H1_FB_BYTES];
#ifdef G1_LIBRARY
static uint32_t sound_selected(void) { return 0x746e7561u; }
static void sound_restore(uint32_t id) { assert(id == sound_selected()); }
#endif
static int h1_taking(void) { return 0; }
static int h1_loop_quiet(void) { return quiet; }
static int h1_silent(void) { return quiet; }
static int h1_voices_active(void) { return !quiet; }
static uint32_t h1_loop_gen(void) { return generation; }
static int h1_loop_dirty(void) { return dirty; }
static int h1_state_dirty(void) { return dirty; }
static int h1_state_asked(void) { return asked; }
static void h1_state_saved(void) { asked = dirty = 0; }
static void h1_loop_saved(void) { ++acks; }
static void h1_toast(const char *s) { (void)s; }
static void h1_cancel_edit(void) {}
static const void *h1_state(uint32_t *n) { *n = sizeof state_bytes; return state_bytes; }
static int h1_loop_copy(uint8_t *dst, uint32_t *n)
{
    if (interrupted) { interrupted = 0; ++pf_blocks; }
    *n = notes_n;
    memcpy(dst, notes, *n);
    return 0;
}
static const void *h1_song(uint32_t *n) { *n = sizeof song; return song; }
static uint8_t *h1_boot_scratch(void) { return scratch; }
static int h1_state_load(const void *p, uint32_t n)
{
    assert(n == sizeof state_bytes);
    memcpy(state_bytes, p, n);
    return 0;
}
static int h1_loop_load(const void *p, uint32_t n)
{
    assert(n >= sizeof song && n <= sizeof notes + sizeof song);
    notes_n = n - sizeof song;
    memcpy(notes, p, notes_n);
    memcpy(song, (const uint8_t *)p + notes_n, sizeof song);
    return 0;
}
static uint32_t plat_ms(void) { return now; }
static int plat_enc(unsigned i) { (void)i; return 0; }
static int plat_store_load(int k, void *p, unsigned n) { (void)k; (void)p; (void)n; return 0; }
static unsigned ring_off(unsigned i) { return i; }
static void ring_scan(unsigned i, uint32_t *a, uint32_t *b, uint32_t *c)
{ (void)i; (void)a; (void)b; (void)c; }
static void service_restart(void) { ++restarts; }
#ifdef G1_APP_HOST
/* The standalone ticket fixture never enters the legacy browser. */
#define project_submit(op) (assert(0), FS_BAD)
#endif
#include "../app/work.h"
#ifdef G1_APP_HOST
#undef project_submit
#endif

static jmp_buf blocked;
static unsigned posted, worker, between, passes, edits, erase_waits;
static unsigned pause_next, parks;
static void check_io(int erase)
{
    if (!storage.op) return; /* direct NOR tests and synchronous migration */
    assert(worker && !storage.paused && !between++ && work_busy());
    if (erase) assert(work_idle() && erase_quiet() && fs.reclaim);
}
void g1_wake(enum G1Task task)
{
    assert(task == G1_STORAGE && !posted);
    posted = 1;
}
void g1_pass(void)
{
    assert(worker && !storage.paused && work_busy() && !storage.done && ++passes < 4096);
    if (pause_next && between) { storage_pause(1); pause_next = 0; }
    between = 0;
    if (edits) {
        /* Simulate a SONG-only edit, invisible to loop generation. */
        song[7] ^= 1;
        edits = 0;
    }
    if (storage.op == WORK_GC) quiet = 0;
    now += 16;
    work_service();
    assert(!posted && work_busy());
}
unsigned g1_wait(uint32_t ms)
{
    assert(ms == UINT32_MAX);
    if (storage.parked) {
        assert(storage.paused && !posted);
        ++parks;
#ifdef G1_APP_HOST
        control_drain();
        control_drain(); /* still parked; don't ring the doorbell twice */
#else
        work_service();
        assert(!posted);
        storage_pause(0);
#endif
        assert(posted);
    } else if (storage.waiting) {
        assert(!quiet && fs.reclaim);
        ++erase_waits;
        now += 16;
        work_service();
        assert(!posted);
        quiet = 1; permit = 0; now += 16;
        work_service(); /* audio quiet but recent input or pending command */
        assert(!posted);
        permit = 1; now += 250;
        work_service();
        assert(posted);
        storage_pause(1); /* before the worker consumes the erase wake */
    }
    if (!posted) longjmp(blocked, 1);
    posted = 0;
    return 1;
}
static void run_worker(void)
{
    assert(posted && work_busy());
    between = passes = 0; worker = 1;
    if (!setjmp(blocked)) g1_storage_task(NULL);
    worker = 0;
    assert(storage.done && work_busy() && !posted);
}
#ifndef G1_APP_HOST
static void run_job(void)
{
    run_worker();
    work_service();
    assert(!work_busy() && !posted);
}
/* Seed a mounted library denser than today's conservative clone admission
 * allows. All records are real; obsolete work roots occupy separate sectors,
 * so a collection would spend at least as many pages as it recovered. */
static void dense_volume(void)
{
    memset(flash, 255, sizeof flash);
#ifdef G1_LIBRARY
    /* Model migration with every additional sector still occupied. */
    for (unsigned s = FS_ORIGINAL; s < FS_N; s++) flash[4096*fs_sector(s)] = 0;
#endif
    assert(!fs_mount());
    notes_n = sizeof notes;
    for (unsigned k = 1; k <= 4; ++k) {
        for (unsigned i = 0; i < sizeof notes; ++i) notes[i] = (uint8_t)(i + k);
        for (unsigned i = 0; i < sizeof song; ++i) song[i] = (uint8_t)(i + k);
        for (unsigned i = 0; i < sizeof state_bytes; ++i) state_bytes[i] = (uint8_t)(i + k);
        assert(work_capture());
        assert(!fs_write(FS_WORK, (const uint8_t *)&work_image, storage.size));
        if (k == 4) break;
        assert(!fs_prepare_page(-1));
        memcpy(fs.page, fs_at(fs.root[FS_WORK]), 256);
        fs_putid(fs.page + 8, ++fs.high);
        fs_set_entry(fs.page, fs_legacy_entry(k));
        assert(fs_append(fs.page, -1));
    }
    work_boot(0);
    assert(!fs.blocked && storage.free < FS_KEEP + FS_WORK_PAGES && project_exists(3));
    quiet = 1; now += 16;
    work_service();
    assert(storage.op == WORK_GC);
    run_job();
    assert(storage.stalled && storage.status == FS_SPACE);
    for (unsigned i = 0; i < sizeof notes; ++i) notes[i] ^= 128;
    ++generation;
    dirty = asked = 1;
    now += 16;
    work_service();
    run_job();
    assert(storage.stalled && work_pending == 2 && storage.status == FS_SPACE);
}
static void retry_test(void)
{
    dense_volume();
    unsigned writes = ops;
    now += 500;
    work_service();
    assert(!posted);
    btn_was = 1u << B_SAVE;
    assert(!project_input(0, 0)); /* another SAVE despite sticky save_asked */
    btn_was = 0;
    now += 16;
    work_service();
    run_job();
    assert(work_pending == 2 && ops == writes);
    song[0]++;
    now += 16;
    work_service();
    run_job();
    assert(work_pending == 2 && ops == writes);
    /* A state-only edit triggers re-evaluation; recompressible notes of
     * identical length now fit without invading the GC reserve. */
    state_bytes[0]++;
    memset(notes, 0, sizeof notes);
    now += 16;
    work_service();
    run_job();
    assert(!dirty && !storage.stalled && fs_free() >= FS_KEEP);
    dense_volume();
    ++generation;
    notes_n = 12;
    now += 16;
    work_service();
    run_job();
    assert(!dirty && storage.status == FS_OK);
    dense_volume();
    quiet = 1;
    project = 3;
    assert(!project_submit(WORK_DELETE));
    run_job();
    assert(!project_exists(3) && !work_pending && !storage.stalled && dirty);
    now += 16;
    work_service();
    assert(storage.op == WORK_GC);
    run_job();
    assert(storage.status == FS_OK && !fs.blocked);
}
static void storage_test(void)
{
    memset(flash, 255, sizeof flash);
    quiet = 1;
    work_boot(0);
    assert(!fs.blocked && !work_busy() && !posted);
    assert(!project_input(0, 0));
    for (unsigned i = 0; i < sizeof notes; ++i) notes[i] = (uint8_t)i;
    interrupted = asked = dirty = 1;
    now += 16;
    work_service();
    assert(!posted && !work_busy() && dirty);
    now += 16;
    work_service();
    storage_pause(1); /* dispatched, but worker has not run yet */
    pause_next = edits = 1;
    run_job();
    assert(parks == 2 && passes > 70 && !acks && dirty && asked);
    assert(!fs_read(FS_WORK, collect, 0, -1) && result[storage.song_at + 7] == 0);
#ifdef G1_LIBRARY
    assert(rd32(result + 12 + sizeof state_bytes) == sound_selected());
#endif
    assert(!memcmp(result + 12 + rd32(result+4), notes, sizeof notes));
    now += 16;
    work_service();
    run_job();
    assert(acks == 1 && !dirty && !asked && song[7] == 1);
    project = 32;
    assert(!project_submit(WORK_COPY));
    run_job();
    assert(project_exists(32));
    project = 32;
    assert(!project_submit(WORK_LOAD));
    run_job();
    assert(restarts == 1 && fs.blocked);
    work_boot(0);
    assert(!fs.blocked && project_exists(32) && song[7] == 1);
    project = 32;
    assert(!project_submit(WORK_DELETE));
    run_job();
    assert(!project_exists(32));
    /* Leave several stale records together, independent of sector alignment. */
    for (unsigned i = 1; i <= 8; ++i) {
        state_bytes[0] = (uint8_t)i;
        dirty = asked = 1;
        now += 16;
        work_service();
        run_job();
    }
    storage_post(WORK_GC, 0);
    run_job();
    assert(erase_waits == 1 && parks == 3 && !fs.reclaim && !fs.blocked);
    work_boot(0);
    assert(!project_exists(32) && song[7] == 1);
    assert(state_bytes[0] == 8);
    /* Exhaust foreground headroom in playback. No repeated capture/wake
     * on FS_SPACE; once quiet, one maintenance request resumes progress. */
    quiet = 0;
    for (unsigned i = 1; i <= FS_N && work_pending != 2; i++) {
        for (unsigned j = 0; j < sizeof notes; ++j) notes[j]++;
        ++generation;
        dirty = asked = 1;
        now += 16;
        work_service();
        run_job();
    }
    assert(dirty && work_pending == 2 && storage.status == FS_SPACE);
    now += 500;
    work_service();
    assert(!posted);
    quiet = 1;
    now += 16;
    work_service();
    assert(storage.op == WORK_GC);
    run_job();
    assert(!work_pending && dirty && !fs.blocked && erase_waits == 2);
    retry_test();
    puts("Storage: immutable capture, projects, OTA pause, silent GC and low-space retries OK");
}
#endif
