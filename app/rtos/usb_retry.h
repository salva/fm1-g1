/* Only normal device-mode retries. Boot and recovery have no running
 * Control loop and retain the platform's synchronous usb_start(). */
static void control_usb_retry(uint32_t now)
{
    static int resetting;
    if (usb.up || usb.detached
#if FELUCCA_USB_HOST
        || uh.on
#endif
    ) {
        resetting = 0;
        return;
    }
    if (resetting) {
        if (now - usb_retry_ms < 26u) return; /* at least 25 full ms */
        resetting = 0;
        usb_finish_reset(1);
    } else if (now - usb_retry_ms >= 1000u) {
        usb.retries++;
        usb.timeouts = 0;
        fm1_usb_reset();
        usb_retry_ms = plat_ms();
        resetting = 1;
    }
}
