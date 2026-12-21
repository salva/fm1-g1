/* The timed retry must never reattach behind a host-mode takeover. */
#include <assert.h>
#include <stdint.h>
#define FELUCCA_USB_HOST 1
static struct { unsigned up, detached, retries, timeouts; } usb;
static struct { unsigned on; } uh;
static uint32_t usb_retry_ms, now;
static unsigned resets, attaches;
static uint32_t plat_ms(void) { return now; }
static void fm1_usb_reset(void) { resets++; }
static void usb_finish_reset(int retry) { assert(retry); attaches++; }
#include "../app/rtos/usb_retry.h"

static void step(uint32_t t)
{
    now = t;
    control_usb_retry(now);
}

int main(void)
{
    step(999);
    assert(!resets);
    step(1000);
    step(1025);
    assert(resets == 1 && !attaches);
    step(1026);
    step(1999);
    assert(resets == 1 && attaches == 1);
    step(2000);
    uh.on = 1;
    step(2026);
    uh.on = 0;
    usb_retry_ms = 1027; /* platform requests immediate retry */
    step(2027);
    assert(resets == 3 && attaches == 1);
    usb.detached = 1;
    step(2053);
    usb.detached = 0;
    step(UINT32_MAX - 10);
    step(14);
    assert(resets == 4 && attaches == 1);
    step(15);
    assert(attaches == 2 && usb.retries == 4);
    usb.up = 1;
    step(1234);
    assert(resets == 4);
}
