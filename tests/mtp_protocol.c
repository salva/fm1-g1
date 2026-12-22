/* Host-only wire tests with single-packet, epoch-checked endpoints. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../app/mtp.h"

static unsigned epoch = 1, generation = 1, race, ticks, aborts, bad, pending;
static unsigned zlp, used, moves, events, blocked, txid;
static uint8_t bytes[3316], wire[4096], rx[64];
static int ready = -1;
static uint32_t event[4];

static void reset_bus(void) { generation++; epoch++; }
static unsigned mtp_usb_epoch(void) { return epoch; }
static unsigned mtp_usb_session(void)
{
    if (race == 1) { race = 0; reset_bus(); }
    return generation;
}
static int mtp_usb_rx(unsigned e, uint8_t *dst)
{
    if (race == 2) { race = 0; reset_bus(); }
    if (e != epoch || ready < 0) return -1;
    int n = ready;
    ready = -1;
    memcpy(dst, rx, n);
    moves++;
    return n;
}
static int mtp_usb_tx(unsigned e, const uint8_t *p, unsigned n)
{
    assert(n <= 64 && used + n <= sizeof wire);
    if (e != epoch || ticks % 3 == 0) return 0;
    if (!n) { assert(used && !(used % 64)); zlp++; }
    memcpy(wire + used, p, n);
    used += n;
    moves++;
    return 1;
}
static int mtp_usb_event(unsigned e, const uint8_t *p, unsigned n)
{
    assert(n == 16);
    if (e != epoch || blocked) return 0;
    memcpy(event, p, n);
    assert(event[0] == 16 && event[2] == ~0u);
    events++;
    moves++;
    return 1;
}
static int mtp_read(unsigned k, uint64_t id, unsigned off, const uint8_t **data, unsigned *n)
{
    assert(k == 1 && id == mtp_catalog[k].id && off < sizeof bytes);
    if (pending) { pending--; return 0; }
    if (bad == 1) return -2;
    if (bad == 2 && off >= MTP_CHUNK) return -1;
    *data = bytes + off;
    *n = sizeof bytes - off;
    if (*n > MTP_CHUNK) *n = MTP_CHUNK;
    pending = 2;
    return 1;
}
static void mtp_abort(void) { pending = 0; aborts++; }
#include "../app/mtp_protocol.h"

static void poll_once(void)
{
    moves = 0;
    mtp_poll(++ticks);
    assert(moves <= 1);
}
static unsigned word(unsigned i)
{
    uint32_t x;
    assert(i + 4 <= used);
    memcpy(&x, wire + i, 4);
    return x;
}
static void send_part(const void *p, int n)
{
    assert(ready == -1);
    memcpy(rx, p, n);
    ready = n;
    poll_once();
}
static void command(unsigned op, unsigned params, unsigned a, unsigned b, unsigned c)
{
    uint32_t cmd[] = {12 + 4 * params, op << 16 | 1, ++txid, a, b, c};
    used = zlp = 0;
    send_part(cmd, cmd[0]);
}
static void wait_for(unsigned n)
{
    for (unsigned i = 0; i < 500 && used < n; i++) poll_once();
    assert(used >= n);
}
static void reply(unsigned at, unsigned status, unsigned extra)
{
    wait_for(at + 12);
    assert(used == at + 12 + extra && word(at) == 12 + extra);
    assert(word(at+4) == (status << 16 | 3) && word(at+8) == txid);
}
static unsigned data(unsigned op)
{
    wait_for(12);
    unsigned n = word(0);
    assert(n >= 12 && word(4) == (op << 16 | 2) && word(8) == txid);
    reply(n, 0x2001, 0);
    assert(zlp == !(n % 64));
    return n - 12;
}
static void open_session(void)
{
    command(0x1002, 1, 7, 0, 0);
    reply(0, 0x2001, 0);
}
int main(void)
{
    for (unsigned i = 0; i < sizeof bytes; i++) bytes[i] = i * 7 + i / 256;
    mtp_catalog[1] = (MtpEntry){ 0x100000005ull, sizeof bytes, fs_default_name(1) };
    mtp_reset();
    command(0x1001, 0, 0, 0, 0);
    assert(data(0x1001) > 64 && word(14) == 6);
    command(0x1004, 0, 0, 0, 0);
    reply(0, 0x2003, 0);
    open_session();
    command(0x1002, 1, 9, 0, 0);
    reply(0, 0x201e, 4);
    assert(word(12) == 7);
    command(0x100b, 1, 1, 0, 0);
    reply(0, 0x200e, 0);
    command(0x1006, 3, ~0u, 0, ~0u);
    reply(0, 0x2001, 4);
    assert(word(12) == 1);

    uint32_t cmd[] = {24, 0x10070001, ++txid, ~0u, 0, ~0u};
    used = 0;
    for (unsigned i = 0; i < sizeof cmd; i++) send_part((const uint8_t *)cmd + i, 1);
    assert(data(0x1007) == 8 && word(12) == 1);
    unsigned h = word(16);
    command(0x1008, 1, h, 0, 0);
    assert(data(0x1008) == 68 && word(20) == sizeof bytes);
    assert(!memcmp(wire + 64, "\x06" "0\0" "1\0.\0g\0" "1\0\0\0", 13));
    command(0x9801, 1, 0x3000, 0, 0);
    unsigned size = data(0x9801);
    assert(size == 4 + 2 * word(12));
    command(0x9802, 2, 0xdc41, 0x3000, 0);
    assert(data(0x9802) == 26 && word(12) == 0x000adc41);
    command(0x9803, 2, h, 0xdc41, 0);
    assert(data(0x9803) == 16 && word(12) == 5 && word(16) == 1 && word(20) == 0xdb5);
    command(0x9803, 2, h, 0xdc04, 0);
    assert(data(0x9803) == 8 && word(12) == sizeof bytes && !word(16));

    command(0x1009, 1, h, 0, 0);
    assert(data(0x1009) == sizeof bytes && !memcmp(wire + 12, bytes, sizeof bytes));
    bad = 1;
    command(0x1009, 1, h, 0, 0);
    reply(0, 0x2019, 0);
    bad = 2;
    command(0x1009, 1, h, 0, 0);
    reply(25*64, 0x2007, 0);
    assert(zlp == 1 && !memcmp(wire + 12, bytes, 25*64 - 12));
    bad = 0;
    command(0x1009, 1, h, 0, 0);
    wait_for(64);
    mtp_catalog[1].id++;
    reply(64, 0x2007, 0);
    assert(zlp == 1);
    blocked = 1;
    poll_once();
    command(0x1009, 1, h, 0, 0);
    reply(0, 0x2009, 0);
    assert(!events);
    blocked = 0;
    poll_once();
    assert(events == 1 && event[1] == 0x40030004 && event[3] == h);
    poll_once();
    assert(events == 2 && event[1] == 0x40020004 && event[3] != h);
    h = event[3];

    command(0x1009, 1, h, 0, 0);
    wait_for(64);
    unsigned before = aborts;
    epoch++; /* cancel */
    command(0x1008, 1, h, 0, 0);
    assert(data(0x1008) == 68 && aborts == before + 1);
    command(0x1009, 1, h, 0, 0);
    wait_for(64);
    reset_bus();
    epoch++; /* reset followed by cancel before next scan */
    command(0x1008, 1, h, 0, 0);
    reply(0, 0x2003, 0);
    for (unsigned i = 1; i <= 2; i++) {
        open_session();
        race = i;
        command(0x1004, 0, 0, 0, 0);
        assert(ready == 12);
        reply(0, 0x2003, 0);
    }

    open_session();
    used = 0;
    uint32_t malformed[16] = {64, 0x10030001, ++txid};
    send_part(malformed, sizeof malformed);
    reply(0, 0x201d, 0);
    command(0x1003, 1, 7, 0, 0);
    reply(0, 0x201d, 0);
    send_part(cmd, 3);
    ticks += 1000;
    command(0x1004, 0, 0, 0, 0);
    assert(data(0x1004) == 8 && word(16) == 0x10001);
    for (unsigned i = 0; i < MTP_KEYS; i++) mtp_catalog[i].id = i+1;
    command(0x1007, 3, ~0u, 0, 0);
    assert(data(0x1007) == 4 + 4*MTP_KEYS && word(12) == MTP_KEYS);
    command(0x1003, 0, 0, 0, 0);
    reply(0, 0x2001, 0);
    printf("MTP protocol OK (%zu bytes state)\n", sizeof mtp);
}
