/* G1 v1, read-only snapshot. The platform and app are one translation unit.
 * The host simulator uses a deterministic test pattern, never a device dump. */
#define G1_PAGES 4096u
static struct {
    uint32_t token, usb, started, progress, next, crc;
    uint8_t page[256], wire[320];
} g1;

static void g1_crc7(uint8_t *out, uint32_t crc)
{
    unsigned i;
    for (i = 0; i < 5; i++, crc >>= 7)
        out[i] = (uint8_t)(crc & 127u);
}

static void g1_reply(const uint8_t *p, uint8_t status, const uint8_t *data, uint32_t n)
{
    uint8_t *w = g1.wire;
    uint32_t i, crc, end;
    w[0] = 0xF0;
    for (i = 0; i < 11; i++)
        w[1+i] = p[i];
    w[5] |= 32u;
    w[12] = status;
    crc = crc32_run(crc32_run(0xFFFFFFFFu, w+1, 12), data, n);
    end = 13u + ex_pack(w+13, data, n);
    g1_crc7(w+end, ~crc);
    w[end+5] = 0xF7;
    (void)plat_sysex_send(w, end+6);
}

static int g1_live(void)
{
    uint32_t now = plat_ms();
    if (g1.token && (plat_usb_session() != g1.usb || now-g1.progress > 5000u ||
                     now-g1.started > 300000u))
        g1.token = 0;
    return g1.token != 0;
}

static int g1_request(const uint8_t *p, uint32_t n)
{
    static const uint8_t info[] = "G1 " APP_VERSION " H1@144e131 1 1048576 256 1 READ";
    uint8_t sum[5], op;
    uint32_t token, index, i;
    if (n < 3 || p[0] != 0x7D || p[1] != 'g' || p[2] != '1')
        return 0;
    if (n != 16 || p[3] != 1)
        return 1;
    g1_crc7(sum, crc32_of(p, 11));
    for (i = 0; i < 5; i++)
        if (sum[i] != p[11+i])
            return 1;
    op = p[4];
    token = p[5] | (uint32_t)p[6]<<7 | (uint32_t)p[7]<<14 | (uint32_t)p[8]<<21;
    index = p[9] | (uint32_t)p[10]<<7;
    if (!token || (op != 'R' && index))
        return 1;
    g1_live();
    if (op == 'I') {
        g1_reply(p, 0, info, sizeof info-1);
    } else if (op == 'B') {
        if (g1.token) {
            g1_reply(p, g1.token == token && !g1.next ? 0 : 1, 0, 0);
        } else if (ring.to >= 0 || ex.state || keys_was || btn_was ||
                   plat_ms()-g1_activity < 2000u || !h1_loop_quiet() ||
                   h1_voices_active() || h1_loop_dirty() || h1_state_dirty() || ring_force) {
            g1_reply(p, 1, 0, 0);
        } else {
            g1.usb = plat_usb_session();
            g1.started = g1.progress = plat_ms();
            g1.crc = 0xFFFFFFFFu;
            g1.next = 0;
            g1.token = token;
            g1_reply(p, 0, 0, 0);
        }
    } else if (token != g1.token) {
        g1_reply(p, 2, 0, 0);
    } else if (op == 'R' && index < G1_PAGES && (index == g1.next || index+1 == g1.next)) {
        if (index == g1.next) {
#ifdef PLAT_HOST
            for (i = 0; i < 256; i++)
                g1.page[i] = (uint8_t)(index ^ (index >> 8) ^ i);
#else
            if (!flash_ok || st_read(index*256u, g1.page, 256u)) {
                g1.token = 0;
                g1_reply(p, 4, 0, 0);
                return 1;
            }
#endif
            g1.crc = crc32_run(g1.crc, g1.page, 256);
            g1.next++;
            g1.progress = plat_ms();
        }
        g1_reply(p, 0, g1.page, 256);
    } else if (op == 'E' && g1.next == G1_PAGES) {
        uint8_t result[8];
        wr32(result, G1_PAGES*256u);
        wr32(result+4, ~g1.crc);
        g1_reply(p, 0, result, sizeof result);
        g1.token = 0;
    } else if (op == 'A') {
        g1.token = 0;
        g1_reply(p, 0, 0, 0);
    } else {
        g1_reply(p, 3, 0, 0);
    }
    return 1;
}

/* After the dispatcher releases BEGIN, keep USB/audio interrupts running
 * but exclude panel edits, storage, crash clear and OTA. The simulator
 * delivers requests from its script between calls instead. */
static int g1_hold(void)
{
    if (!g1_live())
        return 0;
#ifndef PLAT_HOST
    h1_toast("G1 USB BACKUP");
    h1_frame(plat_ms());
    send_rest();
    palette_sync();
    h1_present_begin();
    send_rest();
    while (g1_live()) {
        const uint8_t *p;
        uint32_t n;
        fm1_wdt_feed();
        if (usb.ota_req || usb.uboot_req) {
            g1.token = 0;
            break;
        }
        if (ota_frame_get(&p, &n)) {
            g1_request(p, n);
            ota_frame_done();
        }
    }
    h1_toast("G1");
#endif
    return 1;
}
