/* h1 on the FM-1 (fm1-base). The whole firmware is the portable core in ../core; this file only
 * passes the panel in, and the sound, the lights and the changed parts of the picture out. */
#include "app.h"
#include "../core/h1.h"
#if G1_FORTH
#include "../core/forth/policy.h"
#else
/* Reference policy for native-only builds. */
static unsigned policy_usb(int msg, int named)
{
    return msg == USBH_MSG_MIDI ? (named ? 1 : 2) : msg == USBH_MSG_NOMIDI ? 3 :
           msg == USBH_MSG_LOW ? 4 : msg == USBH_MSG_LOST ? 5 : 0;
}
static unsigned policy_announce(int where, int changed, int navigated, int layers)
{
    return layers | (where || changed ? 2 : 0) | (where || navigated ? 4 : 0);
}
static int policy_knob(int k, int changed, int quiet)
{
    return changed && !quiet && k != H1_ENC_PRESET && k != H1_ENC_ALGO;
}
static unsigned policy_fps(unsigned frames, unsigned ms) { return ms ? (frames*1000u + ms/2)/ms : 0; }
static unsigned policy_millis(unsigned us, unsigned n) { return (us/n + 500)/1000; }
static unsigned policy_load(unsigned us, unsigned n, unsigned budget) { return n ? (us/n)*100u/budget : 0; }
static unsigned policy_traffic(unsigned bytes, unsigned n) { return (bytes/n + 512)/1024; }
static unsigned policy_rectangles(unsigned count, unsigned n) { return (count + n/2)/n; }
#endif
#ifdef G1_FREERTOS
#include "rtos/scheduler.h"
#endif

static struct { uint32_t bytes, rects; } sent;

/* ---- how long things take ---------------------------------------------------------------------
 * Measured all the time (three clock reads a frame, two a block of sound). MIDI CC 119 from the
 * computer makes a listening screen reader say the numbers since the last time it was asked:
 *   PERF. FPS n. DRAW avg MAX max. SEND avg MAX max. AUDIO avg MAX max. KB n RECTS n. STACK main interrupt
 * DRAW and SEND are milliseconds a frame (drawing, then comparison and transfer through final DMA sync);
 * KB and RECTS are planned traffic, including any transfers aborted on timeout;
 * AUDIO is the share of each block's time the sound took, in percent; STACK is the bytes of the main
 * loop's and the interrupts' stacks that have never been used since the start. */
#define US(t) ((t) / PLAT_TICKS_PER_US)
static struct { uint32_t frames, draw, draw_max, send, send_max, since_ms; } pf;
static volatile uint32_t pf_blocks, pf_audio, pf_audio_max, pf_block_us = 5805u;
static uint8_t pf_ask;

/* ---- the panel ------------------------------------------------------------------------------ */
static uint32_t keys_was, btn_was;
static uint32_t g1_activity;
static uint32_t last_usb, stale_usb, input_ms;
#ifdef G1_FREERTOS
static struct {
    uint32_t last, gap, peak, drops;
} scan;
#endif
static int host_was;
static float gain_now;
static int g1_hold(void);
static void comms_reset(void);
#ifdef G1_FREERTOS
static void service_restart(void);
static int erase_quiet(void);
#endif

/* USB MIDI and TRS share the platform FIFO. Leaving it full also stops
 * incoming backup SysEx. Drain only the packets present at this boundary. */
static void discard_midi(void)
{
    uint32_t pkt, n = mi_w - mi_r;
    if (n > MQ) n = MQ;
    while (n-- && plat_midi_in(&pkt, 0)) {}
    stale_usb = 0;
}

static int backup_quiet(void)
{
    return !h1_events_pending() && !plat_keys() && !plat_buttons();
}

/* MIDI in (USB and the TRS jack): read here, in the main loop, because the core's event queue has one
 * writer and the panel is it */
static void midi_drain(uint32_t budget)
{
    uint32_t pkt;
    int port;
    while (budget-- && plat_midi_in(&pkt, &port)) {
        if (stale_usb) {
            stale_usb--;
            if (port == PORT_USB) continue;
        }
        if (((pkt >> 8) & 0xFFu) < 0xF8u)
            g1_activity = plat_ms();
        if (((pkt >> 8) & 0xF0u) == 0xB0u && ((pkt >> 16) & 0xFFu) == 119u)
            pf_ask = 1;                                     /* (see "how long things take") */
        else
            h1_midi((uint8_t)(pkt >> 8), (uint8_t)(pkt >> 16), (uint8_t)(pkt >> 24));
    }
}

static void midi_in(void)
{
#ifdef G1_FREERTOS
    uint32_t queued = mi_w - mi_r;
    if (queued > scan.peak) scan.peak = queued;
    midi_drain(queued > 24 ? 16 : 8);
#else
    midi_drain(UINT32_MAX);
#endif
}
static void speak(void);

/* USB host (fm1.toml usb_host): the core asks with OCT- and OCT+ held (h1_usb_host_fn), the platform switches
 * the port, and what it finds is told as a toast. A device lost, or the mode changed: its notes let go. */
static void usb_host(int on) { plat_usb_host(on); }
static void usb_tell(const char *s)             /* on the screen, and to the reader */
{
    h1_toast(s);
    if (ann_on())
        ann_say(s, 0, ANN_NOW);
}
static void usb_news(void)
{
    if (h1_usb_host() != host_was) {             /* (the core's own toast says it on the screen) */
        host_was = h1_usb_host();
        if (ann_on())
            ann_say(host_was ? "USB HOST" : "USB COMPUTER", 0, ANN_NOW);
    }
    int msg = plat_usb_host_msg();
    if (msg) {
        _Static_assert(USBH_MSG_MIDI == 3 && USBH_MSG_NOMIDI == 4 &&
                       USBH_MSG_LOW == 5 && USBH_MSG_LOST == 6, "policy.fs USB messages");
        static const char *const labels[] = {0, 0, "KEYBOARD", "NOT MIDI", "NOT SUPPORTED", "UNPLUGGED"};
        const char *name = msg == USBH_MSG_MIDI ? plat_usb_host_name() : 0;
        unsigned label = policy_usb(msg, name && name[0]);
        if (label) usb_tell(label == 1 ? name : labels[label]);
    }
}

#if defined(G1_APP_HOST) || G1_CTL_VM
static void control_boot(void);
static void control_turn(unsigned frame, uint32_t keys, uint32_t btn, uint32_t now);
static unsigned control_observe(unsigned confirmation);
static void input(unsigned frame)
#else
static int project_input(uint32_t keys, uint32_t buttons);
static void input(void)
#endif
{
#ifdef G1_FREERTOS
    uint32_t ticks = plat_ticks24(), elapsed = US(ticks - scan.last);
    if (elapsed > scan.gap) scan.gap = elapsed;
    scan.last = ticks;
#if !defined(PLAT_HOST) && FM1B_TRS
    /* A lost TRS off can strand a note. Drop the broken FIFO prefix
     * before cutting the audio queue, never a later note after the cut. */
    uint32_t drops = *(volatile uint32_t *)&um.drops;
    if (drops != scan.drops) {
        scan.drops = drops;
        discard_midi();
        h1_panic();
    }
#endif
#endif
    uint32_t keys = plat_keys(), btn = plat_buttons(), k;
    uint32_t session = plat_usb_session();
    if (plat_usb_lost() || (last_usb && last_usb != session)) {
        stale_usb = mi_w - mi_r;
        h1_panic();
    }
    last_usb = session;
    uint32_t now = plat_ms();
#if defined(G1_APP_HOST) || G1_CTL_VM
    (void)k;
    control_turn(frame, keys, btn, now);
#else
    if (now != input_ms) {
        input_ms = now;
        h1_control_tick(now);
    }
    if (keys != keys_was || btn != btn_was)
        g1_activity = plat_ms();
    if (project_input(keys, btn)) {
        keys_was = keys; btn_was = btn; midi_in(); return;
    }
    for (k = 0; k < NKEYS; k++)
        if ((keys ^ keys_was) >> k & 1u)
            h1_key((int)k, (int)(keys >> k & 1u));
    for (k = 0; k < NB; k++)
        if ((btn ^ btn_was) >> k & 1u)
            h1_button((int)k, (int)(btn >> k & 1u));       /* B_* and H1_BTN_* are the same order */
    for (k = 0; k < NE; k++) {
        int32_t d = plat_enc((int)k);                       /* EN_* and H1_ENC_* too */
        if (d) {
            g1_activity = plat_ms();
            h1_encoder((int)k, (int)d);
        }
    }
    keys_was = keys;
    btn_was = btn;
    midi_in();
#endif
}

/* ---- fm1-base's calls ----------------------------------------------------------------------- */
/* A start that crashes or hangs in its first 30 seconds is counted by the platform, and two in a row are
 * safe mode. After one, the next start leaves the saved state alone and comes up as new, so nothing h1
 * has saved can keep it from starting. (The save itself stays until the next change is saved over it.) */
#ifdef PLAT_HOST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void ring_dump(void);
static int fs_expect(const char *a, const char *b);
static void run_ms(uint32_t ms);
static int host_bad_start;                                  /* the tests' "badstart": the next start is one */
#ifdef G1_FREERTOS
static int host_stop_after_write;
#endif
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)c; (void)d;
    if (!strcmp(cmd, "wait_write")) {
        /* Stop at the next actual flash operation. The two schedulers
         * deliberately have different write rates. */
        uint32_t before = data_writes;
#ifdef G1_FREERTOS
        host_stop_after_write = 1;
#endif
        for (unsigned i = 0; i < 2000 && before == data_writes; i++) run_ms(1);
#ifdef G1_FREERTOS
        host_stop_after_write = 0;
#endif
        if (before == data_writes) {
            puts("FAIL no flash write in 2 s");
            exit(1);
        }
        return 1;
    }
    if (!strcmp(cmd, "expect") && fs_expect(a, b)) return 1;
    if (!strcmp(cmd, "expect") && !strcmp(a, "panel")) {
        /* Check every simulated LCD pixel after the completed transfer,
         * including clean regions that were not in the last dirty queue. */
        const uint8_t *packed = h1_panel();
        const uint16_t *palette = h1_panel_palette();
        for (unsigned i = 0; i < H1_W * H1_H; i++) {
            unsigned index = (packed[i / 2] >> ((i & 1u) * 4)) & 15u;
            unsigned pixel = palette[index];
            if (fb[i] != (uint16_t)((pixel << 8) | (pixel >> 8))) {
                printf("FAIL panel x=%u y=%u index=%u\n", i % H1_W, i / H1_W, index);
                exit(1);
            }
        }
        return 1;
    }
    if (!strcmp(cmd, "expect") && !strcmp(a, "loop_size")) {   /* expect loop_size N: the loop's saved bytes */
        uint32_t size = 0;
        (void)h1_loop(&size);
        if (size != (uint32_t)strtoul(b, 0, 0)) {
            printf("FAIL expect loop_size == %s, got %u\n", b, (unsigned)size);
            exit(1);
        }
        printf("  ok loop_size == %u\n", (unsigned)size);
        return 1;
    }
    if (!strcmp(cmd, "ring")) {                  /* G1FS diagnostic */
        ring_dump();
        return 1;
    }
    if (strcmp(cmd, "badstart"))
        return 0;
    host_bad_start = 1;
    return 1;
}
static int last_start_failed(void)
{
    int f = host_bad_start;
    host_bad_start = 0;
    return f;
}
#else
static int last_start_failed(void) { return bootguard.failed != 0; }
#endif

/* The second core, in a build that has it (fm1.toml cpu2 = true; FM1B_CPU2=0 in the build's environment makes
 * one without): the core's render hands it every other voice. Where it does not start, or once it has been given up, the
 * first core does all of them, as in a build without it. The sound is the same either way. */
#ifndef FM1B_CPU2
#define FM1B_CPU2 0
#endif
#define TWO_CORES FM1B_CPU2
#if TWO_CORES
static int core2_run(void (*fn)(uint32_t), uint32_t arg) { return plat_cpu2_on() && plat_cpu2_run(fn, arg); }
static int core2_wait(void) { return plat_cpu2_wait(); }
#endif

/* MIDI out, to the computer over USB (the FM-1's TRS jack is an input only): the core's notes from the render,
 * its knobs from the main loop; plat_midi_send takes both. With nobody listening there is no room, and nothing
 * is queued. A note-on or a knob goes only while there is room to spare, so the queue never fills with them
 * and leaves a note-off out (a note the computer would then hold for ever). */
#define MIDI_SPARE 16u
static void midi_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint32_t pkt = (uint32_t)(status >> 4) | (uint32_t)status << 8 | (uint32_t)d1 << 16 | (uint32_t)d2 << 24;
    uint32_t room = plat_midi_out_room(TO_USB);
    int off = (status & 0xF0u) == 0x80u || ((status & 0xF0u) == 0xB0u && d1 == 123u);
    if (off ? room > 0u : room > MIDI_SPARE)
        plat_midi_send(pkt, TO_USB);
}

/* Legacy H1 ring: migration is read-only, including stale and torn slots. */
#define RING_SECT 5u
#define RING_SLOTS 4u
#define RING_SLOT_BYTES (RING_SECT * 4096u)
#define RING_BASE 0xC8000u
#define RING_BODY 256u
#define RING_MAGIC 0x524C3148u
#define RING_DEAD 0x584C3148u
#define RING_PAGE 256u
#define RING_FULL RING_SLOT_BYTES
#define RING_MAX (RING_SLOT_BYTES - RING_BODY)
static uint32_t ring_off(int slot) { return RING_BASE + (uint32_t)slot * RING_SLOT_BYTES; }
static uint32_t ring_pages(uint32_t n) { return (n + RING_PAGE - 1u) & ~(RING_PAGE - 1u); }
#include "bytes.h"

/* a slot's records, read through: the newest whole one (its place, length and number, when *len is 0 or its
 * number is newer than *seq) and where the next record would go (RING_FULL when the rest is not erased:
 * a save cut off by a power-off, or another firmware's bytes) */
static uint32_t ring_scan(int slot, uint32_t *at, uint32_t *len, uint32_t *seq)
{
    const uint8_t *s = plat_data(ring_off(slot));
    uint32_t o = 0, m, n;
    if (!s)
        return RING_FULL;
    while (o + RING_BODY <= RING_SLOT_BYTES) {
        const uint8_t *h = s + o;
        m = rd32(h);
        if (m == 0xFFFFFFFFu)                        /* no header: the rest erased is room; else a cut-off save */
            return ring_blank(h, RING_SLOT_BYTES - o) ? o : RING_FULL;
        n = rd32(h + 8);
        if ((m != RING_MAGIC && m != RING_DEAD) || n > RING_MAX || o + RING_BODY + ring_pages(n) > RING_SLOT_BYTES)
            return RING_FULL;
        if (m == RING_MAGIC && n >= 12u && crc32_of(h + RING_BODY, n) == rd32(h + 12)
            && (*len == 0 || (int32_t)(rd32(h + 4) - *seq) > 0)) {
            *at = o;
            *len = n;
            *seq = rd32(h + 4);
        }
        o += RING_BODY + ring_pages(n);
    }
    return o;
}

#include "g1fs.h"
#ifdef G1_EXTENTS
#include "fs_extent.h"
#include "fs_system_files.h"
#endif
#ifdef G1_LIBRARY
uint32_t sound_selected(void);
void sound_restore(uint32_t);
#endif
#include "work.h"
#ifdef G1_MTP
#include "mtp_protocol.h"
static void service_mtp(void)
{
    /* No work between sessions until an OUT packet arrives. Still poll
     * active transactions so reset or cancellation can retire a read. */
#ifndef PLAT_HOST
    if (!mtpu.rx && !mtp.session && !mtp.phase && !mtp.received) return;
#endif
    mtp_poll(plat_ms());
}
#endif
#ifdef G1_LIBRARY
void sound_mount(const uint8_t *, unsigned);
void sound_code_window(unsigned size)
{
    extern uint32_t _rt_end[], sound_window[512];
    plat_code_window(size && size <= sizeof sound_window ?
                     (const uint8_t *)sound_window + size : (const uint8_t *)_rt_end);
}
unsigned sound_crc(const uint8_t *p, unsigned n)
{
    return ~crc32_run(crc32_run(~0u, p, 28), p+32, n-32);
}
static panel_t saved_panel;
static int panel_sink(unsigned at, const uint8_t *src, unsigned n)
{
    if (at || n != sizeof saved_panel) return -1;
    memcpy(&saved_panel, src, n);
    return 0;
}
static int library_save_panel(void)
{
    int saved = fs_write(FS_SETTINGS, (const uint8_t *)&panel, sizeof panel) == FS_OK;
#ifdef G1_MTP
    if (saved) mtp_refresh();
#endif
    return saved;
}
static void library_panel(void)
{
    if (fs.blocked) return;
    if (fs.root[FS_SETTINGS]) {
        if (!fs_read(FS_SETTINGS, panel_sink, 0, -1) && panel_valid(&saved_panel))
            panel = saved_panel;
    } else if (memcmp(&panel, &PANEL_DEFAULT, sizeof panel)) {
        (void)library_save_panel();
    }
}
#endif

static void start_engine(void)
{
    h1_init(44100);
#ifndef G1_INIT
    h1_midi_out(midi_send);
#endif
    h1_usb_host_fn(usb_host);
#if TWO_CORES
    if (plat_cpu2_set(1) == 0)  /* Only legal in the BSP app_init window. */
        h1_two_cores(core2_run, core2_wait);
#endif
}

void app_init(void)
{
    keys_was = btn_was = last_usb = pf_ask = 0;
    input_ms = plat_ms() - 1u;
    host_was = 0;
    gain_now = 0;
#ifdef PLAT_HOST
    /* The simulator resets the port on `reboot`, but not `power` or
     * plat_restart. All three start the device in USB peripheral mode. */
    usbh_reboot();
#endif
    discard_midi();
    comms_reset();
#ifdef G1_INIT
    /* Execute the verified startup words in source order. The BSP has
     * already diverted to safe_main if parsing or binding failed. */
    for (const uint8_t *action = launch.actions; *action; ++action) {
        switch (*action) {
        case START_ENGINE: start_engine(); break;
        case START_MIDI: h1_midi_out(midi_send); break;
        case START_STEMS: h1_stems(plat_usb_ch, PLAT_USB_CH_STRIDE); break;
        case START_PROJECT:
            work_boot(0);
#if defined(G1_APP_HOST) || G1_CTL_VM
            control_boot();
#endif
            break;
        case START_UI:
            library_panel();
            mtp_init_extents();
            mtp_reset();
            break;
        }
    }
#else
#ifdef G1_LIBRARY
#ifdef G1_EXTENTS
    int policy_ready = flash_ok && g1_system_start();
#else
    const uint8_t *sounds = _g1_system + ((SYS_SIZE+3u) & ~3u);
    extern uint8_t _app_xip_end[];
    sound_mount(sounds, (uintptr_t)_app_xip_end - (uintptr_t)sounds);
    /* Panel programs live for the whole boot, outside the sound session. */
    (void)g1_forth_prepare(SYS_BUTTONS);
    (void)g1_forth_prepare(SYS_TRANSPORT);
    int policy_ready = g1_forth_prepare(SYS_POLICY) != 0;
#ifdef G1_DYNAMIC
    extern unsigned sound_count;
    if (sound_count && flash_ok) {
        unsigned end = (uintptr_t)sounds - FL_XIP(0x4000u) + 0x4000u + rd32(sounds+8);
        unsigned first = ((end + 3u) & ~3u) + G1_SDK_BYTES;
        first = (first + 4095u) >> 12;
        if (first >= G1_MIN_SECTOR && first <= G1_MAX_SECTOR && !g1_plain_start(first << 12))
            g1_first = first;
    }
#endif
#endif
#endif
    start_engine();
#if PLAT_USB_CH >= 8
    h1_stems(plat_usb_ch, PLAT_USB_CH_STRIDE);          /* USB audio's channels 3..10: four stereo stems */
#endif
    int safe = last_start_failed();
#ifdef G1_LIBRARY
    /* A damaged decision program must surface as read-only, not silently
     * suppress saves while the panel still appears writable. */
    if (!policy_ready) safe = 1;
#endif
    work_boot(safe);
#if defined(G1_APP_HOST) || G1_CTL_VM
    control_boot();
#endif
#ifdef G1_LIBRARY
    library_panel();
#ifdef G1_MTP
#ifdef G1_EXTENTS
    mtp_init_extents();
#endif
    /* work_boot published the catalogue; any panel write refreshed it. */
    mtp_reset();
#endif
#endif
#endif /* G1_INIT */
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    int held = h1_global_volume();                          /* (the knob may be the instrument's just now) */
    float p = (float)held * 0.001f;                         /* (held: a position, 0..1000, as h1_master was given it) */
    /* master_q12 is already fm1-base's square of the knob's position (APP_GAIN), so a held position is squared
     * here first: the held volume is then the one the knob gave a moment ago. (It was not, and holding made
     * everything louder: #38.) */
    float c = (float)h1_volume_cap() * 0.001f;              /* PLAY's MAX VOL (0.4.0): MASTER all the way up gives
                                                             * what it gives at that place, and less below */
    float m = (held < 0 ? (float)master_q12 * (1.0f / 4096.0f) : p * p) * c * c;
    float gain = m * m;                                     /* and the square of that: MASTER's curve on the FM-1 */
    uint32_t i, t0 = plat_ticks24(), us;
#if PLAT_USB_CH >= 8
    uint32_t run = 0;
    int16_t *u = plat_usb_ch(0, &run);                      /* the stems, at MASTER too (NULL: nobody records) */
#endif
    h1_render(lr, n);                                       /* 24-bit, already limited */
    for (i = 0; i < n; i++) {
        gain_now += (gain - gain_now) * 0.004f;             /* ~5 ms: turning MASTER does not click */
        lr[2 * i] = (int32_t)((float)lr[2 * i] * gain_now);
        lr[2 * i + 1] = (int32_t)((float)lr[2 * i + 1] * gain_now);
#if PLAT_USB_CH >= 8
        if (u) {
            int32_t g = (int32_t)(gain_now * 32768.0f), k;
            if (!run && !(u = plat_usb_ch(i, &run)))
                continue;
            for (k = 0; k < 8; k++)
                u[k] = (int16_t)(u[k] * g >> 15);
            u += PLAT_USB_CH_STRIDE;
            run--;
        }
#endif
    }
    us = US(plat_ticks24() - t0);
    pf_audio += us;
    pf_blocks++;
    if (us > pf_audio_max)
        pf_audio_max = us;
    pf_block_us = n * 1000000u / 44100u;
}

void app_panic(void) { h1_panic(); }

/* ---- the panel's setup (0.3.1) ----------------------------------------------------------------
 * fm1-base's lcd_init resets the ST7789V and sets it up (fm1.toml lcd_panel: M-VAVE's register values
 * too). Newer FM-1s, the ones with the FM-1/M-VAVE logo under the screen, came back washed out, without
 * reds, or blank. So the same register values go once more here in the order M-VAVE's own firmware sends
 * them (display off, sleep out, porch, gate, VCOM, power, gammas, then pixel format, scan, inversion and
 * display on), with its two extra settings: the second data line off (E7) and full brightness (51).
 *
 * The panel's clock: M-VAVE's firmware runs it at 12 MHz, fm1-base at 60 (about 44 measured). SETUP's SCREEN:
 * AUTO and FAST are 60, SAFE is 12 for a screen that shows noise. (0.3.1's AUTO was 12 on the FM-1s with the
 * newer flash chip, the UC25HQ80: a busy picture then took three times as long to send, 0.3.2.) */
#ifndef PLAT_HOST
static const uint8_t SCR_SEQ[] = {         /* command, count, the bytes; command 0: wait that many ms */
    0x28, 0, 0x00, 100,                      /* DISPOFF */
    0x11, 0, 0x00, 120,                      /* SLPOUT */
    0xB2, 5, 0x0C, 0x0C, 0x0C, 0x00, 0x33,   /* PORCTRL */
    0xB7, 1, 0x56,                           /* GCTRL */
    0xBB, 1, 0x18,                           /* VCOMS */
    0xC0, 1, 0x2C,                           /* LCMCTRL */
    0xC2, 1, 0x01,                           /* VDVVRHEN */
    0xC3, 1, 0x1F,                           /* VRHS */
    0xC4, 1, 0x20,                           /* VDVS */
    0xC6, 1, 0x0F,                           /* FRCTRL2: 60 Hz */
    0xD0, 2, 0xA6, 0xA1,                     /* PWCTRL1 */
    0xE0, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
    0xE1, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44, 0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
    0x36, 1, 0x00,                           /* MADCTL */
    0x3A, 1, 0x55,                           /* COLMOD: RGB565 */
    0xE7, 1, 0x00,                           /* SPI2EN: one data line */
    0x51, 1, 0xFF,                           /* WRDISBV: full */
    0x21, 0,                                 /* INVON */
    0x13, 0,                                 /* NORON */
};
#define SCR_SLOW 4u                        /* 12 MHz, M-VAVE's own */
static int scr_speed = -1;

static void scr_setup(void)
{
    uint32_t r, i;
    fm1_lcd_baud(SCR_SLOW);                /* (the setup itself always at the slow clock) */
    for (r = 0; r < sizeof SCR_SEQ; r += 2u + (SCR_SEQ[r] ? SCR_SEQ[r + 1u] : 0u)) {
        if (!SCR_SEQ[r]) {
            lcd_spin(SCR_SEQ[r + 1u] * 25000u);    /* (~1 ms a unit, as fm1-base's init waits) */
            continue;
        }
        lcd_cmd(SCR_SEQ[r]);
        for (i = 0; i < SCR_SEQ[r + 1u]; i++)
            lcd_small[16u + i] = SCR_SEQ[r + 2u + i];
        if (SCR_SEQ[r + 1u])
            lcd_data(lcd_small + 16, SCR_SEQ[r + 1u]);
    }
    lcd_sync();
}

static void scr_clock(void)                /* SETUP's SCREEN, whenever it changes */
{
    int s = h1_screen(), slow = s == 2;
    if (s == scr_speed)
        return;
    scr_speed = s;
    lcd_sync();
    fm1_lcd_baud(slow ? SCR_SLOW : LCD_BAUD);
}
#else
static void scr_setup(void) {}
static void scr_clock(void) {}
#endif

static void frame_stats(uint32_t draw, uint32_t send)
{
    sent.bytes += h1_present_bytes();
    sent.rects += (uint32_t)h1_present_rects();
    pf.frames++;
    pf.draw += draw;
    pf.send += send;
    if (draw > pf.draw_max) pf.draw_max = draw;
    if (send > pf.send_max) pf.send_max = send;
}

#ifdef G1_FREERTOS
static void lcd_complete(void);
static int export_copy(uint8_t *dst, uint32_t *n, uint8_t *meta)
{
    /* A render may edit layer metadata without changing loop generation.
     * Retry once across that boundary, never mask the audio IRQ. */
    for (unsigned attempt = 0; attempt < 2; attempt++) {
        uint32_t before = pf_blocks;
        __asm__ volatile ("" ::: "memory");
        if (h1_export_copy(dst, n, meta)) return -1;
        __asm__ volatile ("" ::: "memory");
        if (before == pf_blocks) return 0;
    }
    return -1;
}
#endif
#include "display.h"
#if defined(G1_FREERTOS) && !defined(PLAT_HOST)
/* The boot/OTA canvas is not an instrument framebuffer. During normal
 * operation it belongs to Comms. Cancel export before entering any platform
 * screen. A fatal fault owns the canvas permanently until reboot. */
#if FM1B_BACKUP || FM1B_RES || FM1B_MSC || FM1B_MIRROR
#error Additional platform screen owners require explicit takeover hooks
#endif
#define G1_EXPORT_CANVAS cv_px
#endif
#include "comms.h"

#ifdef G1_FREERTOS
void g1_stack_floor(uintptr_t low)
{
#ifndef PLAT_HOST
    uint32_t f = plat_lock();
    fm1_guard_stack_floor((uint32_t)low);
    plat_unlock(f);
#else
    (void)low;
#endif
}

#include "rtos/control.h"
#if defined(G1_APP_HOST) || G1_CTL_VM
#include "control.h"
#endif
#endif

void app_splash(void)
{
    scr_setup();
    lcd_fill(0, 0, 240, 240, 0);
#ifndef PLAT_HOST
    lcd_cmd(0x29);                           /* DISPON (again: the DISPOFF above) */
#endif
}

void app_ui_init(void)
{
#ifdef G1_FREERTOS
    render_fence();
    g1_lcd_fence();
#endif
    lcd_fill(0, 0, 240, 240, 0);
    h1_present_invalidate();
    g1_activity = plat_ms();
    h1_toast(fs.blocked ? "G1FS READ ONLY" : APP_NAME " " APP_VERSION);
#ifdef G1_FREERTOS
    /* Measure intervals between active passes, excluding the synchronous
     * platform clear at boot or after returning from the updater. */
    control_reset();
#endif
}

void app_frame(void)
{
#ifndef G1_FREERTOS
    uint32_t t0, t1;
#else
    if (g1.token) render_fence();
#endif
    if (g1_hold())
        return;
#if defined(G1_APP_HOST) || G1_CTL_VM
    scr_clock();
    input(1);
#else
    scr_clock();
    input();
#ifndef G1_FREERTOS
    usb_news();
    ex_step();
#endif
    h1_master((int)(plat_master() * 1000u / 4096u));        /* shown while it turns; the gain is app_render's */
#ifdef G1_FREERTOS
    render_request();
#else
    t0 = plat_ticks24();
    h1_frame(plat_ms());
    t1 = plat_ticks24();
    present_picture();
    frame_stats(US(t1 - t0), US(plat_ticks24() - t1));
#endif
#ifdef G1_FREERTOS
    control_feedback();
#else
    plat_glow(1);
    plat_leds(h1_button_leds(), h1_key_leds());
    speak();
#endif
    work_service();
#ifdef G1_MTP
    service_mtp();
#endif
#endif
}

void app_input_only(void)
{
#ifdef G1_FREERTOS
    if (g1.token) render_fence();
#endif
    if (g1_hold()) return;
#if defined(G1_APP_HOST) || G1_CTL_VM
    input(0);
#else
    input();
#ifdef G1_FREERTOS
    control_feedback();
    work_service();
#ifdef G1_MTP
    service_mtp();
#endif
#endif
#endif
}

/* ---- a screen reader (fm1-reader) ------------------------------------------------------------
 * The picture is not text, so the reader hears what the controls are set to: the instrument and
 * its algorithm when either changes, the four knobs' names when a page opens, and a control's
 * name and value once it has stopped turning. */
static char *say_cat(char *d, char *end, const char *s)
{
    while (s && *s && d < end)
        *d++ = *s++;
    *d = 0;
    return d;
}

static char *say_num(char *d, char *end, uint32_t v)
{
    char b[10];
    int n = 0;
    do
        b[n++] = (char)('0' + v % 10u);
    while ((v /= 10u) != 0u && n < 10);
    while (n && d < end)
        *d++ = b[--n];
    *d = 0;
    return d;
}

static void say_perf(void)
{
    char t[240], *d, *end = t + sizeof t - 1;
    uint32_t f, ms = plat_ms() - pf.since_ms, n = pf.frames ? pf.frames : 1u, nb, au, am;
    f = plat_lock();
    nb = pf_blocks; au = pf_audio; am = pf_audio_max;
    pf_blocks = pf_audio = pf_audio_max = 0;
    plat_unlock(f);
    d = say_cat(t, end, "PERF. FPS ");
    d = say_num(d, end, policy_fps(pf.frames, ms));
    d = say_cat(d, end, ". DRAW ");
    d = say_num(d, end, policy_millis(pf.draw, n));
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, policy_millis(pf.draw_max, 1));
    d = say_cat(d, end, ". SEND ");
    d = say_num(d, end, policy_millis(pf.send, n));
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, policy_millis(pf.send_max, 1));
    d = say_cat(d, end, ". AUDIO ");
    d = say_num(d, end, policy_load(au, nb, pf_block_us));
    d = say_cat(d, end, " MAX ");
    d = say_num(d, end, policy_load(am, 1, pf_block_us));
    d = say_cat(d, end, ". KB ");                           /* sent to the panel a frame, and in how many rectangles */
    d = say_num(d, end, policy_traffic(sent.bytes, n));
    d = say_cat(d, end, " RECTS ");
    d = say_num(d, end, policy_rectangles(sent.rects, n));
    sent.bytes = sent.rects = 0;
    if (plat_stack_left(PLAT_STK_MAIN) >= 0 && plat_stack_left(PLAT_STK_IRQ) >= 0) {
        d = say_cat(d, end, ". STACK ");                    /* bytes never used since the start */
        d = say_num(d, end, (uint32_t)plat_stack_left(PLAT_STK_MAIN));
        d = say_cat(d, end, " ");
        d = say_num(d, end, (uint32_t)plat_stack_left(PLAT_STK_IRQ));
    }
#ifdef G1_FREERTOS
    d = say_cat(d, end, ". GAP US ");
    d = say_num(d, end, control.max_gap);
    control.max_gap = 0;
    d = say_cat(d, end, ". OVERFLOWS ");
    d = say_num(d, end, h1_overflows());
    d = say_cat(d, end, ". INPUT ");
    d = say_num(d, end, scan.gap);
    d = say_cat(d, end, " Q ");
    d = say_num(d, end, scan.peak);
    d = say_cat(d, end, " LOSS ");
    d = say_num(d, end, scan.drops);
    scan.gap = scan.peak = 0;
    d = say_cat(d, end, ". STACK LSCRI");
    for (unsigned task = G1_LCD; task <= G1_IDLE; task++) {
        d = say_cat(d, end, " ");
        d = say_num(d, end, g1_stack_left(task));
    }
#endif
#if TWO_CORES
    /* the cores making the sound, then: with two, how deep the second's stack has gone; with one, why
     * (plat_cpu2_gave_up) */
    d = say_cat(d, end, plat_cpu2_on() ? ". CORES 2 " : ". CORES 1 ");
    say_num(d, end, plat_cpu2_on() ? plat_cpu2_stack() : (uint32_t)plat_cpu2_gave_up());
#endif
    ann_say(t, 0, ANN_NOW);
    pf.frames = pf.draw = pf.draw_max = pf.send = pf.send_max = 0;
    pf.since_ms = plat_ms();
}

static void speak(void)
{
    static int inst_was = -1, algo_was = -1, page_was = -1, lay_was = -1, val_was[H1_NENC];
    char t[96], *d, *end = t + sizeof t - 1;
    int inst = h1_instrument(), algo = h1_algorithm(), page = h1_page(), lay = h1_layers(), k, quiet = 0;
    if (ann_on()) {
        int where = ann_where();
        unsigned messages = policy_announce(where, inst != inst_was || algo != algo_was,
                                            page != page_was, lay != lay_was && lay_was >= 0);
        if (messages & 1)
            ann_say(lay ? "LAYERS ON" : "LAYERS OFF", 0, ANN_NOW);
        if (messages & 2) {
            d = say_cat(t, end, where ? APP_NAME ". " : "");
            d = say_cat(d, end, h1_instrument_name(inst));
            d = say_cat(d, end, ". ");
            say_cat(d, end, h1_algo_name(inst, algo));
            ann_say(t, 0, ANN_NOW);
            quiet = 1;                                      /* the knobs all changed with it: not said */
        }
        if (messages & 4) {
            d = say_cat(t, end, page ? "PAGE" : "HOME");
            for (k = H1_ENC_K1; k <= H1_ENC_K4; k++) {
                const char *name = 0;
                h1_control(k, 0, 0, &name, 0);
                d = say_cat(d, end, ". ");
                d = say_cat(d, end, name);
            }
            ann_say(t, 0, quiet ? 0 : ANN_NOW);
            quiet = 1;
        }
        for (k = 0; k < H1_NENC; k++) {
            const char *name = 0, *text = 0;
            int v = h1_control(k, 0, 0, &name, &text);
            if (v != val_was[k] && policy_knob(k, 1, quiet)) {
                d = say_cat(t, end, name);
                d = say_cat(d, end, " ");
                say_cat(d, end, text);
                ann_later(t, ANN_NOW, 250u, plat_ms());
            }
            val_was[k] = v;
        }
    }
    inst_was = inst;
    algo_was = algo;
    page_was = page;
    lay_was = lay;
    if (pf_ask) {
        pf_ask = 0;
        if (ann_on())
            say_perf();
    }
    ann_tick(plat_ms());
}

/* the platform's own short messages (an update starting, a save that failed): to the reader */
void app_say(const char *a, const char *b)
{
    if (ann_on())
        ann_say(a, b, ANN_NOW | ANN_KEEP);
}
