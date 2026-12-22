/* Host integration: real map-4 NOR, worker and protocol. Only the USB
 * packet endpoints and peers of the cooperative worker are simulated.
 * Optional argv: a 1 MiB migration replay and its first writable sector. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define G1_DYNAMIC 1
#define G1_FREERTOS 1
#define G1_LIBRARY 1
#define G1_MTP 1
#include "../app/bytes.h"

static uint8_t flash[1048576];
static unsigned ops;
static uint32_t plat_ticks24(void) { return 0; }
#define US(t) (t)
static const uint8_t *plat_data(unsigned off)
{
    assert(off < sizeof flash);
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off % n) && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, n);
    ops++;
    return 0;
}
static int plat_data_erase(unsigned off) { (void)off; abort(); }
#include "../app/g1fs.h"
static uint8_t result[FS_MAX];
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    assert(at+n <= sizeof result);
    memcpy(result+at, p, n);
    return 0;
}
#include "storage.h"

static uint8_t cmd[32], wire[FS_MAX + 64];
static unsigned request_len, received, txid;
static unsigned mtp_usb_epoch(void) { return 1; }
static unsigned mtp_usb_session(void) { return 1; }
static int mtp_usb_rx(unsigned epoch, uint8_t *dst)
{
    if (epoch != 1 || !request_len) return -1;
    unsigned n = request_len;
    memcpy(dst, cmd, n);
    request_len = 0;
    return (int)n;
}
static int mtp_usb_tx(unsigned epoch, const uint8_t *src, unsigned n)
{
    assert(epoch == 1 && n <= 64 && received+n <= sizeof wire);
    if (now % 5 == 0) return 0; /* exercise packet backpressure */
    if (n) memcpy(wire + received, src, n);
    received += n;
    return 1;
}
static int mtp_usb_event(unsigned epoch, const uint8_t *src, unsigned n)
{
    (void)epoch; (void)src; (void)n;
    return 1;
}
#include "../app/mtp_protocol.h"

static unsigned transaction(unsigned op, unsigned count, unsigned p1)
{
    request_len = 12 + count*4;
    received = 0;
    wr32(cmd, request_len);
    wr32(cmd+4, op*65536 + 1);
    wr32(cmd+8, txid);
    wr32(cmd+12, p1);
    for (unsigned i = 0; i < 3000; ++i) {
        ++now;
        work_service();
        mtp_poll(now);
        if (posted) run_worker();
        if (received < 12) continue;
        unsigned data = wire[4] == 2 ? rd32(wire) : 0;
        if (data) assert(data >= 12 && data <= FS_MAX+12 &&
                         rd32(wire+4) == op*65536+2 && rd32(wire+8) == txid);
        if (received < data+12) continue;
        assert(received == data+12 && rd32(wire+data) == 12);
        assert(rd32(wire+data+4) == 0x20010003 && rd32(wire+data+8) == txid);
        ++txid;
        return data ? data-12 : 0;
    }
    abort();
}

int main(int argc, char **argv)
{
    g1_first = 0x6d;
    if (argc == 3) {
        g1_first = strtoul(argv[2], NULL, 0);
        FILE *f = fopen(argv[1], "rb");
        assert(f && fread(flash, 1, sizeof flash, f) == sizeof flash && fgetc(f) == EOF);
        fclose(f);
        assert(!fs_mount());
    } else {
        assert(argc == 1);
        memset(flash, 255, sizeof flash);
        assert(!fs_mount());
        for (unsigned i = 0; i < sizeof notes; ++i) notes[i] = (uint8_t)(i/3);
        assert(work_capture());
        assert(!fs_write(FS_WORK, (const uint8_t *)&work_image, storage.size));
    }
    assert(!fs_read(FS_WORK, collect, 0, -1) && rd32(result) == WORK_MAGIC);
    unsigned size = rd32(fs_at(fs.root[FS_WORK])+24), before = ops;
    storage_refresh();
    mtp_refresh();
    mtp_reset();
    assert(!transaction(0x1002, 1, 1)); /* OpenSession */
    assert(transaction(0x1007, 3, ~0u) >= 8 && rd32(wire+12) == 1);
    unsigned handle = rd32(wire+16);
    assert(transaction(0x1008, 1, handle) >= 52 && rd32(wire+20) == size);
    assert(transaction(0x1009, 1, handle) == size && !memcmp(wire+12, result, size));
    assert(!transaction(0x1003, 0, 0));
    assert(ops == before && !work_busy() && !posted);
    printf("MTP: %u exact persisted bytes, no NOR writes\n", size);
}
