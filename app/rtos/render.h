enum RenderState { FREE, DRAWING, READY };
static struct {
    enum RenderState state;
    uint32_t start, finish, slice;
} picture;

/* Budget from the last input scan, not from task entry: LCD, Storage
 * and interrupt time already spent in this round count against it. */
static void render_checkpoint(void)
{
    if (US(plat_ticks24() - picture.slice) < 1500u) return;
    uint32_t previous = scan.last;
    g1_pass();
    /* Exclusive drains and SysEx can yield without a new input pass. */
    picture.slice = previous == scan.last ? plat_ticks24() : scan.last;
}

void g1_render_task(void *arg)
{
    (void)arg;
    for (;;) {
        g1_wait(UINT32_MAX);
        if (picture.state != DRAWING) continue;
        picture.slice = scan.last;
        picture.start = plat_ticks24();
        int valid = h1_frame_sliced(plat_ms(), band_poll, render_checkpoint);
        picture.finish = plat_ticks24();
        picture.state = valid ? READY : FREE;
    }
}

/* Finish the continuation once, including RNG updates, but do not publish
 * a queued image over an exclusive screen. No new frame may enter here. */
static void render_fence(void)
{
    while (picture.state == DRAWING) g1_pass();
    picture.state = FREE;
}

static void publish_ready(void)
{
    if (picture.state != READY || g1_lcd_pending()) return;
    control.draw_us = US(picture.finish - picture.start);
    control.submitted = plat_ticks24();
    picture.state = FREE;
    g1_lcd_submit();
}

#ifndef PLAT_HOST
static int render_available(void)
{
    /* A submitted frame still owns the drawing buffer until LCD swaps it. */
    return picture.state == FREE &&
           (!g1_lcd_pending() || (tx.active && scr_speed == h1_screen()));
}
#endif

static void render_request(void)
{
    picture.state = DRAWING;
    g1_wake(G1_RENDER);
#ifdef PLAT_HOST
    /* The simulator can inspect the complete panel or power-cycle immediately
     * on return, without another simulated millisecond. Its LCD has no DMA. */
    while (picture.state == DRAWING) g1_pass();
    publish_ready();
    g1_lcd_fence();
#endif
}
