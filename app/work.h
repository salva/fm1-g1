/* One publication contains state, notes and SONG. A valid work root is the
 * activation point; there is no second flag to keep in sync with it. */
#define WORK_MAGIC 0x31573147u /* G1W1 */
static struct {
    uint8_t head[12];
    uint32_t state[PLAT_STORE_MAX / 4];
#ifdef G1_FREERTOS
    uint8_t tail[H1_LOOP_MAX + H1_SONG_MAX];
#endif
} work_image;
#define work_head work_image.head
#define work_state work_image.state
static uint32_t work_gen, work_wait;
static int work_pending;
static unsigned project_save;
#if G1_CTL_VM
/* Native selection also gates MTP journal reads while the browser is open. */
static unsigned project;
#elif !defined(G1_APP_HOST)
static unsigned project, confirm, wait_release;
static uint32_t confirm_at;
#endif

#ifdef G1_MTP
#include "mtp.h"
#endif
enum WorkOp { WORK_NONE, WORK_SAVE, WORK_COPY, WORK_LOAD, WORK_DELETE, WORK_GC
#ifdef G1_MTP
    , WORK_MTP
#endif
};
#if G1_FORTH
#include "../core/forth/policy.h"
#else
static unsigned policy_slot(int current, int delta)
{
    int slot = current + delta;
    return slot < 1 ? 1 : slot > 32 ? 32 : slot;
}
static unsigned policy_confirm(unsigned pending, uint32_t elapsed, int moved)
{
    return moved || elapsed > 3000u ? 0 : pending;
}
static unsigned policy_project(unsigned request, unsigned pending, int exists, int busy)
{
    if (busy) return 3;
    if (!exists) return request == 1 ? 2 : 0;
    return request == pending ? 2 : 1;
}
static unsigned policy_prompt(unsigned pending, int exists) { return pending ? pending : exists ? 4 : 0; }
#ifdef G1_FREERTOS
static int policy_collect(int reclaim, int after_gc, int stalled, int low)
{
    return reclaim || (!after_gc && !stalled && low);
}
static int policy_retry(int released, int asked, int previous) { return released || (asked && !previous); }
static int policy_autosave(int loop, int idle, int asked, uint32_t elapsed)
{
    return asked || (elapsed >= 350 && (idle || loop));
}
#endif
#endif
#ifdef G1_FREERTOS
#include "rtos/storage.h"
#else
static uint32_t work_input;
static int work_begin(void);
static int work_busy(void) { return fs.tx.busy || fs.reclaim; }
static int project_exists(unsigned k)
{
    return fs.root[k] && fs_at(fs.root[k])[4] == FS_ROOT;
}
static int project_submit(enum WorkOp op)
{
    int status;
    if (op == WORK_COPY) {
        status = work_begin();
        if (status == FS_OK) project_save = project;
    } else if (op == WORK_LOAD) {
        status = fs_publish(FS_WORK, (int)project);
        if (status == FS_OK) { fs.blocked = 1; plat_restart(); }
    } else status = fs_publish(project, -1);
    return status;
}
#endif
#if !defined(G1_APP_HOST) && !G1_CTL_VM
static void project_show(const char *label)
{
    char text[17] = "00 ";
    unsigned n = 3;
    text[0] = (char)('0' + project / 10); text[1] = (char)('0' + project % 10);
    while (*label && n < 16) text[n++] = *label++;
    text[n] = 0;
    h1_toast(text);
}
/* EDIT then SAVE: modal library. Consume the entire chord, including its
 * releases, so SAVE cannot also trigger a hold-reset. Loads take effect at
 * a controlled restart: h1_state_load is only legal before audio starts. */
static int project_input(uint32_t keys, uint32_t buttons)
{
    unsigned chord = (1u << B_EDIT) | (1u << B_SAVE);
    unsigned down = buttons & ~btn_was;
    int delta, status;
    if (!project && !wait_release) {
#ifdef G1_FREERTOS
        /* SAVE is a release action; save_asked stays set after FS_SPACE. */
        if (btn_was & ~buttons & (1u << B_SAVE)) storage.retry = 1;
#endif
        if (buttons != chord || !(down & (1u << B_SAVE)) || keys || keys_was || (btn_was & ~(1u << B_EDIT))) return 0;
        if (btn_was) h1_cancel_edit();
        wait_release = 1;
        if (fs.blocked) h1_toast("G1FS READ ONLY");
        else if (!h1_loop_quiet() || h1_voices_active() || work_busy()) h1_toast("STOP AND RETRY");
        else { project = 1; confirm = 0; }
    }
    delta = plat_enc(EN_SELECT);
    for (unsigned i = 0; i < NE; i++) if (i != EN_SELECT) (void)plat_enc(i);
    if (wait_release) {
        if (!buttons && !keys) wait_release = 0;
        return 1;
    }
    if (project_save) { project_show("SAVING"); return 1; }
    if (down & (1u << B_HOME)) {
        project = confirm = 0; wait_release = 1; h1_toast("HOME"); return 1;
    }
    if (delta) {
        project = policy_slot(project, delta);
        if (!project) { wait_release = 1; return 1; }
    }
    if (confirm) confirm = policy_confirm(confirm, plat_ms() - confirm_at, delta != 0);
    unsigned request = down == (1u << B_SAVE) ? 1 : down == (1u << B_EDIT) ? 2 : down == (1u << B_REC) ? 3 : 0;
    int exists = project_exists(project);
    if (request) {
        switch (policy_project(request, confirm, exists, work_busy() || h1_voices_active() || !h1_loop_quiet())) {
        case 3: h1_toast("BUSY"); return 1;
        case 1: confirm = request; confirm_at = plat_ms(); break;
        case 2:
            confirm = 0;
            status = project_submit(request == 1 ? WORK_COPY : request == 2 ? WORK_LOAD : WORK_DELETE);
            if (!project_save) {
                project = 0; wait_release = 1;
                h1_toast(status == FS_OK ? "DELETED" : status == FS_SPACE ? "NO SPACE" : "G1FS ERROR");
            }
            return 1;
        default: confirm = 0; break;
        }
    }
    static const char *const prompts[] = {"EMPTY SAVE", "SAVE REPLACE?", "EDIT LOAD?", "REC DELETE?", "EDIT SAVE REC"};
    project_show(prompts[policy_prompt(confirm, exists)]);
    return 1;
}
#endif
typedef char work_fits_frame[H1_LOOP_MAX + H1_SONG_MAX <= H1_FB_BYTES ? 1 : -1];
typedef char work_fits_fs[sizeof work_head + PLAT_STORE_MAX + H1_LOOP_MAX + H1_SONG_MAX <= FS_MAX ? 1 : -1];

/* Borrow the packed drawing surface only during work_boot, before rendering. */
static int work_sink(unsigned at, const uint8_t *p, unsigned n)
{
    uint32_t state, end;
    if (!at) {
        if (n < 12 || rd32(p) != WORK_MAGIC) return -1;
        memcpy(work_head, p, 12); at = 12; p += 12; n -= 12;
    }
    state = rd32(work_head + 4);
    if (state > sizeof work_state || rd32(work_head + 8) > H1_LOOP_MAX + H1_SONG_MAX) return -1;
    end = 12 + state;
    if (at < end) {
        unsigned take = n < end - at ? n : end - at;
        memcpy((uint8_t *)work_state + at - 12, p, take);
        p += take; at += take; n -= take;
    }
    if (n) {
        if (at < end || at - end + n > rd32(work_head + 8)) return -1;
        memcpy(h1_boot_scratch() + (at - end), p, n);
    }
    return 0;
}
static int work_load(void)
{
    unsigned length = rd32(fs_at(fs.root[FS_WORK]) + 24);
    if (length < 12 || fs_read(FS_WORK, work_sink, 0, -1) ||
        12 + rd32(work_head + 4) + rd32(work_head + 8) != length) return -1;
#ifdef G1_LIBRARY
    if (rd32(work_head + 4) == 3348) {
        if (h1_state_load(work_state, 3344) || h1_loop_load(h1_boot_scratch(), rd32(work_head + 8))) return -1;
        sound_restore(work_state[3344/4]);
        return 0;
    }
#endif
    return h1_state_load(work_state, rd32(work_head + 4)) || h1_loop_load(h1_boot_scratch(), rd32(work_head + 8));
}
#ifndef G1_FREERTOS
static int work_begin(void)
{
    FsSpan src[4];
    work_gen = h1_loop_gen();
    work_input = g1_activity;
    src[0].p = work_head; src[0].n = 12;
    src[1].p = h1_state(&src[1].n);
    if (src[1].n > sizeof work_state) return FS_BAD;
    memcpy(work_state, src[1].p, src[1].n);
    src[1].p = (const uint8_t *)work_state;
    src[2].p = h1_loop(&src[2].n);
    src[3].p = h1_song(&src[3].n);
    wr32(work_head, WORK_MAGIC); wr32(work_head + 4, src[1].n); wr32(work_head + 8, src[2].n + src[3].n);
    return fs_begin(FS_WORK, src);
}
#endif
static int work_legacy(void)
{
    unsigned i, best = 0, seq = 0;
    const uint8_t *lp = 0;
    int n = plat_store_load(OBJ_STATE, work_state, sizeof work_state);
    if (n > 0 && h1_state_load(work_state, (uint32_t)n)) return -1;
    for (i = 0; i < RING_SLOTS; i++) {
        uint32_t off = 0, len = 0, order = 0;
        ring_scan(i, &off, &len, &order);
        if (len && (!lp || (int32_t)(order - seq) > 0)) {
            lp = plat_data(ring_off(i) + off + RING_BODY); best = len; seq = order;
        }
    }
    if (lp) return h1_loop_load(lp, best);
    n = plat_store_load(OBJ_LOOP, work_state, sizeof work_state);
    return n > 0 ? h1_loop_load(work_state, (uint32_t)n) : 0;
}
static void work_mount(int safe)
{
    int status;
    work_pending = 0;
#if !defined(G1_APP_HOST) && !G1_CTL_VM
    project = confirm = project_save = wait_release = 0;
#endif
    if (safe) { memset(&fs, 0, sizeof fs); fs.blocked = 1; return; }
#ifdef G1_INIT
    status = FS_OK; /* Already mounted before startup.fs. */
#else
    status = fs_mount();
#endif
#ifdef G1_DYNAMIC
    /* A migration must deliver a complete library. Never interpret a torn
     * new volume as an empty H1 device and autosave defaults over it. */
    if (status != FS_OK || !fs.root[FS_WORK] || work_load()) fs_fail();
    return;
#else
    if (status != FS_OK) { (void)work_legacy(); return; }
    if (fs.root[FS_WORK]) {
        if (work_load()) fs_fail();
        return;
    }
    /* No work root yet. Never reimport over another mounted library. */
    for (unsigned k = 1; k < FS_KEYS; k++) if (fs.root[k]) { fs_fail(); return; }
    if (fs.reclaim || work_legacy()) { fs_fail(); return; }
#ifdef G1_FREERTOS
    if (!work_capture()) { fs_fail(); return; }
    status = fs_write(FS_WORK, (const uint8_t *)&work_image, storage.size);
#else
    if (work_begin() != FS_OK) { fs_fail(); return; }
    do { status = fs_step(); } while (status == FS_BUSY);
#endif
    if (status != FS_OK || fs_mount() != FS_OK || !fs.root[FS_WORK] || work_load()) fs_fail();
#endif
}
static void work_boot(int safe)
{
#ifdef G1_FREERTOS
    memset(&storage, 0, sizeof storage);
#if defined(G1_APP_HOST) || G1_CTL_VM
    control_storage_reset();
#endif
#endif
    work_mount(safe);
#ifdef G1_FREERTOS
    storage_refresh();
#endif
}
#ifndef G1_FREERTOS
static void work_service(void)
{
    int idle = h1_loop_quiet() && h1_silent() && !h1_voices_active() && !keys_was && !btn_was;
    int status;
    if (fs.blocked) { project = project_save = 0; if (h1_state_asked()) h1_toast("G1FS READ ONLY"); return; }
    if (fs.tx.busy) {
        /* Holds and MIDI can edit the state without a new panel edge. Never
         * acknowledge such an edit with the preceding snapshot's root. */
        if (h1_taking() || work_gen != h1_loop_gen() || (!project_save && work_input != g1_activity) ||
            (fs.tx.offset == fs.tx.size && !fs.tx.bytes &&
             memcmp(work_state, h1_state(0), fs.tx.src[1].n))) {
            if (project_save) { project = project_save = 0; h1_toast("SAVE CANCELLED"); }
            fs.tx.busy = 0; /* an edit superseded the snapshot, no root */
            work_pending = 0;
            return;
        }
        status = fs_step();
        if (status == FS_OK) {
            if (project_save) {
                status = fs_publish(project_save, FS_WORK);
                project_save = project = 0; wait_release = 1;
                h1_toast(status == FS_OK ? "PROJECT SAVED" : status == FS_SPACE ? "NO SPACE" : "G1FS ERROR");
            } else if (h1_state_asked()) h1_toast("SAVED");
            h1_loop_saved(); h1_state_saved(); work_pending = 0;
        } else if (status != FS_BUSY) h1_toast("G1FS SAVE ERROR");
        return;
    }
    if (fs.reclaim || fs_free() < FS_KEEP + FS_WORK_PAGES + 14) {
        if (idle) {
            /* Provision untouched sectors before GC uses them for copies. */
            for (unsigned s = 0; s < FS_N && !fs.reclaim; s++) if (!fs.ready[s] && !fs.used[s]) {
                if (fs_open_sector(s, ++fs.high, 0)) fs_fail();
                return;
            }
            status = fs_gc();
            if (status == FS_IO) h1_toast("G1FS SAVE ERROR");
            if (status != FS_SPACE) return;
        }
        if (fs.reclaim) return;
    }
    if (h1_taking()) return;
    if (!h1_loop_dirty() && !h1_state_dirty()) { work_pending = 0; return; }
    if (!work_pending) { work_pending = 1; work_wait = plat_ms(); }
    if (!h1_state_asked() && plat_ms() - work_wait < 350) return;
    if (!idle && !h1_loop_dirty() && !h1_state_asked()) return;
    status = work_begin();
    if (status == FS_SPACE) {
        if (work_pending == 1) h1_toast("STOP TO SAVE");
        work_pending = 2;
    } else if (status != FS_OK) { fs_fail(); h1_toast("G1FS SAVE ERROR"); }
}
#endif
#ifdef PLAT_HOST
static int fs_expect(const char *a, const char *b)
{
    unsigned n;
    if (!strcmp(a, "fs_busy")) n = work_busy();
    else if (!strcmp(a, "fs_blocked")) n = fs.blocked;
    else if (!strcmp(a, "project1")) n = project_exists(1);
    else return 0;
    if (n != strtoul(b, 0, 0)) { printf("FAIL expect %s %s, got %u\n", a, b, n); exit(1); }
    return 1;
}
static void ring_dump(void)
{
#if defined(G1_APP_HOST) || G1_CTL_VM
    unsigned project = control_observe(0), confirm = control_observe(1);
#endif
#ifdef G1_FREERTOS
    printf("project=%u first=%u confirm=%u toast=%s\n", project, project_exists(1), confirm, h1_toast_now());
    printf("G1FS: free=%u busy=%u blocked=%u\n", storage.free, work_busy(), fs.blocked);
#else
    printf("project=%u first=%u confirm=%u toast=%s\n", project, fs.root[1], confirm, h1_toast_now());
    printf("G1FS: work=%u free=%u busy=%u blocked=%u\n", fs.root[FS_WORK], fs_free(), fs.tx.busy, fs.blocked);
#endif
}
#endif
#undef work_head
#undef work_state
