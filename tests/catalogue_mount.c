/* Host NOR, real GFX2/GFP2 mount and MTP publication. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_CATALOGUE 1
#define G1_EXTENTS 1
#define G1_MTP 1
#include "../app/bytes.h"

static uint8_t flash[1048576];
static const uint8_t *plat_data(unsigned off) { return flash + off; }
static int plat_data_write(unsigned off, const void *p, unsigned n)
{
    assert(n == 256 && !(off & 255) && ring_blank(flash + off, n));
    memcpy(flash + off, p, n);
    return 0;
}
static int plat_data_erase(unsigned off) { memset(flash + off, 255, 4096); return 0; }
#include "../app/g1fs.h"
#include "../app/fs_extent.h"
#include "catalogue_tx.h"
#include "../app/mtp.h"

/* Drive the Storage mailbox synchronously. */
static struct {
    unsigned paused, op;
    struct {
        unsigned key, part, offset, length, phase, yield, crc;
        uint64_t id;
        uint8_t data[MTP_CHUNK];
    } read;
} storage;
enum { WORK_MTP, G1_STORAGE, project = 0 };
static int work_busy(void) { return 0; }
static void g1_wake(unsigned task) { assert(task == G1_STORAGE); }
#include "../app/mtp_store.h"

static uint8_t rows[CAT_TX_SIZE], raw[3007];
static uint32_t aligned[1024];
static uint8_t *volume = (uint8_t *)aligned;
static FsName start, source, asset, physical;

static void row(unsigned id, FsName name, unsigned parent, uint64_t ref)
{
    uint8_t *p = rows + (id-1)*17;
    fs_putid(p, name);
    p[8] = parent;
    fs_putid(p+9, ref);
}

static void gfx(void)
{
    /* Literal x followed by 167 overlapping distance-one matches. */
    memset(raw, 'x', sizeof raw);
    uint8_t *p = volume + 44;
    for (unsigned i = 0; i < 168; ++i) {
        if (!(i % 8)) *p++ = i ? 255 : 254;
        if (!i) *p++ = 'x';
        else { *p++ = 0; *p++ = 0xf0; }
    }
    unsigned bytes = p - (volume + 44), total = 44 + ((bytes+3) & ~3u);
    memcpy(volume, "G1FSGFX2", 8);
    wr32(volume+8, 1);
    wr32(volume+12, total);
    fs_putid(volume+20, physical);
    wr32(volume+28, 44);
    wr32(volume+32, bytes);
    wr32(volume+36, sizeof raw);
    wr32(volume+40, crc32_of(raw, sizeof raw));
    for (unsigned i = 0; i < 3; i++) {
        volume[7] = i == 0 ? '1' : '2';
        volume[44] = i == 1 ? 255 : 254;
        wr32(volume+16, ~crc32_run(crc32_run(~0u, volume, 16), volume+20, total-20));
        assert(!!fs_extent_mount(&fs_pins, volume, total) == (i != 2));
    }
    assert(fs_pinned(physical) && !fs_pinned(asset));
    assert(fs_extent_lookup(&fs_pins, physical, NULL));
}

static void write_file(FsName key)
{
    FsSpan src[4] = {{raw, 20}};
    assert(!fs_begin_name(key, src));
    while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
}

static int sink(unsigned at, const uint8_t *p, unsigned n)
{
    return at || n != 20 || memcmp(p, raw, n);
}

static void publish(int valid)
{
    uint64_t revision = fs.root[FS_CAT_KEY] ? fs_id(fs_at(fs.root[FS_CAT_KEY])+8) : 0;
    assert(!cat_commit(FS_CAT_NAME, rows, revision));
    assert(!fs_mount());
    assert((fs_catalogue_mount() == 0) == valid);
    if (!valid) assert(fs_extent_lookup(&fs_pins, asset, NULL));
}

static void check_mtp(void)
{
    unsigned k = fs_lookup(source);
    mtp_refresh();
    mtp_init_extents();
    assert(MTP_OBJECTS == 169 && mtp_catalog[k].name == start && fs_parent(k) == 41);
    assert(!mtp_catalog[1].id && !mtp_catalog[128].id && !mtp_catalog[167].id);
    assert(mtp_catalog[168].name == fs_name_pack("Panel", 0) && fs_parent(168) == 3);
    assert(mtp_catalog[64].name == (asset & FS_NAME_MASK) && fs_parent(64) == 41);
    unsigned count = 0;
    for (unsigned i = 0; i < MTP_OBJECTS; i++) count += !!mtp_catalog[i].id;
    assert(count == 5);
    const uint8_t *p;
    unsigned n;
    uint64_t id = mtp_catalog[64].id;
    assert(mtp_read(64, id, 0, &p, &n) == 1 && n < sizeof raw);
    mtp_abort();
    assert(mtp_read(k, mtp_catalog[k].id, 0, &p, &n) == 0);
    mtp_fetch();
    storage.read.phase = MTP_READY;
    assert(mtp_read(k, mtp_catalog[k].id, 0, &p, &n) == 1 && !sink(0, p, n));
    for (unsigned at = 0; at < sizeof raw; at += n) {
        assert(mtp_read(64, id, at, &p, &n) == 1);
        assert(n && n <= sizeof raw - at && !memcmp(raw+at, p, n));
        mtp_refresh(); /* displace Storage scratch between chunks */
    }
    assert(!fs_publish(1, 0));
    mtp_refresh();
    assert(mtp_catalog[1].id && mtp_catalog[1].name == fs_name_pack("Slot", 0));
    assert(!fs_publish(1, -1));
    mtp_refresh();
    assert(!mtp_catalog[1].id && !fs_mount() && !fs_catalogue_mount());
}

int main(void)
{
    memset(flash, 255, sizeof flash);
    assert(!fs_mount());
    start = fs_name_pack("startup.fs", 0);
    source = fs_name_pack("old.fs", 0);
    asset = fs_name_pack("art.bc", 5);
    physical = fs_name_pack("base.bc", 5);
    gfx();
    write_file(fs_legacy_entry(0));
    write_file(source);
    assert(!fs_mount() && fs_catalogue_mount());
    row(3, fs_name_pack("Root", 0), 0, 0);
    row(41, fs_name_pack("Panel", 0), 3, 0);
    for (unsigned k = 0; k < 35; k++)
        row(42+k, k == 1 ? fs_name_pack("Slot", 1) : fs_legacy_entry(k), 3,
            fs_default_name(k)+1);
    row(115, start, 41, source+1);
    row(169, asset, 41, FS_RESERVED+1);
    publish(1);
    assert(!fs_read_visible(start, sink) && fs_read_visible(source, sink));
    FsExtent f;
    assert(fs_extent_lookup(&fs_pins, physical, &f));
    assert(!fs_extent_lookup(&fs_pins, asset, &f) && f.name == asset);
    check_mtp();

    row(3, fs_name_pack("Root", 0), 41, 0); publish(0); /* cycle */
    row(3, fs_name_pack("Root", 0), 2, 0); publish(0); /* orphan */
    row(3, fs_name_pack("Root", 0), 0, 0);
    row(43, 0, 0, 0); publish(0); /* missing absent role */
    row(43, fs_name_pack("Slot", 0), 3, fs_default_name(1)+1); publish(0);
    row(43, fs_name_pack("Slot", 1), 3, fs_default_name(1)+1);
    row(169, 0, 0, 0); publish(0); /* unbound extent */
    row(169, asset, 41, FS_RESERVED+2); publish(0);
    row(169, asset ^ FS_COMPRESSED, 41, FS_RESERVED+1); publish(0);
    row(169, asset, 41, FS_RESERVED+1);
    row(115, 0, 0, 0); publish(0); /* unbound journal file */
    row(115, FS_CAT_NAME, 41, source+1); publish(0);
    row(115, start, 41, FS_CAT_NAME+1); publish(0);
    row(115, asset & FS_NAME_MASK, 41, source+1); publish(0);
    row(115, start, 41, source+1);
    row(116, source, 0, source+1); publish(0);
    row(116, 0, 0, 0); publish(1);
    /* A consistent CAT2 binding must still reject executable startup source. */
    write_file(source | FS_RAM_EXEC);
    row(115, start | FS_RAM_EXEC, 41, source+1);
    publish(1);
    assert(fs_read_visible(start, sink));
    puts("C4 catalogue mount and MTP OK");
}
