/* ---- the loop out to a computer, for a .mid (0.3.1) --------------------------------------------
 * A page on the computer (jakehandy.com/h1/midi) asks over USB MIDI with F0 7D 68 31 4C F7 ("h1" "L") and
 * gets the loop as it is recorded, every note with its time, velocity, instrument and layer, and makes the
 * file there. So the FM-1 needs no file format of its own and no storage: a few hundred bytes of code.
 * Every frame is F0 7D 68 31, a letter, then 7-bit bytes (each 7 bytes as an eighth of their top bits and
 * the seven low ones) and F7:
 *   'H'  h1_loop_export's meta (H1_META_N bytes), then the blob's length (4 bytes, little-endian)
 *   'D'  the chunk's number (two 7-bit bytes, low first), then up to EX_CHUNK bytes of the blob
 *   'E'  the CRC-32 of the blob as sent (4 bytes), the end
 *   'X'  given up: the loop changed while it went (a take)
 * One packet per worker slice (per display frame on bare builds), never wait on the USB ring. */
#define EX_CHUNK 196u                            /* 28 groups of 7: 224 bytes on the wire */
static struct { uint32_t usb, progress; } ex;     /* zero session: no export owns the link */
struct LoopExport {
    const uint8_t *p;
    uint32_t n, at, gen, crc;
    uint16_t chunk;
    uint8_t header[H1_META_N + 4];
};
static uint8_t ex_frame[8 + EX_CHUNK + EX_CHUNK / 7u + 2u];

static uint32_t ex_pack(uint8_t *d, const uint8_t *s, uint32_t n)   /* 7 bytes -> 8 */
{
    uint32_t o = 0, i, k;
    for (i = 0; i < n; i += 7u) {
        uint8_t hi = 0;
        uint32_t m = n - i < 7u ? n - i : 7u;
        for (k = 0; k < m; k++)
            hi |= (uint8_t)((s[i + k] >> 7) << k);
        d[o++] = hi;
        for (k = 0; k < m; k++)
            d[o++] = s[i + k] & 0x7Fu;
    }
    return o;
}

static int ex_send(uint8_t kind, const uint8_t *pre, uint32_t npre, const uint8_t *body, uint32_t nbody)
{
    uint32_t o = 0;
    ex_frame[o++] = 0xF0; ex_frame[o++] = 0x7D; ex_frame[o++] = 0x68; ex_frame[o++] = 0x31; ex_frame[o++] = kind;
    while (npre--)
        ex_frame[o++] = *pre++;
    o += ex_pack(ex_frame + o, body, nbody);
    ex_frame[o++] = 0xF7;
    if (plat_usb_session() != ex.usb || plat_sysex_send(ex_frame, o) != 0) {
        ex.usb = 0;
        h1_toast("LOOP NOT SENT");
        return 0;
    }
    ex.progress = plat_ms();
    return 1;
}

#include "g1.h"

static void ex_expire(void)
{
    if (ex.usb && (plat_usb_session() != ex.usb || plat_ms() - ex.progress > 5000u)) {
        ex.usb = 0;
        h1_toast("LOOP NOT SENT");
    }
}

enum CommResult { COMM_OTHER, COMM_HANDLED, COMM_EXPORT };

static enum CommResult comm_dispatch(const uint8_t *p, uint32_t n)
{
    ex_expire();
    if (g1_request(p, n) || g1_live())
        return COMM_HANDLED;
    if (n < 4u || p[0] != 0x7Du || p[1] != 0x68u || p[2] != 0x31u || p[3] != 0x4Cu)
        return COMM_OTHER;
    ex.usb = plat_usb_session();
    if (!ex.usb)
        return COMM_HANDLED;
    ex.progress = plat_ms();
    h1_toast("SENDING LOOP");
    return COMM_EXPORT;
}

static void ex_begin(struct LoopExport *loop)
{
    loop->gen = h1_loop_gen();
    loop->p = (const uint8_t *)h1_loop_export(&loop->n, loop->header);
    wr32(loop->header + H1_META_N, loop->n);
    loop->at = loop->chunk = 0;
    loop->crc = 0xFFFFFFFFu;
}

static int ex_unchanged(const struct LoopExport *loop)
{
    if (h1_loop_gen() == loop->gen)
        return 1;
    if (ex_send('X', 0, 0, 0, 0))
        h1_toast("LOOP CHANGED");
    ex.usb = 0;
    return 0;
}

static int ex_ready(const struct LoopExport *loop)
{
    ex_expire();
    return ex.usb && plat_sysex_room() >= sizeof ex_frame && ex_unchanged(loop);
}

static void ex_header(const struct LoopExport *loop)
{
    ex_send('H', 0, 0, loop->header, sizeof loop->header);
}

static void ex_data(struct LoopExport *loop)
{
    uint8_t b[EX_CHUNK], no[2];
    uint32_t i, k = loop->n - loop->at;
    if (k > EX_CHUNK)
        k = EX_CHUNK;
    no[0] = (uint8_t)(loop->chunk & 0x7Fu);
    no[1] = (uint8_t)(loop->chunk >> 7 & 0x7Fu);
    /* Audio may edit the live blob. Pack and checksum the same bytes. */
    for (i = 0; i < k; i++)
        b[i] = loop->p[loop->at + i];
    if (!ex_unchanged(loop))
        return;
    loop->crc = crc32_run(loop->crc, b, k);
    loop->at += k;
    loop->chunk++;
    ex_send('D', no, 2, b, k);
}

static void ex_end(const struct LoopExport *loop)
{
    uint8_t b[4];
    wr32(b, ~loop->crc);
    if (ex_send('E', 0, 0, b, 4))
        h1_toast("LOOP SENT");
    ex.usb = 0;
}

#ifdef G1_FREERTOS
/* Only Control submits. The borrowed frame remains owned by the caller until
 * the worker clears p. Neither dispatch nor a packet send yields to a peer. */
static struct {
    const uint8_t *p;
    uint32_t n, usb;
    int claimed;
} incoming;

static int comm_receive(void)
{
    enum CommResult result;
    if (!incoming.p)
        return 0;
    /* A reset while Control yielded invalidates the borrowed frame. */
    result = incoming.usb != plat_usb_session() ? COMM_HANDLED :
             comm_dispatch(incoming.p, incoming.n);
    incoming.claimed = result != COMM_OTHER;
    incoming.p = 0;
    return result == COMM_EXPORT;
}

static int ex_wait(const struct LoopExport *loop)
{
    while (ex.usb) {
        g1_wait(1);
        if (comm_receive())
            return 0; /* restart: unwind this snapshot before taking another */
        if (plat_ms() != ex.progress && ex_ready(loop))
            return 1;
    }
    return 0;
}

static void ex_export(void)
{
    struct LoopExport loop;
    ex_begin(&loop);
    if (!ex_wait(&loop))
        return;
    ex_header(&loop);
    while (loop.at < loop.n) {
        if (!ex_wait(&loop))
            return;
        ex_data(&loop);
    }
    if (ex_wait(&loop))
        ex_end(&loop);
}

void g1_comms_task(void *arg)
{
    (void)arg;
    for (;;) {
        g1_wait(UINT32_MAX);
        comm_receive();
        while (ex.usb)
            ex_export();
    }
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    if (!p)
        return 0;
    incoming.usb = plat_usb_session();
    incoming.n = n;
    incoming.p = p;
    g1_wake(G1_COMMS);
    while (incoming.p)
        g1_pass();
    return incoming.claimed;
}

static void comms_cancel(void)
{
    /* Control owns the CPU here; the worker never retains a partial packet. */
    ex.usb = 0;
    g1.token = 0;
}
#else
static struct LoopExport bare_loop;
static int header_pending;

int app_sysex(const uint8_t *p, uint32_t n)
{
    enum CommResult result = comm_dispatch(p, n);
    if (result == COMM_EXPORT) {
        ex_begin(&bare_loop);
        header_pending = 1;
    }
    return result != COMM_OTHER;
}

static void ex_step(void)
{
    if (!ex_ready(&bare_loop))
        return;
    if (header_pending) {
        header_pending = 0;
        ex_header(&bare_loop);
    } else if (bare_loop.at < bare_loop.n)
        ex_data(&bare_loop);
    else
        ex_end(&bare_loop);
}
#endif

static void comms_reset(void)
{
    ex.usb = 0;
    g1.token = 0;
#ifdef G1_FREERTOS
    incoming.p = 0;
#endif
}
