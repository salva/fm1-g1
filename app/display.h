#ifndef PLAT_HOST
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

/* Render first, compare and swap, then borrow the discarded frame for DMA.
 * The controller reads the last band asynchronously, even after lcd_blit
 * returns. Only the OTHER band can be filled during that time. */
static void present_picture(void)
{
    uint16_t be[H1_PALETTE_SIZE];
    const uint16_t *pal;
    const uint8_t *pixels;
    unsigned next = 0;
    int x, y, w, h, i, j;
#ifdef G1_FREERTOS
    unsigned budget = 1;
    uint32_t last = 0;
#endif
#ifndef PLAT_HOST
    uint32_t timeouts = fm1_lcd_timeouts;
#endif
    h1_present_begin();
    pal = h1_panel_palette();
    pixels = h1_panel();
    for (i = 0; i < H1_PALETTE_SIZE; i++)
        be[i] = (uint16_t)((pal[i] >> 8) | (pal[i] << 8));
    while (h1_present_next(&x, &y, &w, &h)) {
        uint16_t *band = h1_transfer_band(next), *dst = band;
        for (j = 0; j < h; j++) {
            const uint8_t *src = pixels + (y + j) * H1_FB_STRIDE + x / 2;
            for (i = 0; i < w / 2; i++) {
                unsigned pair = src[i];
                *dst++ = be[pair & 15u];
                *dst++ = be[pair >> 4];
            }
        }
        /* Finish the prior DMA after conversion but before changing the
         * window. The platform busy flag alone cannot distinguish timeout. */
        lcd_sync();
#ifndef PLAT_HOST
        if (fm1_lcd_timeouts != timeouts)
            break;
        if (!panel_axis(0x2a, x, w, timeouts) || !panel_axis(0x2b, y, h, timeouts))
            break;
        lcd_cmd(0x2c);
        if (fm1_lcd_timeouts != timeouts)
            break;
        lcd_data(band, (uint32_t)(w * h * 2));
#if FM1B_MIRROR
        if (mirror_on)
            mirror_blit(x, y, w, h, band);
#endif
#else
        lcd_blit((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, band);
#endif
        next ^= 1u;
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
    lcd_sync();  /* release the final DMA source before the next g_clear */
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
