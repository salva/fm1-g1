#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "fm1_usb.h"

#define FELUCCA_USB_HOST 1
#define FELUCCA_UAC 1
#define FELUCCA_UAC_CH 10
#define FELUCCA_UAC_CLOCK() 0u
#define HALF_FRAMES 256u
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define fm1_wdt_feed() (fm1_ms++)
#define fm1_delay_ms(ms) ((void)(ms))
#define fm1_usb_sie_on() 1
#define fm1_usb_sie_done() 1
#define fm1_usb_sof_take() 1
#define fm1_usb_rx_sync() ((void)0)
#define fm1_usb_ep4_send(p, n) ((void)(p), (void)(n))
#define fm1_usb_ep4_txbuf(p) (tx[4] = (void *)(p))
#define fm1_usb_ep_txbuf(ep, p) (tx[ep] = (p))
#define fm1_usb_ep_rxbuf(ep, p) (rx[ep] = (p))
#define fm1_usb_ep0_buf(p) (tx[0] = (p))
#define fm1_usb_ep_send(ep, p, n) (tx[ep] = (p), sent[ep] = (n))
#define fm1_usb_ep0_send(p, n) fm1_usb_ep_send(0, p, n)
#define fm1_usb_ep_enable(mask) (enabled |= (mask))
#define fm1_usb_off() ((void)0)
#define fm1_usb_reset() ((void)0)
#define fm1_usb_attach(p) fm1_usb_ep0_buf(p)
#define fm1_usb_host_attach(p) fm1_usb_ep0_buf(p)
#define fm1_usb_line() 0

static uint8_t *tx[5], *rx[5], common[16], reg[5][32];
static unsigned sent[5], enabled, idx, addr, masked;
static void (*interrupt)(void);
static uint32_t irq_save(void)
{
    if (interrupt) interrupt();
    assert(!masked);
    masked = 1;
    RING_PUBLISH();
    return 0;
}
static void irq_restore(uint32_t f) { (void)f; RING_PUBLISH(); masked = 0; }
static void write_reg(unsigned r, unsigned v);
static unsigned read_reg(void);
#define fm1_usb_sie_wr_start write_reg
#define fm1_usb_sie_rd_start(r) (addr = (r))
#define fm1_usb_sie_data read_reg
#include "usb.c"

static void write_reg(unsigned r, unsigned v)
{
    assert(!masked);
    if (r == S_INDEX) idx = v;
    else if (r < 16) common[r] = v;
    else if (idx && r == S_TXCSR1 && (v & 8)) reg[idx][r] = 0;
    else if (idx && r == S_RXCSR1 && (v & 16)) reg[idx][r] = 0;
    else reg[idx][r] = v;
}

static unsigned read_reg(void)
{
    assert(!masked);
    if (addr >= 16) return reg[idx][addr];
    if (addr == S_FRAME1) return ++common[addr];
    unsigned v = common[addr];
    if (addr == S_INTRUSB || addr == S_INTRTX1 || addr == S_INTRRX1) common[addr] = 0;
    return v;
}

static unsigned control(unsigned csr, unsigned n)
{
    reg[0][S_CSR0] = csr;
    reg[0][S_COUNT0] = n;
    common[S_INTRTX1] = 1;
    usb_poll();
    return reg[0][S_CSR0];
}

static unsigned setup(unsigned req, unsigned value, unsigned index, unsigned length)
{
    uint8_t s[] = {req >> 8, req, value, value >> 8, index, index >> 8, length, length >> 8};
    memcpy(ep0buf, s, sizeof s);
    return control(1, 8);
}

static void descriptors(void)
{
    uint8_t d[512];
    unsigned n = 0;
    setup(0x8006, 0x200, 0, sizeof d);
    for (;;) {
        assert(sent[0] <= 64 && n + sent[0] <= sizeof d);
        memcpy(d + n, tx[0], sent[0]);
        n += sent[0];
        if (!usb.e0_tx) break;
        control(0, 0);
    }
    assert(n == d[2] + 256u * d[3] && d[4] == 4);
    unsigned endpoints = 0;
    for (unsigned i = 9; i < n - 30; i += d[i]) {
        assert(d[i] && i + d[i] <= n - 30);
        if (d[i + 1] == 5) {
            unsigned ep = d[i + 2];
            assert(ep == 1 || ep == 0x81 || ep == 0x84);
            endpoints++;
        }
    }
    assert(endpoints == 3);
    const uint8_t expected[] = {9,4,3,0,3,6,1,1,4, 7,5,3,2,64,0,0,
                                7,5,0x83,2,64,0,0, 7,5,0x82,3,16,0,8};
    assert(!memcmp(d + n - 30, expected, sizeof expected));
    assert(setup(0x8006, 0x304, 0x409, 255) == 10);
    assert(sent[0] == 8 && !memcmp(tx[0], "\x08\x03M\0T\0P\0", 8));
}

static void out(unsigned byte, unsigned n)
{
    assert(!(reg[3][S_RXCSR1] & 1));
    memset(rx[3], byte, n);
    reg[3][S_RXCOUNT1] = n;
    reg[3][S_RXCSR1] = 1;
    common[S_INTRRX1] = 8;
    usb_poll();
}

static void reset(void)
{
    interrupt = 0;
    common[S_INTRUSB] = 4;
    usb_poll();
    assert(!usb.config);
    assert(setup(9, 1, 0, 0) == 0x48);
    out(42, 1);
}

static void cancel(void)
{
    assert(setup(0x2164, 0, 3, 6) == 0x40);
    memcpy(ep0buf, "\x01\x40\x01\0\0\0", 6);
    assert(control(1, 6) == 0x48);
}

static void pause_test(void)
{
    unsigned e = mtp_usb_epoch(), s = mtp_usb_session();
    uint8_t b[64] = {23};
    assert(mtp_usb_tx(e, b, 64) && mtp_usb_event(e, b, 16));
    out(31, 32);
    assert(mtp_usb_tx(e, b, 1) && mtp_usb_event(e, b, 1));
    out(32, 32);
    assert((reg[2][S_TXCSR1] & reg[3][S_TXCSR1] & reg[3][S_RXCSR1] & 1));
    mtp_usb_pause(1);
    assert(s != mtp_usb_session() && e != mtp_usb_epoch());
    assert(mtp_usb_rx(mtp_usb_epoch(), b) == -1 && !mtp_usb_tx(mtp_usb_epoch(), b, 1));
    usb_poll();
    assert(!reg[2][S_TXCSR1] && !reg[3][S_TXCSR1] && !reg[3][S_RXCSR1]);
    assert(setup(9, 1, 0, 0) == 0x48);
    assert(setup(0xa167, 0, 3, 4) == 0x60);
    e = mtp_usb_epoch();
    out(33, 1);
    assert(!mtp_usb_tx(e, b, 1) && !mtp_usb_event(e, b, 1) && mtp_usb_rx(e, b) == -1);
    assert(reg[3][S_RXCSR1] & 1);
    mtp_usb_pause(0);
    assert(!mtp_usb_tx(mtp_usb_epoch(), b, 1));
    usb_poll();
    e = mtp_usb_epoch();
    assert(mtp_usb_rx(e, b) == -1 && !reg[3][S_RXCSR1]);
    out(34, 1);
    assert(mtp_usb_rx(e, b) == 1 && b[0] == 34);
    assert(mtp_usb_tx(e, b, 1) && mtp_usb_event(e, b, 16));
    usb_poll();
    mtp_usb_pause(1);
    mtp_usb_pause(0);
    usb_poll();
    assert(!reg[2][S_TXCSR1] && !reg[3][S_TXCSR1]);
}

int main(void)
{
    uint8_t b[64] = {0};
    usb_start();
    descriptors();
    assert(!mtp_usb_tx(mtp_usb_epoch(), b, 1));
    assert(setup(9, 1, 0, 0) == 0x48);
    assert(tx[1] && tx[2] && tx[3] && tx[4] && rx[1] && rx[3]);
    assert(common[S_INTRRX1E] == 10 && (enabled & 30) == 30);
    unsigned e = mtp_usb_epoch(), s = mtp_usb_session();
    out(17, 12);                    /* command during boot splash */
    mtp_usb_pause(0);               /* first app_ui_init, no prior pause */
    usb_poll();
    assert(mtp_usb_epoch() == e && mtp_usb_session() == s);
    assert(mtp_usb_rx(e, b) == 12 && b[0] == 17);
    assert(setup(0xa167, 0, 3, 64) == 10 && sent[0] == 4);
    assert(!memcmp(tx[0], "\x04\0\x01\x20", 4));
    assert(setup(0x2166, 0, 2, 0) == 0x60);
    assert(setup(0x2164, 0, 3, 5) == 0x60);
    assert(setup(0x2164, 0, 3, 6) == 0x40);
    assert(control(1, 5) == 0x60);
    assert(setup(0x2164, 0, 3, 6) == 0x40);
    assert(control(16, 0) == 0x80);
    assert(setup(0xa167, 0, 3, 4) == 10 && e == mtp_usb_epoch());
    assert(setup(0x201, 0, 2, 0) == 0x60);
    assert(setup(0x201, 0, 3, 0) == 0x48 && reg[3][S_RXCSR1] == 128);
    for (unsigned i = 2; i <= 3; i++)
        assert(setup(0x201, 0, 128 + i, 0) == 0x48 && reg[i][S_TXCSR1] == 64);

    out(7, 64);
    out(0, 0);
    assert(reg[3][S_RXCSR1] & 1);
    assert(mtp_usb_rx(e, b) == 64 && b[63] == 7);
    usb_poll();
    assert(mtp_usb_rx(e, b) == 0 && mtp_usb_rx(e, b) == -1);
    assert(!mtp_usb_tx(e, b, 65) && !mtp_usb_event(e, b, 17));
    assert(mtp_usb_tx(e, b, 64) && !mtp_usb_tx(e, b, 1));
    assert(mtp_usb_event(e, b, 16) && !mtp_usb_event(e, b, 1));
    b[0] = 8;
    usb_poll();
    assert(sent[2] == 16 && sent[3] == 64 && tx[2][0] == 7 && tx[3][0] == 7);
    assert(mtp_usb_tx(e, 0, 0));
    usb_poll();
    assert(sent[3] == 64);
    reg[3][S_TXCSR1] = 0;
    usb_poll();
    assert(sent[3] == 0 && (reg[3][S_TXCSR1] & 1));
    out(9, 5);
    assert(mtp_usb_tx(e, b, 1) && mtp_usb_event(e, b, 1));
    cancel();
    assert(e != mtp_usb_epoch() && s == mtp_usb_session());
    assert((reg[2][S_TXCSR1] & 1) && !reg[3][S_TXCSR1]);
    assert(sent[2] == 16 && tx[2][0] == 7 && !mtp_usb_event(mtp_usb_epoch(), b, 1));
    reg[2][S_TXCSR1] = 0;
    usb_poll();
    assert(sent[2] == 1 && tx[2][0] == 8 && (reg[2][S_TXCSR1] & 1));
    assert(!mtp_usb_tx(e, b, 1) && !mtp_usb_event(e, b, 1));
    assert(mtp_usb_rx(mtp_usb_epoch(), b) == -1);
    assert(setup(0x2166, 0, 3, 0) == 0x48);
    assert(!reg[2][S_TXCSR1]);
    cancel();
    assert(s != mtp_usb_session());
    pause_test();

    e = mtp_usb_epoch();
    out(9, 1);
    interrupt = reset; /* reset + new command during the consumer copy */
    assert(mtp_usb_rx(e, b) == -1 && mtp_usb_rx(e, b) == -1);
    assert(mtp_usb_rx(mtp_usb_epoch(), b) == 1 && b[0] == 42);
    interrupt = reset;
    assert(!mtp_usb_tx(mtp_usb_epoch(), b, 1));
    usb_poll();
    assert(!(reg[3][S_TXCSR1] & 1));
    s = mtp_usb_session();
    common[S_INTRUSB] = 1;
    usb_poll();
    assert(s != mtp_usb_session() && !mtp_usb_tx(mtp_usb_epoch(), b, 1));
    common[S_INTRUSB] = 2;
    usb_poll();
    assert(mtp_usb_tx(mtp_usb_epoch(), b, 1));
    assert(setup(9, 0, 0, 0) == 0x48 && !mtp_usb_tx(mtp_usb_epoch(), b, 1));
    assert(setup(9, 1, 0, 0) == 0x48);
    s = mtp_usb_session();
    usb_host_switch(1);
    usb_host_task(0);
    assert(s != mtp_usb_session() && !mtp_usb_tx(mtp_usb_epoch(), b, 1));
    usb_host_switch(0);
    usb_host_task(1);
    usb_start();
    assert(setup(9, 1, 0, 0) == 0x48);
    s = mtp_usb_session();
    usb_detach();
    assert(s != mtp_usb_session() && !mtp_usb_tx(mtp_usb_epoch(), b, 1));
    return 0;
}
