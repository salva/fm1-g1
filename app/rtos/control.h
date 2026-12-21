/* The adopted Control task is also the platform owner. Only it draws,
 * changes USB mode, publishes musical events and enters recovery screens. */
static struct {
    uint32_t draw_us, submitted, feedback_ms, last_pass, max_gap;
} control;

static void control_reset(void)
{
    storage_pause(0);
    control.feedback_ms = plat_ms() - 16u;
    control.last_pass = plat_ticks24();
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

static void control_submit(uint32_t before, uint32_t after)
{
    control.draw_us = US(after - before);
    control.submitted = plat_ticks24();
    g1_lcd_submit();
#ifdef PLAT_HOST
    /* The simulator can inspect the complete panel or power-cycle immediately
     * on return, without another simulated millisecond. Its LCD has no DMA. */
    g1_lcd_fence();
#else
    g1_pass();  /* prime DMA, then resume platform and input processing */
#endif
}

static void lcd_complete(void)
{
    frame_stats(control.draw_us, US(plat_ticks24() - control.submitted));
}

/* At an exclusive transition Storage is between flash operations. Once the
 * LCD is fenced, Control never yields inside reset or the BSP OTA session. */
static void service_quiesce(void)
{
    storage_pause(1);
    comms_cancel();
    g1_lcd_fence();
}

static void service_restart(void)
{
    service_quiesce();
    plat_restart();
}
