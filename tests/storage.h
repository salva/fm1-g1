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
static uint8_t state_bytes[3344], notes[H1_LOOP_MAX], song[H1_SONG_MAX], scratch[H1_FB_BYTES];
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
static const void *h1_loop(uint32_t *n)
{
    if (interrupted) { interrupted = 0; ++pf_blocks; }
    *n = sizeof notes;
    return notes;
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
    assert(n == sizeof notes + sizeof song);
    memcpy(notes, p, sizeof notes);
    memcpy(song, (const uint8_t *)p + sizeof notes, sizeof song);
    return 0;
}
static uint32_t plat_ms(void) { return now; }
static int plat_enc(unsigned i) { (void)i; return 0; }
static int plat_store_load(int k, void *p, unsigned n) { (void)k; (void)p; (void)n; return 0; }
static unsigned ring_off(unsigned i) { return i; }
static void ring_scan(unsigned i, uint32_t *a, uint32_t *b, uint32_t *c)
{ (void)i; (void)a; (void)b; (void)c; }
static void service_restart(void) { ++restarts; }
#include "../app/work.h"

static jmp_buf blocked;
static unsigned posted, worker, between, passes, edits, erase_waits;
static void check_io(int erase)
{
    if (!storage.op) return; /* direct NOR tests and synchronous migration */
    assert(worker && !between++ && work_busy());
    if (erase) assert(work_idle() && fs.reclaim);
}
void g1_wake(enum G1Task task)
{
    assert(task == G1_CONTROL || task == G1_STORAGE);
    if (task == G1_STORAGE) { assert(!posted); posted = 1; }
}
void g1_pass(void)
{
    assert(worker && work_busy() && !storage.done && ++passes < 4096);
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
    if (storage.waiting) {
        assert(!quiet && fs.reclaim);
        ++erase_waits;
        now += 16;
        work_service();
        assert(!posted);
        quiet = 1; now += 16;
        work_service();
        assert(posted);
    }
    if (!posted) longjmp(blocked, 1);
    posted = 0;
    return 1;
}
static void run_job(void)
{
    assert(posted && work_busy());
    between = passes = 0; worker = 1;
    if (!setjmp(blocked)) g1_storage_task(NULL);
    worker = 0;
    assert(storage.done && work_busy() && !posted);
    work_service();
    assert(!work_busy() && !posted);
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
    edits = 1;
    run_job();
    assert(passes > 70 && !acks && dirty && asked);
    assert(!fs_read(FS_WORK, collect, 0, -1) && result[storage.song_at + 7] == 0);
    assert(!memcmp(result + 12 + sizeof state_bytes, notes, sizeof notes));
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
    assert(erase_waits == 1 && !fs.reclaim && !fs.blocked);
    work_boot(0);
    assert(!project_exists(32) && song[7] == 1);
    assert(state_bytes[0] == 8);
    /* Exhaust foreground headroom in playback. No repeated capture/wake
     * on FS_SPACE; once quiet, one maintenance request resumes progress. */
    quiet = 0;
    for (unsigned i = 1; i <= 8 && work_pending != 2; i++) {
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
    puts("Storage: interrupted capture, immutable save, projects, bounded GC and silence gate OK");
}
