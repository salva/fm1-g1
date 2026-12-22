#pragma once
#include <stdint.h>

/* Private unity-build boundary. Journal keys precede pinned GFX1 files.
 * A zero id denotes absence. Never expose a movable NOR address to USB. */
#include "fs_name.h"
#define MTP_JOURNAL 64u
#ifdef G1_EXTENTS
#define MTP_EXTENTS 64u
#define MTP_OBJECTS (MTP_KEYS + FS_DRAWERS)
#else
#define MTP_EXTENTS 0u
#define MTP_OBJECTS MTP_KEYS
#endif
#define MTP_KEYS (MTP_JOURNAL + MTP_EXTENTS)
#define MTP_CHUNK 1640u
typedef struct {
    uint64_t id;
    uint32_t size;
    FsName name;
} MtpEntry;
static MtpEntry mtp_catalog[MTP_OBJECTS];

/* Control calls mtp_poll(now) after Storage admission. mtp_read(key, id,
 * offset, &data, &length) is nonblocking: 0 pending, 1 copied chunk valid
 * until next request, -1 stale/bad, -2 busy. mtp_abort() orphans posted
 * work; only Storage completion can release that mailbox.
 *
 * USB RX and TX take an epoch so a poll interrupted by bus reset cannot
 * consume the next session's command or send an old packet. Cancel changes
 * the epoch alone; a link reset changes the session generation as well. */
