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
#ifdef G1_EXTENTS
#include "../app/fs_extent.h"
static uint32_t volume[65536];
#define WIRE_MAX sizeof volume
#else
#define WIRE_MAX FS_MAX
#endif
static uint8_t result[FS_MAX];
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    assert(at+n <= sizeof result);
    memcpy(result+at, p, n);
    return 0;
}
#include "storage.h"

static uint8_t cmd[32], wire[WIRE_MAX + 64];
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
    abort(); /* steady catalogue */
}
#include "../app/mtp_protocol.h"

static unsigned request(unsigned op, unsigned count, unsigned p1, unsigned p2,
                        unsigned p3, unsigned status)
{
    request_len = 12 + count*4;
    received = 0;
    wr32(cmd, request_len);
    wr32(cmd+4, op*65536 + 1);
    wr32(cmd+8, txid);
    wr32(cmd+12, p1);
    wr32(cmd+16, p2);
    wr32(cmd+20, p3);
    for (unsigned i = 0; i < WIRE_MAX; ++i) {
        ++now;
        work_service();
        mtp_poll(now);
        if (posted) run_worker();
        if (received < 12) continue;
        unsigned data = wire[4] == 2 ? rd32(wire) : 0;
        if (data) assert(data >= 12 && data <= WIRE_MAX+12 &&
                         rd32(wire+4) == op*65536+2 && rd32(wire+8) == txid);
        unsigned reply = op == 0x1006 && status == MTP_OK ? 16 : 12;
        if (received < data+reply) continue;
        assert(received == data+reply && rd32(wire+data) == reply);
        assert(rd32(wire+data+4) == status*65536+3 && rd32(wire+data+8) == txid);
        ++txid;
        return data ? data-12 : 0;
    }
    abort();
}

static unsigned transaction(unsigned op, unsigned count, unsigned p1)
{
    return request(op, count, p1, 0, 0, MTP_OK);
}

#ifdef G1_EXTENTS
static unsigned all[MTP_OBJECTS], total, seen[MTP_OBJECTS];

static unsigned list(unsigned format, unsigned parent, unsigned *handles)
{
    assert(!request(0x1006, 3, MTP_VOLUME, format, parent, MTP_OK));
    unsigned count = rd32(wire+12);
    assert(count <= MTP_OBJECTS);
    assert(request(0x1007, 3, ~0u, format, parent, MTP_OK) == 4 + 4*count);
    assert(rd32(wire+12) == count);
    memcpy(handles, wire+16, count*4);
    return count;
}

/* Return handle, ObjectInfo and immutable GetObject data in tree order. */
static void walk(unsigned parent)
{
    unsigned handles[MTP_OBJECTS], filtered[MTP_OBJECTS];
    unsigned selector = parent ? parent : ~0u;
    unsigned count = list(0, selector, handles);
    unsigned files = list(0x3000, selector, filtered);
    assert(files <= count && !memcmp(handles, filtered, 4*files));
    assert(list(0x3001, selector, filtered) == count-files);
    assert(!memcmp(handles+files, filtered, 4*(count-files)));
    for (unsigned i = 0; i < count; ++i) {
        unsigned h = handles[i], j = 0;
        while (j < total && all[j] != h) ++j;
        assert(h && j < total && !seen[j]++);
        mtp_refresh();
        mtp_poll(++now);
        unsigned folder = i >= files, format = 0x3000 + folder;
        assert(request(0x9803, 2, h, 0xdc0b, 0, MTP_OK) == 4 && rd32(wire+12) == parent);
        assert(request(0x9803, 2, h, 0xdc02, 0, MTP_OK) == 2 && (rd32(wire+12)&65535) == format);
        unsigned info = transaction(0x1008, 1, h);
        assert(rd32(wire+16) == 65536 + format && rd32(wire+50) == parent);
        assert(rd32(wire+54) == folder);
        assert(fwrite(&h, 4, 1, stdout) == 1);
        assert(info >= 52 && fwrite(wire+12, 1, info, stdout) == info);
        unsigned size = rd32(wire+20);
        if (folder) {
            assert(!size && !request(0x1009, 1, h, 0, 0, 0x2009));
            walk(h);
        } else
#if !G1_CATALOGUE
        if (j >= MTP_JOURNAL)
#endif
        {
            assert(transaction(0x1009, 1, h) == size);
            assert(fwrite(wire+12, 1, size, stdout) == size);
        }
    }
}

static unsigned check_extents(void)
{
    assert(transaction(0x1005, 1, MTP_VOLUME) >= 26 && rd32(wire+12) == 0x00030003);
    assert(transaction(0x9801, 1, 0x3001) > 4);
    assert(request(0x9802, 2, 0xdc0b, 0x3001, 0, MTP_OK) > 4);
    total = list(0, 0, all);
#if G1_CATALOGUE
    assert(total > fs_pins.count);
#else
    assert(total == MTP_JOURNAL + fs_pins.count + FS_DRAWERS);
#endif
    assert(!request(0x1007, 3, ~0u, 0, all[0], 0x201a));
#if !G1_CATALOGUE
    storage_pause(1);
#endif
    walk(0);
    storage_pause(0);
    for (unsigned i = 0; i < total; ++i) assert(seen[i]);
    return all[FS_WORK];
}
#endif

int main(int argc, char **argv)
{
    g1_first = 0x6d;
    if (argc == 3) {
        g1_first = strtoul(argv[2], NULL, 0);
        FILE *f = fopen(argv[1], "rb");
        assert(f && fread(flash, 1, sizeof flash, f) == sizeof flash && fgetc(f) == EOF);
        fclose(f);
#if G1_CATALOGUE
        unsigned bytes = fread(volume, 1, sizeof volume, stdin);
        for (unsigned k = 0; k < 35; ++k) fs.names[k] = fs_legacy_entry(k);
        assert(feof(stdin) && !fs_extent_mount(&fs_pins, (const uint8_t *)volume, bytes));
        assert(!fs_mount() && !fs_catalogue_mount());
#else
        assert(!fs_mount());
#endif
    } else {
        assert(argc == 1);
        memset(flash, 255, sizeof flash);
        assert(!fs_mount());
        for (unsigned i = 0; i < sizeof notes; ++i) notes[i] = (uint8_t)(i/3);
        assert(work_capture());
        assert(!fs_write(FS_WORK, (const uint8_t *)&work_image, storage.size));
    }
    assert(!fs_read(FS_WORK, collect, 0, -1) && rd32(result) == WORK_MAGIC);
#if defined(G1_EXTENTS) && !G1_CATALOGUE
    for (unsigned i = 1; i < FS_KEYS; ++i) assert(!fs_write(i, result, 1));
    unsigned bytes = fread(volume, 1, sizeof volume, stdin);
    assert(feof(stdin) && !fs_extent_mount(&fs_pins, (const uint8_t *)volume, bytes));
#endif
    unsigned size = rd32(fs_at(fs.root[FS_WORK])+24), before = ops;
    storage_refresh();
#ifdef G1_EXTENTS
    mtp_init_extents();
#endif
    mtp_reset();
    assert(!transaction(0x1002, 1, 1)); /* OpenSession */
#ifdef G1_EXTENTS
    unsigned handle = check_extents();
#else
    assert(transaction(0x1007, 3, ~0u) >= 8 && rd32(wire+12) == 1);
    unsigned handle = rd32(wire+16);
#endif
    assert(transaction(0x1008, 1, handle) >= 52 && rd32(wire+20) == size);
    assert(transaction(0x1009, 1, handle) == size && !memcmp(wire+12, result, size));
    assert(!transaction(0x1003, 0, 0));
    assert(ops == before && !work_busy() && !posted);
#ifndef G1_EXTENTS
    printf("MTP: %u exact persisted bytes, no NOR writes\n", size);
#endif
}
