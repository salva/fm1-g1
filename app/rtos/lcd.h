/* One CPU0 producer, one cooperative consumer. The lease covers BOTH
 * surfaces: after the swap the discarded pixels are live DMA storage.
 * Control must fence before drawing, direct LCD use or platform takeover. */
static int lcd_owned;

static int g1_lcd_pending(void) { return lcd_owned; }

static void g1_lcd_fence(void)
{
    while (g1_lcd_pending())
        g1_pass();
}

static void g1_lcd_submit(void)
{
    /* No queue: a second submission cannot extend the current lease. */
    if (lcd_owned) return;
    lcd_owned = 1;
    g1_wake(G1_LCD);
}

void g1_lcd_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)g1_wait(UINT32_MAX);
        if (!lcd_owned) continue;
        present_picture();  /* final sync or stop/recover/invalidate */
        lcd_complete();
        lcd_owned = 0;
    }
}
