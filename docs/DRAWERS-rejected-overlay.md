# Rejected alternative: a user overlay on fixed factory drawers

**Superseded by [the single writable catalogue](DRAWERS.md).** Keeping
factory drawers immutable fails the editing requirement. The GFP1 trace
and the simulated wear measurements below document the old alternatives,
not the performance or acceptance criteria of the replacement design.

Design analysis, **not a shipped disk format**. Baseline: firmware `80251b7`,
Companion `9826db5`, map 4, `G1D4`, 17 sounds. The experiment is host-only.

## Decision

Keep the 21 factory drawers as read-only defaults. Put **every user change**
in the existing rotating journal. Store nine drawer entries together in one
copy-on-write record. A drawer has an identity independent of its address;
its children refer to that identity. Never maintain a writable directory
sector, allocation bitmap, current-root pointer or ID counter at a fixed
address. Reconstruct the tree during the normal mount scan.

Expose creation through standard MTP, including from the file manager.
Allow nesting, empty deletion and moving saved projects into user drawers.
Keep ordinary data uploads and recursive deletion out of the first release.
A folder-only demo without any way to put a project inside is insufficient.

## Why creation fails today

1. `tools/gfx1.py:drawer_table` emits a 256-byte `DRW1` suffix inside the
   executable's CRC-covered GFX1 volume. `app/fs_extent.h:fs_extent_mount`
   expects exactly four roots and 17 instrument drawers. `fs_parent` selects
   one of three defaults for journal files. There is no mutable parent.
   The table receives **zero writes** from regular saves and browsing.
   Rebuilding the firmware or patching that sector on each mkdir would
   defeat the wear and recovery requirements.
2. `app/mtp_store.h:mtp_init_extents` builds associations once at boot.
   `mtp_refresh` stages only the 64 file slots. `app/mtp_protocol.h:mtp_sync`
   and `mtp_notify` track subsequent changes only for those slots. Storage
   is read-only, the request buffer holds 32 command bytes, and creation,
   move and deletion are refused. Advertising writable storage alone would
   give clients a broken interface.
3. `app/g1.h` provides a read-only USB-MIDI snapshot. Companion can prepare
   a whole-image migration, not an ordinary filesystem mutation. A raw ZIP
   preserves bytes but the current logical verification compares file
   contents, not the directory graph.

## Measured baseline and alternatives

- Installed app: 442,744 B; 40,048 B reported free SRAM. With the SDK
  trailer, `floor4(0x71000 - 0x4120 - 1102) = 445072` B leaves **2,328 B**
  of linked-image headroom. The existing build guard allows `0x72`, which
  would lose another sector. Use `first <= 0x71` as the acceptance gate.
- 137 sectors × 14 record pages = 1,918 pages. Page 0 is a sector header,
  page 15 stays erased. The measured backup has 13 live DATA pages and
  one ROOT for `work.g1`. The 21 built-in drawers consume **no** journal
  pages. There are 64 file cache positions: 35 application roles and 29
  other identities, including tombstones. Do not spend one per drawer.
- 36 user drawers need four live pages with the proposed layout, allocated
  lazily. At 234 users the format needs 26 pages. This is live metadata,
  not the number of programs needed to create them. A durable single edit
  consumes one fresh 256-byte record page, even for an empty drawer. A
  sector header, GC copies and reclaim intent can add writes. Do not program
  a published page again to "fill" its unused bytes.

### Wear experiment

`tests/drawer_wear.c` runs the real `fs_alloc`, page writer, CRC, mount,
admission and GC on **RAM copies** of the installed one-work-file image.
Flash SHA-256 `22b4bd271efbcbb24f900e751429ca3286e86a1c5f1863cbc1b2948e51d459af`.
Reproduce from the firmware root:

```sh
cc -std=c99 -O2 tests/drawer_wear.c -o build/drawer-wear
unzip -p ../g1-companion/backups/drawers-20261222-174142/after.zip flash.bin |
  build/drawer-wear
```

Each row starts from the same image, 12,000 round-robin changes, remount
every 97 iterations, GC below 190 free pages. The largest file requires
`4×8+1+121+28 = 182` free pages at admission; 180 failed this test.
Counts include sector opening and GC. Erases are incremental, not lifetime.

| User drawers | Representation | Programs | Erases | Per-sector min–max | Extra live pages |
|---:|---|---:|---:|---:|---:|
| 21 | One publication per drawer | 13,713 | 792 | 0–7 | 21 |
| 21 | Nine per publication | 13,713 | 792 | 0–7 | 3 |
| 21 | Minimal 8-byte entries in one raw file | 27,559 | 1,715 | 0–13 | 2 |
| 36 | Nine per publication | 13,713 | 792 | 0–7 | 4 |
| 36 | 25-byte entries in one raw file | 69,113 | 4,485 | 11–35 | 5 |
| 36 | Same file, PackBits | 55,251 | 3,561 | 0–27 | 4 |
| 234 | Nine per publication | 13,713 | 792 | 0–7 | 26 |
| 234 | 25-byte entries in one raw file | 118,455 | 7,774 | 33–58 | 30 |
| 234 | Same file, PackBits | 78,913 | 5,138 | 33–38 | 19 |

**Interpretation:** packing saves live space versus one record per folder.
It does not reduce programs per separately acknowledged edit versus another
one-page scheme. The main write saving versus a hidden directory file is
avoiding DATA plus ROOT replacement. The 36-entry proxy used 78% fewer
erases than the compressed file. A hidden file is simpler to integrate
and reuses today's GC, but takes a dynamic identity, needs hiding and
collision rules, and rewrites changed 1,640-byte chunks. The compact
8-byte alternative omits both birth IDs and is not semantically equivalent.

The one-page rows use project ROOT clones pointing at already-live data,
one destination per group. They model publication cost and liveness, not
the proposed decoder or power-failure behavior. File rows rename sequential
synthetic entries under Projects, not arbitrary real workloads. No writes
reach hardware. These deterministic counts are not flash endurance ratings,
timing benchmarks or proof of the new GC implementation. Include mixed
autosave and single-hot-drawer traces in implementation tests.

## Proposed storage contract

### Names, placement and lifetime

- Keep the case-sensitive 8.2 encoding, **global low-60-bit name key** and
  existing flags. Parent is not part of lookup. Moving a file preserves
  its key and all preset references. Drawer names are extensionless, 1–8
  characters from the current alphabet. Reject rather than truncate or
  normalize. Under this contract two `Bass` drawers in different paths
  are still duplicates. Check file, drawer, reserved and retained file
  tombstone identities; reject sibling case-only ambiguities on creation
  for case-insensitive hosts. Preserve existing file names during import.
- A name is a lookup key, not a durable handle. Root is `(0,0)`. Factory
  drawers are `(1..21,0)` with permanent published IDs, independent of
  future preset ordering. User IDs `22..255` are slots, qualified by
  their nonzero 64-bit creation revision ("birth"). ID 255 is valid.
  Use wide loop counters. Create takes a new birth from the journal
  revision sequence; rename/move preserve it. Reuse an empty slot only
  after validating there are no live children. Never reuse a birth.
- Start with 36 user slots (22..57). Allocate lowest available, favor
  already-opened groups. Persist the supported range as a format capability.
  Reject an unsupported range on mount/migration, never hide excess slots.
  The byte ID's 234-user capacity is not a promise of available SRAM.
- Allow root, Projects and user drawers as creation parents. Protect the
  system, samples and sound subtrees. Restrict movable file objects to
  numbered projects initially; pin work, settings and factory to their
  defaults. Project slot numbers and the playback UI remain independent
  of browsing location. Reject nonempty deletion, self/descendant moves,
  missing/stale parents and depth greater than eight below root, including
  the moved subtree. Use bounded iterative ancestry checks.

**Why not put the parent into the name word?** `48+5+8+3` does fit eight
characters, 32 types, a drawer and three private bits, but changes existing
keys, extension coverage and flags. Including the drawer in the key breaks
references on moves; masking it out changes the 60-bit identity contract.
There is already unused ROOT space. A type table can later specify mandatory
properties and defaults; private state belongs to the individual file.
Do not infer compression by size for existing journal fragments: `fs_encode`
can emit PackBits of equal or greater length. Such a change needs its own
version and raw fallback, independent of introducing drawers.

### One publication per operation

Proposed new G1PG kind 5 (`FS_DIR_BUCKET`, distinct from `FS_DRAWERS`):
keep the 24-byte little-endian page header, version 1, revision at 8,
ordinal at 16 = bucket number, key at 18 = `FFFF`, CRC at 20 over the
whole page with the CRC field zeroed as in `fs_crc`. Payload length 225.
Nine slots from offset 24; seven trailing bytes `FF`. Each slot:

| Offset | Bytes | Meaning |
|---:|---:|---|
| 0 | 8 | Canonical extensionless name; high 16 bits zero |
| 8 | 8 | Birth, nonzero and ≤ this page revision |
| 16 | 1 | Parent ID |
| 17 | 8 | Parent birth, zero only for root or factory |

All-`FF` slot means absent. Use byte readers, not unaligned struct loads.
Bucket `(id-22)/9`, slot `(id-22)%9`; 26 groups cover 234 IDs exactly.
Validate canonical padding, IDs, revisions and unique births. For each edit
copy the latest logical group, change one slot, append to any eligible
page, verify, then publish. Deleting the last entry still writes and retains
an empty group; otherwise a previous version could resurrect. No fixed
physical addresses. Coalesce only changes covered by the same transaction;
never acknowledge volatile changes as durable.

For GFP1 ROOTs keep name at 40 and descriptors at 88. Use bytes 48..57:
`FF` throughout = inherited default; otherwise `01`, parent byte, LE64
parent birth. Reject other encodings. Validate even on 15-fragment ROOTs.
An explicit placement change republishes only the ROOT, reusing DATA.
Honor the **destination** on ordinary save, clone, slot overwrite, load
into work and metadata-only update. Recreated files start at their default.
DELETE has no active parent. Change both `fs_begin_name`/`fs_step` and
`fs_write_name`, `fs_work_fits`, `fs_publish_name` and equality fast paths.
Do not allow `mkdir+move` or recursive delete to masquerade as an atomic
single operation. A crash between separate operations may leave a valid
empty drawer.

### Mount, admission and collection

1. Validate GFX1 and the canonical DRW1 base, including parent selectors.
   Today the C reader checks structural validity while Companion compares
   exact bytes. Derive a common fixture and equivalent validation. Keep
   factory names and ID assignments stable or require explicit migration.
2. Resolve interrupted reclaim before indexing. Scan file publications and
   buckets independently, retaining the newest per key/group and folding
   revisions into `fs.high`. Ignore torn CRC-invalid appends under current
   NOR assumptions. Copies of the same logical record, revision and ordinal
   must be byte-identical. DATA ordinals in one fragment share a revision
   but contain different bytes. Do not
   retain transient `fs_view` pointers. Validate the complete graph after
   both scans so sector order cannot affect collision or parent checks.
   An invalid committed graph blocks writes and exposes a recovery error;
   never silently reset it. A CRC alone cannot distinguish later media
   decay from a torn write; retain external backups.
3. Extend `fs_mark`, `fs_index`, `fs_gc` and compaction to include latest
   group pages, even empty ones. When excluding a victim, compare all live
   roots **and** groups before committing RECLAIM. Preserve IDs and births
   on copies and keep the high-water mark across migrations. Do not use
   a mutable counter outside the journal. Refuse exhausted revisions.
4. Require `free >= 1 + 28 + 121` before a one-page user mutation and
   `live + newLive + 121 <= 10 × capacity` (1,370 here). `newLive` is one
   for a new group and zero for replacement. Count retained empty groups.
   Preserve existing stricter gates where applicable. Do not borrow the
   deletion exemption: an empty group still occupies a live page. Run GC
   only through existing quiet-erase permission; report busy or full rather
   than postponing releases, audio or autosave.

## From file manager to NOR

In an offline `libmtp` 1.1.22 probe using the `tests/mtp_client.c` fake
USB interface and a stub writable responder, `LIBMTP_Create_Folder` for
`Bass` sent a 20-byte `SendObjectInfo` command (storage `0x10001`, parent
zero), then a 78-byte data container split **64 + 14**. The filename was
entirely in the second packet. After a successful three-parameter reply it
immediately requested `GetObjectInfo` for the returned handle, without
`SendObject`. This characterizes one client, not the current firmware:
the new association must be queryable before replying.

1. `app/mtp_protocol.h`: advertise only implemented operations, writable
   storage with meaningful capacity and free-object counts, and protection
   per object. Handle `SendObjectInfo` (`100C` hex) for Association `3001`,
   GenericFolder `1`. Receive a bounded ObjectInfo data phase across USB
   packets, check declared length, transaction, storage, parent, UTF-16,
   zero payload and trailing fields. Test root conventions and reject
   contradictory parameters. Drain rejected phases or explicitly reset
   the transaction. No generic upload. Handle clients that send a matching
   empty `SendObject` follow-up without creating a second drawer.
2. Post one bounded Storage request containing the intended object,
   expected birth/revision and parent identity, not pointers into RX buffers.
   Serialize with GC, saves, backup, OTA and MTP reads. Recheck permissions,
   conflicts, ancestry, emptiness and capacity under the single writer.
   The validated page is the commit point. Before programming, cancellation
   can discard the request; after programming starts resolve it by readback
   or remount. USB reset invalidates the response, not a durable commit.
   Never release a posted mailbox before worker completion.
3. Publish one coherent RAM view after verification. Control never reads
   flash for parent resolution. Never index the immutable DRW1 arrays with
   a user ID. Return storage, parent and new handle in the successful
   three-parameter reply. After a lost reply, enumeration reveals the
   committed folder; retry cannot allocate a duplicate.
4. `DeleteObject` only for an explicitly selected empty user drawer.
   Reject wildcard, protected, nonempty and stale handles. `MoveObject`
   for allowed files and user drawers; rename drawers via a validated
   filename property. No file overwrite or generic property writes.
   Test client-specific temporary naming: a client that first creates
   `New Folder` cannot use the strict alphabet directly. Do not silently
   change the name. Verify `gio mkdir …/Bass` and GUI creation separately.
5. Keep session handles stable across unrelated group updates. On slot
   reuse allocate a fresh handle and a distinct persistent UID based on
   birth, not bucket revision. Notify additions parent-first and removals
   child-first, preserve pending events under backpressure, signal moves
   and renames with object-info changes. Revalidate session/epoch and
   pending reads. Only packet transport belongs in the interrupt.

**Resource gate:** 149 objects today → 185 with 36 users; all-handles
buffer 612 → 756 B. Current journal staging uses 64×20 = 1,280 of 1,640
bytes; another 36×20 does not fit. Use separate compact directory state,
publish changed records at a non-yielding boundary and reuse bounded
metadata scratch only after its previous phase retires. One packed user
image costs 900 B, four page indices 8 B, 64 journal parents 64 B;
additional handles, notifications, validation scratch, stacks and RX still
need measurement. Do not extrapolate 234 users from the ID width. Prototype
the complete linked path early; if it misses the sector gate, recover code
space or use a smaller creation limit. Do not silently shrink the journal.

## Compatibility, sequencing and release tests

| Order | Owner / paths | Required output and gate |
|---|---|---|
| 1 | Format and budget: `app/fs_extent.h`, `tools/gfx1.py`, `tools/build_freertos.py` | Freeze IDs, new versioned on-device capability and matching update magic distinct from `G1D4`. Prototype linked flash/RAM cost before enabling writes. |
| 2 | Storage: `app/g1fs.h`, `tests/g1fs.c` | Implement page codec, graph validation, ROOT placement and GC. No exposed mutator until fault tests pass. |
| 3 | Readers: `tools/check_library.c`, `tools/sounds.py`, Companion `src/gfp1.rs`, `fm1/updates.py` | Shared golden images, logical manifest, compaction, downgrade guards and packaged helper rebuild. |
| 4 | Runtime: `app/rtos/storage.h`, `app/work.h` | Bounded mailbox, arbitration, cancellation and coherent catalogue publication. |
| 5 | USB: `app/mtp*.h`, `tests/mtp*` | Folder mutations, stable handles, filtering, events and protection. Exercise real client transactions against simulated endpoints. |
| 6 | Integration and independent review | Check linked size, stack, power cuts, live data preservation and musical timing. Only then take fresh backup, replay migration, install and verify. |

The installed capability must be discoverable without the update envelope,
even with zero user drawers. Preserve assets and default parents on supported
legacy, `G1X4` and `G1D4` upgrades. Reject an incompatible downgrade or
unsupported graph before preparing a job. Compare canonical sorted records
`(drawer ID, birth, name, parent, parent birth)` and `(masked file name,
flags, placement, length, logical CRC, bytes)` plus retained group state
and revision floor before/after compaction and during readback. The current
`sounds.projects` comparison alone cannot establish this. Preserve the boot,
recovery and factory regions and the existing verified migration receipt.

Release evidence still required:

- **Existing recovery gap:** the `tests/g1fs.c` NOR model with a blank
  volume, cut on the first sector-header program and prefixes 0..28,
  returned `FS_IO` and blocked writes on remount for prefixes 1, 2 and 3.
  `fs_mount` requires all four magic bytes before quarantining an incomplete
  first-use header. The existing 64-byte sampling skips these cases. Resolve
  this before claiming automatic recovery at every byte: quarantine only
  proven interrupted allocations, never erase ambiguous foreign data. Test
  multiple interrupted allocations across successive boots as well.
- Test 0/1/9/10/36 users, full, fragmented and reused slots, ID 255 in
  format fixtures, depth, cycles, duplicate births, tombstones, maximum
  ROOT, metadata-only moves, repeated deletion/recreation, autosave and
  GC. Force power loss at every program/erase and partial prefix; require
  exactly the previous or new tree, never orphaned or resurrected children.
  Repeat the wear trace with actual bucket records, mixed saves and a
  single hot drawer; report total and worst-sector wear, not just averages.
- Run `G1_FORTH=1 sh tests/run_rtos.sh`, `sh tests/run_mtp.sh`,
  `python3 tests/mtp_extents.py "$out"` and `python3 tests/mtp_music.py`
  with their matching builds, plus Companion `cargo test --lib` and
  `python3 -m unittest tests.test_updates`. Extend tests for malformed and
  fragmented requests, reset, cancellation during commit, backpressure,
  permissions, overflow, reconnect, downgrade, replay and readback.
- Rebuild per [GFX1](GFX1.md), retain first sector `0x71` or earlier,
  measure peak SRAM delta (target ≤8 KiB), task stack margins and longest
  worker turn. Compare warmed alternating runs on identical data, eight
  voices, ≤8 ms ordinary input, zero starvation/overflow/loss, ≤5% median
  frame-time regression per preset. Verify ten-channel audio and MIDI
  during creation, browsing and autosave on hardware.
- With a new backup and verified recovery job, exercise `gio mkdir`, nested
  listing, project move, empty removal, remount and cold reboot. Check GUI
  creation, full readback and all original file bytes. On failure stop the
  rollout; recover from the compatible snapshot/job, never flatten a live
  tree or reflash simply to retry a busy readback.
