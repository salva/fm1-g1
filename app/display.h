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
#endif
        lcd_blit((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, band);
        next ^= 1u;
#ifndef PLAT_HOST
        if (fm1_lcd_timeouts != timeouts)
            break;
#endif
    }
    lcd_sync();  /* release the final DMA source before the next g_clear */
#ifndef PLAT_HOST
    if (fm1_lcd_timeouts != timeouts) {
        /* lcd_sync clears busy even on timeout. Stop SPI before reusing
         * either band and invalidate the incomplete panel image. */
        fm1_lcd_spi_off();
        fm1_lcd_hw_init();
        fm1_lcd_backlight(1);
        scr_speed = -1;
        scr_clock();
        h1_present_invalidate();
    }
#endif
}
