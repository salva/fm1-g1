#pragma once
#include <stdint.h>

/* Included by the staged BSP. TIMER5 owns the SIE and all DMA buffers.
 * The three SPSC slots encode empty as zero and packet length as n+1.
 * Control copies with interrupts enabled; only the final epoch check and
 * ownership change need to be indivisible with respect to a USB reset. */
static struct {
    volatile unsigned epoch, session;
    volatile uint8_t online, rx, tx, event, gate;
    uint8_t pending, cancel;
    uint8_t out[64], in[64], notice[16];
} mtpu;
static uint8_t mtpu_bulk[64] __attribute__((aligned(4)));
static uint8_t mtpu_recv[64 + 4] __attribute__((aligned(4)));
static uint8_t mtpu_intr[16] __attribute__((aligned(4)));

static unsigned mtp_usb_epoch(void) { return mtpu.epoch; }
static unsigned mtp_usb_session(void) { return mtpu.session; }

static int mtpu_commit(unsigned epoch, volatile uint8_t *slot, unsigned value)
{
    uint32_t f = irq_save();
    int ok = mtpu.online && epoch == mtpu.epoch;
    if (ok) *slot = (uint8_t)value;
    irq_restore(f);
    return ok;
}

static int mtp_usb_rx(unsigned epoch, uint8_t *dst)
{
    unsigned n = mtpu.rx;
    if (!n || epoch != mtpu.epoch) return -1;
    RING_PUBLISH();
    for (unsigned i = 0; i < n - 1; i++) dst[i] = mtpu.out[i];
    return mtpu_commit(epoch, &mtpu.rx, 0) ? (int)n - 1 : -1;
}

static int mtpu_queue(unsigned epoch, const uint8_t *src, unsigned n,
                      uint8_t *dst, volatile uint8_t *slot)
{
    if (*slot || epoch != mtpu.epoch || !mtpu.online) return 0;
    for (unsigned i = 0; i < n; i++) dst[i] = src[i];
    return mtpu_commit(epoch, slot, n + 1);
}

static int mtp_usb_tx(unsigned epoch, const uint8_t *src, unsigned n)
{
    return n <= 64 && mtpu_queue(epoch, src, n, mtpu.in, &mtpu.tx);
}

static int mtp_usb_event(unsigned epoch, const uint8_t *src, unsigned n)
{
    return n <= 16 && mtpu_queue(epoch, src, n, mtpu.notice, &mtpu.event);
}

static void mtpu_drop(int cancel)
{
    mtpu.online = mtpu.rx = mtpu.tx = mtpu.pending = 0;
    if (!cancel) {
        mtpu.event = 0;
        mtpu.session++;
    }
    mtpu.epoch++;
}

/* Control closes admission immediately. TIMER5 alone flushes the hardware
 * on both edges (bit 1), including OUT received during a paused update.
 * If both edges occur between polls the resume flush covers both. */
static void mtp_usb_pause(int on)
{
    /* USB enumeration can precede the very first control_reset(). Only
     * foreground changes bit zero; an initial resume must retain early OUT. */
    if (!on && !(mtpu.gate & 1u)) return;
    uint32_t f = irq_save();
    mtpu.gate = on ? 3 : 2;
    mtpu_drop(0);
    irq_restore(f);
}

/* Only configuration/interface selection resets USB data toggles. Class
 * Cancel affects EP3 alone: EP2 belongs to the surviving session. */
static void mtpu_flush(int configure, int cancel)
{
    if (configure) {
        fm1_usb_ep_txbuf(2, mtpu_intr);
        fm1_usb_ep_txbuf(3, mtpu_bulk);
        fm1_usb_ep_rxbuf(3, mtpu_recv);
    }
    for (unsigned ep = 2 + cancel; ep <= 3; ep++) {
        sie_wr(S_INDEX, ep);
        sie_wr(S_TXCSR1, configure ? 0x48 : 0x08);
        if (configure) {
            sie_wr(S_TXMAXP, 0xff);
            sie_wr(S_TXCSR2, 0);
        }
    }
    sie_wr(S_RXCSR1, configure ? 0x90 : 0x10);
    if (configure) {
        sie_wr(S_RXMAXP, 0xff);
        sie_wr(S_RXCSR2, 0);
        sie_wr(S_INTRRX1E, 0x0a);
        fm1_usb_ep_enable(0x0c);
    }
}

static void mtpu_reset(int configure, int cancel)
{
    mtpu_drop(cancel);
    mtpu_flush(configure, cancel);
}

static void mtpu_send(unsigned ep, volatile uint8_t *slot, uint8_t *dma, const uint8_t *src)
{
    unsigned n = *slot;
    if (!n) return;
    sie_wr(S_INDEX, ep);
    unsigned csr = sie_rd(S_TXCSR1);
    if (csr & 1u) return;
    if (csr & 0x80u) sie_wr(S_TXCSR1, csr & ~0x80u);
    for (unsigned i = 0; i < n - 1; i++) dma[i] = src[i];
    fm1_usb_ep_send(ep, dma, n - 1);
    sie_wr(S_TXCSR1, sie_rd(S_TXCSR1) | 1u);
    *slot = 0;
}

static void mtpu_service(unsigned ir)
{
    if (!usb.up || !usb.config) {
        if (mtpu.online) mtpu_drop(0);
        return;
    }
    if (mtpu.gate & 2) {
        mtpu.gate &= 1;
        mtpu_flush(0, 0);
    }
    if (mtpu.gate || usb.suspended) {
        if (mtpu.online) mtpu_reset(0, 0);
        return;
    }
    if (!mtpu.online) mtpu.online = mtpu.pending = 1;
    if (ir & 8u) mtpu.pending = 1;
    if (mtpu.pending && !mtpu.rx) {
        mtpu.pending = 0;
        sie_wr(S_INDEX, 3);
        unsigned csr = sie_rd(S_RXCSR1);
        if (csr & 1u) {
            unsigned n = sie_rd(S_RXCOUNT1) | (sie_rd(S_RXCOUNT2) << 8);
            if (n <= 64) {
                fm1_usb_rx_sync();
                for (unsigned i = 0; i < n; i++) mtpu.out[i] = mtpu_recv[i];
                RING_PUBLISH();
                mtpu.rx = (uint8_t)(n + 1);
            }
            sie_wr(S_RXCSR1, (csr & ~0x64u) | 0x10u);
        }
    }
    mtpu_send(3, &mtpu.tx, mtpu_bulk, mtpu.in);
    mtpu_send(2, &mtpu.event, mtpu_intr, mtpu.notice);
}
