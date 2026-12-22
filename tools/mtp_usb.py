"""Extend only the private, RTOS-patched device BSP with the G1 MTP function."""
from pathlib import Path
import shutil
import sys

chip = Path(sys.argv[1]).resolve() / 'bsp/chip'
source = chip / 'usb.c'
text = source.read_text()
loader = chip / 'mtp_loader.inc'
if 'static void usb_finish_reset(int retry)' not in text or (chip / 'mtp_usb.h').exists() or loader.exists():
    sys.exit('Expected a fresh staged base after rtos-platform.patch')


def edit(anchor, replacement, count=1):
    global text
    if text.count(anchor) != count:
        sys.exit('Review MTP USB patch at ' + anchor)
    text = text.replace(anchor, replacement)


edit('#define BCD_HI (0x03', '''#if FELUCCA_CDC || FELUCCA_MSC
#error "MTP requires the application with EP2 and EP3 free"
#endif
#define D_MTP 9, 4, AUD_NIF, 0, 3, 6, 1, 1, 4, 7, 5, 3, 2, 64, 0, 0, \\
              7, 5, 0x83, 2, 64, 0, 0, 7, 5, 0x82, 3, 16, 0, 8,
#define BCD_HI (0x06''')
edit(' + AUD_LEN)\nstatic const uint8_t DEV_DESC_PLAIN',
     ' + AUD_LEN + 30)\nstatic const uint8_t DEV_DESC_PLAIN', 2)
edit('D_CFG(CFG_LEN_PLAIN, AUD_NIF)', 'D_CFG(CFG_LEN_PLAIN, AUD_NIF + 1)', 2)
edit('D_AUDIO(0)};', 'D_AUDIO(0) D_MTP};', 2)
edit('switch (wvalue & 0xFFu) {', '''switch (wvalue & 0xFFu) {
        case 4: {
            static const uint8_t name[] = {8, 3, 'M', 0, 'T', 0, 'P', 0};
            *d = name;
            *l = sizeof name;
            return 1;
        }''')

edit('static void ep0_service(void)', '''#include "mtp_usb.h"

static void ep0_service(void)''')
edit('usb.e0_tx = 0;\n#if FELUCCA_CDC',
     'usb.e0_tx = 0;\n        mtpu.cancel = 0;\n#if FELUCCA_CDC', 2)
edit('    fm1_usb_rx_sync();\n#if FELUCCA_CDC', '''    fm1_usb_rx_sync();
    if (mtpu.cancel) {
        mtpu.cancel = 0;
        if (mtpu.gate || sie_rd(S_COUNT0) != 6 || ep0buf[0] != 1 || ep0buf[1] != 0x40)
            goto stall;
        /* One transaction at a time: cancel the whole transport epoch. */
        mtpu_reset(0, 1);
        goto ack;
    }
#if FELUCCA_CDC''')
edit('    case 0x0005:', '''    case 0x2164: /* Cancel */
    case 0x2166: /* DeviceReset */
    case 0xA167: { /* GetDeviceStatus */
        static const uint8_t ok[] = {4, 0, 1, 0x20};
        if (mtpu.gate || !usb.config || s[4] != AUD_NIF || s[5] || wvalue) goto stall;
        if (s[1] == 0x67 && wlength) {
            e0_send(ok, sizeof ok, wlength);
            return;
        }
        if (s[1] == 0x66 && !wlength) {
            mtpu_reset(0, 0);
            goto ack;
        }
        if (s[1] != 0x64 || wlength != 6) goto stall;
        mtpu.cancel = 1;
        sie_wr(S_CSR0, 0x40);
        return;
    }
    case 0x0005:''')
edit('        usb.config = s[2];', '''        usb.config = s[2];
        if (!usb.config) mtpu_reset(0, 0);''')
edit('            ep1_config();', '''            ep1_config();
            mtpu_reset(1, 0);''')
edit('    case 0x010B:', '''    case 0x010B:
        if (s[4] == AUD_NIF) {
            if (!usb.config || s[5] || wvalue || wlength) goto stall;
            mtpu_reset(1, 0);
            goto ack;
        }''')
edit('        if (wvalue != 0 || ep > last)', '''        if (s[4] == 0x82 || s[4] == 0x83 || s[4] == 3) {
            if (!usb.config || s[5] || wvalue || wlength) goto stall;
            sie_wr(S_INDEX, ep);
            if (s[4] & 0x80)
                sie_wr(S_TXCSR1, 0x40 | (sie_rd(S_TXCSR1) & 1u));
            else
                sie_wr(S_RXCSR1, 0x80 | (sie_rd(S_RXCSR1) & 1u));
            goto ack;
        }
        if (wvalue != 0 || ep > last)''')

edit('        usb.resets++;', '''        usb.resets++;
        mtpu.cancel = 0;
        usb.config = 0;
        mtpu_reset(0, 0);''')
edit('    uac_service();\n#endif\n}', '''    uac_service();
#endif
    mtpu_service(ir);
}''')
edit('    fm1_usb_attach(ep0buf);', '''    usb.config = 0;
    mtpu.cancel = 0;
    mtpu_drop(0);
    fm1_usb_attach(ep0buf);''')
edit('    usb.detached = 1;\n    usb.up = 0;', '''    usb.detached = 1;
    usb.up = 0;
    RING_PUBLISH();
    mtpu_drop(0);''')
edit('#include "usb_host.c"', '''#define usb_host_task mtpu_host_task
#include "usb_host.c"
#undef usb_host_task
#if FELUCCA_USB_HOST
static void usb_host_task(uint32_t now)
{
    mtpu_host_task(now);
    if (uh.on && mtpu.online) mtpu_drop(0);
}
#endif''')

# base/tools/build.py also builds the MIDI-only loader from this same file.
shutil.copyfile(source, loader)
shutil.copyfile(Path(__file__).with_suffix('.h'), chip / 'mtp_usb.h')
source.write_text('#ifdef FELUCCA_LOADER\n#include "mtp_loader.inc"\n#else\n' + text + '\n#endif\n')
