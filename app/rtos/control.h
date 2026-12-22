/* Control owns platform transitions and admission of each new picture. */
static struct {
    uint32_t draw_us, submitted, feedback_ms, last_pass, max_gap;
} control;

#include "render.h"
#ifndef PLAT_HOST
#include "usb_retry.h"
#endif

static void control_reset(void)
{
#ifdef G1_MTP
    mtp_usb_pause(0);
#endif
    storage_pause(0);
    control.feedback_ms = plat_ms() - 16u;
    control.last_pass = plat_ticks24();
    scan.last = control.last_pass;
    scan.gap = scan.peak = 0;
    control.max_gap = 0;
}

void app_loop(void)
{
    uint32_t now = plat_ticks24(), gap = US(now - control.last_pass);
    if (gap > control.max_gap) control.max_gap = gap;
    control.last_pass = now;
    /* Also pumps elapsed TIMER5 ticks. Workers share this priority and
     * block when idle, so even a continuously busy panel cannot starve them. */
    g1_pass();
    publish_ready();
    comms_feedback();
}

static int erase_quiet(void)
{
    /* Recheck the raw panel and input FIFO as well as events already sent
     * to audio. The last scan's idle state alone cannot authorize an erase. */
    return plat_ms() - g1_activity >= 250u && mi_r == mi_w && backup_quiet();
}

static void control_feedback(void)
{
    uint32_t now = plat_ms();
    if (now - control.feedback_ms < 16u) return;
    control.feedback_ms = now;
    usb_news();
    plat_glow(1);
    plat_leds(h1_button_leds(), h1_key_leds());
    speak();
}

static void lcd_complete(void)
{
    frame_stats(control.draw_us, US(plat_ticks24() - control.submitted));
}

/* At an exclusive transition Storage is between flash operations. Once the
 * LCD is fenced, Control never yields inside reset or the BSP OTA session. */
static void service_quiesce(void)
{
#ifdef G1_MTP
    mtp_usb_pause(1);
    mtp_reset();
#endif
    storage_pause(1);
    comms_cancel();
    render_fence();
    g1_lcd_fence();
}

static void service_restart(void)
{
    service_quiesce();
    plat_restart();
}
