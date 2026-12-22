#pragma once
#include <stdint.h>
#include "mtp.h"

/* Control owns this state. AC79 and the host harness are little endian.
 * Allow DeviceInfo with 31 serial digits and a 16-character version,
 * or a complete GetObjectHandles response. */
enum { MTP_RX, MTP_DATA, MTP_FILE, MTP_ZLP, MTP_REPLY };
/* StorageID consists of physical store 1 and logical store 1. */
enum { MTP_VOLUME = (1u << 16) | 1u, MTP_BINARY = 0x3000, MTP_OK = 0x2001 };
enum { MTP_HIERARCHICAL = MTP_OBJECTS > MTP_KEYS };
static struct {
    unsigned epoch, generation, session, serial;
    uint64_t id[MTP_JOURNAL];
    uint32_t handle[MTP_OBJECTS], announced[MTP_JOURNAL];
    uint32_t cmd[8], since, result;
    unsigned received, phase, status, extra;
    uint8_t meta[16 + 4 * MTP_OBJECTS], packet[64];
    unsigned len, sent, key, size, offset, left, filled;
    const uint8_t *chunk;
} mtp;

static unsigned mtp_parent(unsigned k)
{
#ifdef G1_EXTENTS
    unsigned p = fs_parent(k);
    if (p) return mtp.handle[MTP_KEYS + p - 1];
#else
    (void)k;
#endif
    return 0;
}

static unsigned mtp_format(unsigned k)
{
    return MTP_BINARY + (k >= MTP_KEYS); /* 0x3001 Association */
}

static void mtp_reset(void)
{
    mtp_abort();
    memset(&mtp, 0, sizeof mtp);
}

static void mtp16(uint16_t x)
{
    memcpy(mtp.meta + mtp.len, &x, 2);
    mtp.len += 2;
}

static void mtp32(uint32_t x)
{
    mtp16(x);
    mtp16(x >> 16);
}

static void mtp64(uint64_t x)
{
    mtp32(x);
    mtp32(x >> 32);
}

static void mtp_string(const char *s)
{
    unsigned at = mtp.len++;
    if (*s) do {
        mtp.meta[at]++;
        mtp16(*s);
    } while (*s++);
}

static void mtp_name(unsigned k)
{
    char name[12];
    if (fs_name_text(mtp_catalog[k].name, name)) mtp_string(name);
}

static void mtp_array(const uint16_t *values, unsigned n)
{
    mtp32(n);
    while (n--) mtp16(*values++);
}

static void mtp_device(void)
{
    static const uint16_t ops[] = {
        0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x1007, 0x1008, 0x1009,
        0x1014, 0x1015, 0x9801, 0x9802, 0x9803
    };
    static const uint16_t events[] = { 0x4002, 0x4003 };
    mtp16(100); mtp32(6); mtp16(100); mtp_string("microsoft.com: 1.0;"); mtp16(0);
    mtp_array(ops, sizeof ops / 2);
    mtp_array(events, 2);
    mtp32(1); mtp16(0xd402);
    mtp32(0);
    mtp32(1 + MTP_HIERARCHICAL); mtp16(MTP_BINARY);
#ifdef G1_EXTENTS
    mtp16(0x3001);
#endif
    mtp_string("M-VAVE"); mtp_string("G1");
#ifdef APP_VERSION
    _Static_assert(sizeof(APP_VERSION) <= 17, "MTP version string");
    mtp_string(APP_VERSION);
#else
    mtp_string("dev");
#endif
#ifdef FELUCCA_USB_SERIAL_FN
    const char *sn = FELUCCA_USB_SERIAL_FN();
    mtp_string(sn && *sn ? sn : "0");
#else
    mtp_string("00000001");
#endif
}

static uint64_t mtp_object_id(unsigned k)
{
#ifdef G1_EXTENTS
    return k < MTP_JOURNAL ? mtp.id[k] : mtp_catalog[k].id;
#else
    return mtp.id[k];
#endif
}

/* Handles never alias a replacement in the same session. Coalesce changes
 * while interrupt IN is blocked, but always remove before adding. */
static void mtp_sync(int opening)
{
    unsigned k;
    for (k = 0; k < MTP_JOURNAL; k++) {
        if (opening || mtp.id[k] != mtp_catalog[k].id) {
            mtp.id[k] = mtp_catalog[k].id;
            mtp.handle[k] = mtp.id[k] ? ++mtp.serial : 0;
        }
        if (opening) mtp.announced[k] = mtp.handle[k];
    }
    if (opening) for (; k < MTP_OBJECTS; k++)
        mtp.handle[k] = mtp_catalog[k].id ? ++mtp.serial : 0;
}

static void mtp_notify(void)
{
    unsigned k;
    for (k = 0; k < MTP_JOURNAL; k++) {
        uint32_t old = mtp.announced[k], h = mtp.handle[k];
        if (old != h) {
            uint32_t event[] = { 16, old ? 0x40030004 : 0x40020004, 0xffffffffu, old ? old : h };
            if (mtp_usb_event(mtp.epoch, (const uint8_t *)event, 16))
                mtp.announced[k] = old ? 0 : h;
            break;
        }
    }
}

static const uint16_t mtp_props[] = {
    0xdc01, 0xdc02, 0xdc03, 0xdc04, 0xdc07, 0xdc0b, 0xdc41, 0xdc44
};

static unsigned mtp_property(unsigned prop, unsigned k, int desc)
{
    static const uint16_t types[] = { 6, 4, 4, 8, 0xffff, 6, 10, 0xffff };
    unsigned i;
    for (i = 0; i < sizeof mtp_props / 2; i++) if (prop == mtp_props[i]) break;
    if (i == sizeof mtp_props / 2) return 0xa801;
    if (desc) {
        mtp16(prop); mtp16(types[i]);
        mtp.meta[mtp.len++] = 0; /* read only */
        mtp.len += types[i] == 0xffff ? 1 : 1u << (types[i] / 2 - 1);
        mtp32(0);
        mtp.meta[mtp.len++] = 0;
    } else switch (prop) {
    case 0xdc01: mtp32(MTP_VOLUME); break;
    case 0xdc02: mtp16(mtp_format(k)); break;
    case 0xdc03: mtp16(1); break;
    case 0xdc04: mtp64(mtp_catalog[k].size); break;
    case 0xdc0b: mtp32(mtp_parent(k)); break;
    case 0xdc41: mtp64(mtp_object_id(k)); mtp64(mtp_catalog[k].name); break;
    default: mtp_name(k);
    }
    return MTP_OK;
}

static unsigned mtp_result(uint32_t value)
{
    mtp.extra = 1;
    mtp.result = value;
    return MTP_OK;
}

static unsigned mtp_command(void)
{
    unsigned op = mtp.cmd[1] >> 16, n = (mtp.cmd[0] - 12) / 4;
    unsigned a = mtp.cmd[3], b = mtp.cmd[4], c = mtp.cmd[5], k, count = 0;
    static const uint8_t params[] = { 0, 1, 0, 0, 1, 3, 3, 1, 1 };
    if (op != 0x1001 && op != 0x1002 && !mtp.session) return 0x2003;
    if (op >= 0x1001 && op <= 0x1009 && n != params[op - 0x1001]) return 0x201d;
    if (op >= 0x9801 && op <= 0x9803 && n != (op == 0x9801 ? 1u : 2u)) return 0x201d;
    if (op == 0x1008 || op == 0x1009 || op == 0x9803) {
        if (!a) return 0x2009;
        for (k = 0; k < MTP_OBJECTS && mtp.handle[k] != a; k++) {}
        if (k == MTP_OBJECTS) return 0x2009;
        if (op == 0x9803) return mtp_property(b, k, 0);
        if (op == 0x1009) {
            if (k >= MTP_KEYS) return 0x2009;
            mtp.key = k;
            mtp.size = mtp_catalog[k].size;
            mtp.phase = MTP_FILE;
            mtp.offset = mtp.left = 0;
            return MTP_OK;
        }
        mtp32(MTP_VOLUME); mtp16(mtp_format(k)); mtp16(1); mtp32(mtp_catalog[k].size);
        mtp.len += 26; /* no thumb or image */
        mtp32(mtp_parent(k)); mtp16(k >= MTP_KEYS); /* generic folder */
        mtp.len += 8;
        mtp_name(k);
        mtp.len += 3; /* unknown dates and keywords */
        return MTP_OK;
    }
    switch (op) {
    case 0x1001: mtp_device(); break;
    case 0x1002:
        if (mtp.session) { mtp_result(mtp.session); return 0x201e; }
        if (!a) return 0x201d;
        mtp.session = a;
        mtp.serial = 0;
        mtp_sync(1);
        break;
    case 0x1003: mtp.session = 0; break;
    case 0x1004: mtp32(1); mtp32(MTP_VOLUME); break;
    case 0x1005:
        if (a != MTP_VOLUME) return 0x2008;
        mtp16(3); mtp16(2 + MTP_HIERARCHICAL); mtp16(1);
        for (k = 0; k < MTP_KEYS; k++) if (mtp.handle[k]) count += mtp_catalog[k].size;
        mtp64(count); mtp64(0); mtp32(0);
        mtp_string("G1");
#if G1_CATALOGUE
        mtp_string("GFP2");
#else
        mtp_string("GFP1");
#endif
        break;
    case 0x1006: case 0x1007:
        if (a != MTP_VOLUME && a != 0xffffffffu) return 0x2008;
        if (c && c != 0xffffffffu) {
            for (k = MTP_KEYS; k < MTP_OBJECTS && mtp.handle[k] != c; k++) {}
            if (k == MTP_OBJECTS) return 0x201a;
        }
        /* Stage matching handles after the count; only GetObjectHandles
         * publishes a data phase. */
        for (k = 0; k < MTP_OBJECTS; k++) {
            if (!mtp.handle[k] || (b && b != mtp_format(k))) continue;
            if (c && mtp_parent(k) != (c == 0xffffffffu ? 0 : c)) continue;
            memcpy(mtp.meta + 16 + 4*count++, &mtp.handle[k], 4);
        }
        if (op == 0x1006) return mtp_result(count);
        mtp32(count);
        mtp.len += 4*count;
        break;
    case 0x1014: case 0x1015:
        if (n != 1) return 0x201d;
        if (a != 0xd402) return 0x200a;
        if (op == 0x1014) {
            mtp16(a); mtp16(0xffff); mtp.len++;
            mtp_string("G1");
        }
        mtp_string("G1");
        if (op == 0x1014) mtp.len++;
        break;
    case 0x9801:
        if (a && a - MTP_BINARY > MTP_HIERARCHICAL) return 0x2014;
        mtp_array(mtp_props, sizeof mtp_props / 2);
        break;
    case 0x9802:
        if (b && b - MTP_BINARY > MTP_HIERARCHICAL) return 0x2014;
        return mtp_property(a, 0, 1);
    case 0x100b: case 0x100c: case 0x100d: case 0x100f: case 0x1012:
    case 0x1019: case 0x101a: case 0x9808: return 0x200e;
    case 0x1016: case 0x1017: case 0x9804: case 0x9806: return 0x200f;
    default: return 0x2005;
    }
    return MTP_OK;
}

static void mtp_receive(uint32_t now)
{
    int n = mtp_usb_rx(mtp.epoch, mtp.packet);
    if (mtp.received && now - mtp.since >= 1000) mtp.received = 0;
    if (n <= 0) return;
    if (!mtp.received) memset(mtp.cmd, 0, sizeof mtp.cmd);
    unsigned room = sizeof mtp.cmd - mtp.received;
    memcpy((uint8_t *)mtp.cmd + mtp.received, mtp.packet, (unsigned)n > room ? room : (unsigned)n);
    mtp.received += n;
    mtp.since = now;
    if (mtp.received < 4) return;
    unsigned size = mtp.cmd[0];
    int valid = size >= 12 && size <= sizeof mtp.cmd && !(size & 3);
    if (valid && mtp.received < size) return;
    valid = valid && mtp.received == size && (uint16_t)mtp.cmd[1] == 1;
    mtp.received = mtp.sent = mtp.extra = 0;
    mtp.phase = MTP_REPLY;
    memset(mtp.meta, 0, sizeof mtp.meta);
    mtp.len = 12;
    mtp.status = valid ? mtp_command() : 0x201d;
    if (mtp.len > 12) mtp.phase = MTP_DATA;
    unsigned total = mtp.phase == MTP_FILE ? 12 + mtp.size : mtp.len;
    mtp.len = 0;
    mtp32(total); mtp16(2); mtp16(mtp.cmd[1] >> 16); mtp32(mtp.cmd[2]);
    mtp.len = total;
    memcpy(mtp.packet, mtp.meta, 12);
    mtp.filled = 12;
}

/* Retain a packet across backpressure and chunk boundaries. Never expose
 * the header before Storage accepts the read, or pad a truncated transfer. */
static void mtp_file(void)
{
    unsigned k = mtp.key;
    int rc = -1;
    uint64_t id = mtp_object_id(k);
    if (mtp_catalog[k].id != id) goto failed;
    if (mtp.filled < 64 && mtp.offset < mtp.size) {
        if (!mtp.left) {
            rc = mtp_read(k, id, mtp.offset, &mtp.chunk, &mtp.left);
            if (rc <= 0 || !mtp.left || mtp.left > mtp.size - mtp.offset) {
                mtp.left = 0;
                if (!rc) return;
                goto failed;
            }
        }
        unsigned n = 64 - mtp.filled;
        if (n > mtp.left) n = mtp.left;
        memcpy(mtp.packet + mtp.filled, mtp.chunk, n);
        mtp.chunk += n;
        mtp.left -= n;
        mtp.offset += n;
        mtp.filled += n;
        if (mtp.filled < 64 && mtp.offset < mtp.size) return;
    }
    if (mtp_usb_tx(mtp.epoch, mtp.packet, mtp.filled)) {
        mtp.sent += mtp.filled;
        mtp.filled = 0;
    }
    return;
failed:
    mtp_abort();
    mtp.status = rc == -2 && !mtp.sent ? 0x2019 : 0x2007;
    mtp.phase = mtp.sent ? MTP_ZLP : MTP_REPLY;
}

static void mtp_poll(uint32_t now)
{
    unsigned epoch = mtp_usb_epoch(), generation = mtp_usb_session();
    if (epoch != mtp_usb_epoch()) return;
    if (generation != mtp.generation || epoch != mtp.epoch) {
        mtp_abort();
        if (generation != mtp.generation) mtp.session = 0;
        mtp.generation = generation;
        mtp.epoch = epoch;
        mtp.phase = MTP_RX;
        mtp.received = 0;
    }
    switch (mtp.phase) {
    case MTP_RX:
        if (mtp.session) mtp_sync(0);
        mtp_receive(now);
        if (mtp.session && mtp.phase == MTP_RX && !mtp.received) mtp_notify();
        return;
    case MTP_DATA: {
        unsigned n = mtp.len - mtp.sent;
        if (n > 64) n = 64;
        if (mtp_usb_tx(epoch, mtp.meta + mtp.sent, n)) mtp.sent += n;
        break;
    }
    case MTP_FILE: mtp_file(); break;
    case MTP_ZLP:
        if (mtp_usb_tx(epoch, mtp.packet, 0)) mtp.phase = MTP_REPLY;
        return;
    case MTP_REPLY:
        mtp.len = 0;
        mtp32(12 + 4 * mtp.extra); mtp16(3); mtp16(mtp.status); mtp32(mtp.cmd[2]);
        if (mtp.extra) mtp32(mtp.result);
        if (mtp_usb_tx(epoch, mtp.meta, mtp.len)) mtp.phase = MTP_RX;
        return;
    }
    if (mtp.sent == mtp.len) mtp.phase = mtp.len % 64 ? MTP_REPLY : MTP_ZLP;
}
