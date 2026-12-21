#ifndef PLAT_HOST
#ifdef G1_FREERTOS
#include "hw/panel.h"
#endif
/* lcd_blit continues through a failed window command. Check each phase
 * separately so a timeout never starts another DMA on a stalled SPI. */
static int panel_axis(uint8_t cmd, unsigned start, unsigned length, uint32_t timeouts)
{
    lcd_cmd(cmd);
    if (fm1_lcd_timeouts != timeouts)
        return 0;
    lcd_small[0] = lcd_small[2] = 0;  /* coordinates fit in one byte */
    lcd_small[1] = (uint8_t)start;
    lcd_small[3] = (uint8_t)(start + length - 1);
    lcd_data(lcd_small, 4);
    lcd_sync();
    return fm1_lcd_timeouts == timeouts;
}
#endif

#ifdef G1_FREERTOS
static int g1_lcd_pending(void);
#endif

/* Never borrow the draw surface. Only the band opposite the live DMA
 * can be filled; full keeps it staged across polls until SPI is ready. */
static uint16_t bands[2][H1_W * H1_PRESENT_MAX_HEIGHT] __attribute__((aligned(4)));
static struct {
    uint16_t be[H1_PALETTE_SIZE];
    const uint8_t *pixels;
    unsigned next, full, active;
#if defined(G1_FREERTOS) && !defined(PLAT_HOST)
    unsigned waits;
#endif
    int x, y, w, h;
    uint32_t timeouts;
} tx;

/* Either the LCD task or a non-yielding draw poll runs this step. */
static int band_step(int block)
{
    uint16_t *band = bands[tx.next];
    int x, y, w, h, i, j;
#ifndef PLAT_HOST
    uint32_t timeouts = tx.timeouts;
    if (fm1_lcd_timeouts != timeouts) return 0;
#endif
    if (!tx.full) {
        uint16_t *dst = band;
        if (!h1_present_next(&tx.x, &tx.y, &tx.w, &tx.h))
            return 0;
        for (j = 0; j < tx.h; j++) {
            const uint8_t *src = tx.pixels + (tx.y + j) * H1_FB_STRIDE + tx.x / 2;
            for (i = 0; i < tx.w / 2; i++) {
                unsigned pair = src[i];
                *dst++ = tx.be[pair & 15u];
                *dst++ = tx.be[pair >> 4];
            }
        }
        tx.full = 1;
    }
#if defined(G1_FREERTOS) && !defined(PLAT_HOST)
    if (!block && lcd_busy && !hw_panel_done())
        return 0;
#else
    (void)block;
#endif
    x = tx.x; y = tx.y; w = tx.w; h = tx.h;
    lcd_sync();
#ifndef PLAT_HOST
    if (fm1_lcd_timeouts != timeouts) return 0;
    if (!panel_axis(0x2a, x, w, timeouts) || !panel_axis(0x2b, y, h, timeouts))
        return 0;
    lcd_cmd(0x2c);
    if (fm1_lcd_timeouts != timeouts) return 0;
    lcd_data(band, (uint32_t)(w * h * 2));
#ifdef G1_FREERTOS
    tx.waits = 0;
#endif
#if FM1B_MIRROR
    if (mirror_on)
        mirror_blit(x, y, w, h, band);
#endif
#else
    lcd_blit(x, y, w, h, band);
#endif
    tx.next ^= 1u;
    tx.full = 0;
    return 1;
}

#ifdef G1_FREERTOS
static void band_poll(void)
{
    if (tx.active && (tx.full || h1_present_left()))
        band_step(0);
}
#endif

static void present_picture(void)
{
    const uint16_t *pal;
    int i;
#ifdef G1_FREERTOS
    unsigned budget = 1;
    uint32_t last = 0;
#endif
#ifndef PLAT_HOST
    uint32_t timeouts = fm1_lcd_timeouts;
#endif
    h1_present_begin();
    pal = h1_panel_palette();
    tx.pixels = h1_panel();
    tx.full = tx.next = 0;
#ifndef PLAT_HOST
    tx.timeouts = timeouts;
#endif
    for (i = 0; i < H1_PALETTE_SIZE; i++)
        tx.be[i] = (uint16_t)((pal[i] >> 8) | (pal[i] << 8));
    tx.active = 1;
    for (;;) {
#if defined(G1_FREERTOS) && !defined(PLAT_HOST)
        /* Bound each DMA even with a frozen clock, then let lcd_sync
         * enforce the BSP timeout. A draw poll can consume the staged
         * band and launch another DMA during any pass, so start afresh. */
        int block = !g1_lcd_pending() || tx.waits >= 32;
        if (!band_step(block)) {
            if (block || fm1_lcd_timeouts != timeouts || !lcd_busy)
                break;
            if (!tx.full && hw_panel_done()) break;  /* final DMA */
            tx.waits++;
            g1_pass();
            continue;
        }
#else
        if (!band_step(1)) break;
#endif
#ifdef G1_FREERTOS
        /* Let Control use the first DMA immediately, then at least once
         * per four bands even with a frozen clock. Backup is synchronous. */
        if (g1_lcd_pending()) {
            uint32_t now = plat_ms();
            if (!--budget || now != last) {
                last = now;
                budget = 4;
                g1_pass();
            }
        }
#endif
    }
    tx.active = tx.full = 0;
    lcd_sync();
#ifndef PLAT_HOST
    if (fm1_lcd_timeouts != timeouts) {
        /* lcd_sync clears busy even on timeout. Stop SPI before reusing
         * either band and invalidate the incomplete panel image. */
        uint32_t flags = plat_lock();  /* hardware init shares port A with TIMER5 */
        fm1_lcd_spi_off();
        fm1_lcd_hw_init();
        plat_unlock(flags);
        scr_speed = -1;
        scr_clock();
        h1_present_invalidate();
    }
#endif
}

#ifdef G1_FREERTOS
#include "rtos/lcd.h"
#endif
