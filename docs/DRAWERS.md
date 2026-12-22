# G1FS: one writable catalogue for the entire instrument

**Design revision:** the stable birth identifiers and kernel binding manifest
below are superseded by [filename-based Forth startup](STARTUP.md). Retain
the wear, physical layout and crash-consistency analysis as alternatives,
not an approved disk format. Directory membership must be independent of
the 60-bit file key; applications own their references.

Design proposal, not an installed format. Baseline: firmware `93f8eb1`,
Companion `9826db5`, map 4. Supersedes the [fixed-tree overlay](DRAWERS-rejected-overlay.md).

**Factory is an installation source, not a filesystem permission.** Import
every drawer and file into the same mutable graph. There is no lower tree,
shadow lookup, protected factory name, or fallback that reappears after
deletion. The root is an implicit location, not a named object. Only the
kernel, boot/recovery machinery and physical calibration/factory sector
are outside this contract. The archived factory *file* is an ordinary file.

## What users can change

- Create, move, rename and remove drawers anywhere, including at the root.
  `Projects`, `Samples`, `System`, `Sounds` and all 17 instrument drawers
  have exactly the same operations as a newly created drawer. Move the
  contents out and delete any of them. Empty deletion by default; an
  explicit batch can reparent children and delete the parent atomically.
- Rename, move or replace a file without breaking the references to it.
  Delete optional instruments and their sources. A required service needs
  a compatible replacement or an explicit transition to recovery, not a
  particular filename, directory, or factory version.
- Rebuild the sound list, bind a different panel program, or replace a
  sample bank. Reading and editing bytes, publishing validated dependencies,
  and activating running code are separate operations. Audio never executes
  unverified uploads or follows changing pointers.
- A kernel update preserves the installed filesystem. Restoring defaults
  is an explicit package import, never a side effect of a missing path.

## Why an overlay fails

`tools/gfx1.py` writes the `DRW1` suffix. `app/fs_extent.h` maps its fixed
positions and reserves names. `app/fs_system_files.h` opens programs by
compiled names and CRC before journal mount. `core/sound_library.c` requires
the compiled preset order, matching stems, fixed banks and Moon. MTP
initializes these objects once. `fm1/updates.py` validates a fixed inventory
and replaces some programs from the incoming image. Simply adding a journal
of new folders leaves **all** those authorities in place.

Remove them. The distributor ships a kernel and a separate default package
with an initial tree, payloads, bindings, ABI requirements and provenance.
On the device there is exactly **one** authority: the last committed G1FS
catalogue. No `DRW1` in the new kernel. A factory reset requires the package.

## Metadata design (candidate GFP2)

Use the existing 4 KiB NOR geometry for journal sectors: header, 14 record
pages, erased last page. Keep page CRCs, verified appends, sector epochs,
wear counts and restartable reclaim. Use distinct on-flash format/version
markers, not a reinterpretation of GFP1 padding.

**One 32-byte row per object**, all fields little-endian:

| Bytes | Meaning |
|---|---|
| 0–7 | Packed 8.2 name and four flags. Low 60 bits remain the global lookup key. |
| 8–15 | Nonzero creation revision (birth), unique in this volume, never reused. |
| 16–23 | Parent birth; zero only for the implicit root. |
| 24–31 | Exact content descriptor revision; zero means drawer. |

This separates *what is looked up* from *what a reference follows*.
An explicit rename changes the name key; it does not change the birth.
Move changes only the parent. Deleting and recreating `moon.bc` produces a
new birth and cannot hijack an old reference. Preserve the existing
case-sensitive global name rule: duplicate complete names in different
drawers still conflict. Sibling-local naming would be a different lookup
contract. Drawer names have no extension or file flags. Empty files have
a nonzero zero-length descriptor. An unused row is all `FF`.

The earlier `48+5+8+3` idea need not spend a byte of the name on placement:
it would tie a move to identity and restrict extensions. A type registry
can still supply validation, defaults and execution requirements. Keep
actual codec/placement facts per file. Use raw or the single G1FS PackBits
codec. Preserve legacy flags explicitly when decoding GFP1.

**Copy-on-write metadata, no fixed root location:**

```
newest verified COMMIT anywhere in the journal-only scan domain
  ├─ 27 exact LE64 leaf revisions (zero if absent)
  │    └─ 7 rows per leaf → content descriptors → chunks or raw runs
  ├─ binding file descriptor revision (zero only in maintenance)
  └─ internal ownership manifest revision → sector map + provenance revisions
```

The 24-byte page header carries kind, format version, length, revision,
ordinal and CRC. A leaf has 224 payload bytes and eight erased spare bytes.
A commit uses all 232 bytes (`27×8 + 8 + 8`). Index leaves by position in
the commit, not by their physical address; never independently choose the
newest leaf. Manifest references can name multi-page objects with validated
length, ordinals and CRC. Physically relocate any record without changing
its revision. A single-page list of references bounds mount work and makes
a multi-file edit atomic without a transaction replay log.

The candidate supports 189 total objects shared dynamically by files and
drawers. The installed 81 plus a new binding file use 12 leaves plus one
commit, **not 21 drawer pages**. No object slots reserved by origin. 107
slots remain after import, subject to data space and resource gates. At
the old theoretical maximum of 149 plus the binding file there are 39 spare.
Return distinct object-limit, space,
and contiguous-run errors rather than discarding objects. Never reuse
an occupied position as a durable identity.

### Publication, wear and failure

1. Storage serializes writers. Check the expected graph revision, affected
   births and exact `(epoch, HEAD revision)` for every stream being read,
   restored or replaced. Recheck at publication; an intervening autosave
   invalidates a long-running edit even when the epoch did not change.
   Validate names, acyclic single-parent graph,
   ancestry and dependency closure, including all references to deleted
   objects. Compute the maximum temporary live set before writing.
2. Allocate unique revisions including births. Append and read back new
   content, descriptors, bindings and changed leaves. Reject a stale edit
   rather than overwriting a concurrent save.
3. Append one COMMIT last on a different free page, verify, then switch the
   RAM view. Before this point the old graph wins; after it the new graph
   wins. No whiteouts to reconstruct a lower layer. Lost acknowledgements
   are resolved by querying the committed generation. A no-op writes nothing.
4. A single rename/move/mkdir costs one leaf plus a commit, independent of
   subtree size. A batch costs one page per changed leaf plus one commit,
   plus changed data/manifests. Deleting the last row can clear the leaf
   pointer in the commit. Removing a distributed item also records an
   explicit package deletion, **not** an on-path fallback.
5. On mount, resolve interrupted reclaim, then select the highest valid
   commit. Resolve its **exact** dependency closure; never combine two
   generations. A CRC-valid commit with missing or malformed dependencies
   enters kernel recovery, not a silent fallback. Ignore torn appends;
   reject conflicting copies of the same kind/revision/ordinal. Preserve
   a monotonic revision floor through GC and offline migration, including
   orphaned records, stream heads and reclaim epochs. Advance a durable
   epoch before erasing the last witness. Refuse wraparound.
6. GC traces the committed graph, active/pending leases, open transactions
   and required recovery records. Copy live records outside the victim;
   re-resolve and compare the entire retained graph without the victim,
   then commit reclaim intent before erasing. Interrupted erase is resumed
   from that intent. Both COMMIT and leaf pages participate in rotation;
   neither a root pointer nor a free-space bitmap is patched in place.

**Autosave exception, not a second namespace.** A descriptor can name
a hot stream with a unique epoch and exact baseline revision. For work
content only, append changed DATA and a verified HEAD last, keyed by
`(birth, stream epoch)`. Mount folds in only the newest head for that
exact live stream; a move preserves it. A snapshot/clone captures exact
bytes, never a moving reference. Restore or replacement publishes a new
epoch and baseline atomically with the catalogue. Never combine a head
update with an independent namespace change in one logical operation.
This keeps ordinary saves off the catalogue path. Retain the 121-page
save bound only if a 15-fragment HEAD still fits one page; measure against
the simpler all-commit path before freezing the exception.

**Evidence limits:** the prior one-page estimate of 792 erases does **not**
apply to this design. A two-page GFP1 proxy (one short DATA, one ROOT)
on the same backup and 12,000 edits gave 27,559 programs and 1,715 erases
(0–13 per sector). It models append count, not the new graph's GC cost.
The [previous experiment](DRAWERS-rejected-overlay.md) describes the harness.
One page per drawer wastes space; one big directory file rewrites chunks;
independent per-drawer heads require extra machinery for atomic cross-file
edits. The bounded second page buys atomicity. Measure actual GFP2 wear.

## Physical payloads are not the directory

Ordinary files use movable verified chunks. Small files can share packed
payload pages via descriptors with explicit offsets and lengths. Large raw
audio banks require aligned contiguous runs, not an array of journal page
pointers. **Pinned means leased while in use, not immutable or installed
at a permanent address.** A replacement gets new storage; no in-place
rewrite, lookup, decompression or GC synchronization in the audio callback.

Candidate map 4 allocation, conditional on device qualification:

- Retain `[0,0x4000)`, `[0xe0000,0xe5000)` and `[0xff000,0x100000)`
  exclusions and the SDK trailer. Derive the journal floor from the checked
  kernel length with an explicit minimum `0x50` sector clamp in **all**
  readers. Do not rely on a GFX1 suffix. No map-5 assumption.
- Qualify `[0x97000,0xe0000)` for mixed journal/raw use. The BSP loader's
  record cleanup skips this range (`ldr_core.c:ldr_finish`); this alone
  does **not** prove the resident SPL or XIP mapping is safe. Verify last
  pages, cold boot, recovery, raw/XIP equality and cache behavior on actual
  hardware before allowing full-sector raw data. Never assume a last-page
  exception elsewhere or infer a stable pointer from `st_read`.
- The rest of the journal is the bootstrap domain. Place COMMITs, ownership
  manifests (including sector-map fragments) and bootstrap reclaim evidence
  **only** there, rotating across eligible sectors. Scan it first. Raw
  samples can contain convincing journal signatures: never scan a mixed
  sector before the committed map authorizes it. Do not permanently reserve
  the entire candidate raw window. Unclaimed sectors remain journal space.
- Serialize bootstrap GC and map transitions. Before erasing a bootstrap
  victim, copy and verify every live record outside it, including COMMIT,
  ownership chain and reclaim witnesses. Reconstruct the identical graph
  excluding that sector, then append a verified intent elsewhere in the
  bootstrap domain binding victim epoch, winning commit and map revision.
  No further commit or reclaim until the victim's replacement header is
  durable. Boot scans only the bootstrap domain for intents first. A pending
  intent excludes its victim; require the specified commit and map outside
  it before resuming. A newer verified sector epoch closes the intent.
  If a required witness is absent or ambiguous, enter recovery without
  scanning the mixed domain. Never try an older map to recover space.
- Evacuate live records using normal reclaim, verify, then commit a run
  reservation with the old graph still current. Only then program the raw
  run. Verify its length, guards, CRC, bounds and mapped bytes. The next
  commit publishes the new graph/map together and retires the previous
  run. Keep old pointers valid through leases. On release erase under
  durable intent, verify and reinitialize before returning sectors to
  journal use. Persist raw wear counts on ownership transitions. Unfinished
  reservations and retired runs are quarantined and recoverable after reset.
  Include bootstrap-only free space and evacuation cost in admission.
- If direct mapping cannot be proven, do not ship this allocator. Test a
  Companion-repacked, verified XIP payload region with **no** embedded
  directory as a transition. Such a target would require offline bank
  replacement and must not advertise live XIP writes.

### Capacity, not just executable size

From the installed `G1D4` backup: 442,744-byte image minus 166,240-byte
GFX1 = 276,504-byte executable proxy. A kernel of this size would round
to `0x48` before the `0x50` minimum. At `0x50`, 170 sectors are available
before payload allocation. The raw banks (83,276 and 25,696 bytes) consume
21 + 7 sectors separately, leaving 142 journal sectors or 1,988 record
pages. Replacement of the larger one temporarily needs another **21
contiguous sectors**. No guarantee that fragmentation permits it.

The other 57 files total 55,778 logical bytes. With raw 1,640-byte chunks,
232-byte payloads and one descriptor per file, the measured sizes cost
351 pages. Add 14 current work pages and 13 catalogue pages: at most
**1,610 free pages before** manifests, bank descriptors, stream state,
leases, fragmentation and reserves, versus 1,904 now. This simple layout
does **not** meet storage parity.

**Packed alternative to prototype first.** Pack the two guarded banks
back-to-back in 27 sectors and the other 55,488 stored bytes in 14 sectors
with four-byte alignment. Keep each file individually described and
replaceable. A small edit appends a new journal payload and changes its
descriptor; no write to a shared sector. Repack remaining live spans when
worthwhile, not on every edit. Reclaim a sector only when no live span
or lease overlaps it. A packed run is a storage optimization, never a
second namespace or a factory-only pool. New files use the same allocator.

| First sector | Max aligned kernel bytes | Journal sectors after 41 packed sectors | Extra pages vs today's 137 sectors |
|---|---:|---:|---:|
| `0x50` | 309,904 | 129 | −112 |
| `0x48` | 277,136 | 137 | 0 |
| `0x46` | 268,944 | 139 | 28 |
| `0x45` | 264,848 | 140 | 42 |

These are **targets**, not measurements of a linked kernel. Even `0x48`
does not pay for metadata. `0x45` allows 42 extra pages, 13 of which
go to leaves and COMMIT. Try packed descriptor pages (e.g. nine 24-byte
descriptors per page, each identified by a logical revision plus ordinal),
then budget the remainder for bindings, provenance, ownership, stream
state and recovery. No double-counting of kernel space saved by moving
code into extra payloads. Going below `0x50` needs a separately qualified
floor in firmware, loader, C/Python/Rust readers and migration tools;
it is not supported today. If this fails, revisit packing or kernel size
before committing the format. Report effective writable capacity and
replacement scratch, not just floor sector. Do not silently accept a
further reduction. Recalculate both the old
`10×sectors` live cap and `28+121` reserves for each transaction and
ownership transition, including power-cut and bootstrap space.

189 unpacked rows alone cost 6,048 B. Prototype a compact RAM index
(birth, leaf/slot, parent index, kind), bounded shared leaf cache and
on-demand name reads by Storage. Do not allocate a second full tree for
MTP. Publish coherent deltas on Control only after durable commit.

## Making firmware edits real

- Mount the journal **before** resolving application roles. The kernel
  provides recovery USB, mounting, VM, validated module loading, device
  services and real-time engine primitives. A binding manifest maps panel
  roles, programs, bank roles, project roles and preset order to births,
  not paths, stems or catalogue slots. Materialize this as a real editable
  manifest file, referenced by the commit; require its descriptor and
  commit reference to agree. A zero binding reference is allowed only in
  maintenance mode, including an intentionally empty tree. Keep package
  provenance and deletion records reachable from the internal ownership
  manifest even then. Binding edits need not rewrite that manifest; package
  edits replace its provenance reference while preserving the map, and
  allocation changes replace its map reference while preserving provenance.
  No synthetic MTP exports. Unbound defaults
  for new projects are configurable, including the root.
- Convert existing `.pr` references atomically on import. Preserve musical
  preset identities, algorithm meanings, knobs and ordering separately
  from filenames. Replace generated `G1_PRESETS`, hardcoded Moon presence,
  program-name tables and compiled exact-program CRC allowlists with
  typed references, versioned ABIs and validation. CRC checks integrity,
  not executable safety.
- Bind source to generated artifacts by source revision and builder ABI.
  A changed `.js`, `.fs` or `.c` alone is not rebuilt code. Companion
  compiles and verifies a coherent package; check bytecode control flow,
  stack and arena bounds, native word imports and module target/window.
  Unverified bytes remain editable data. Native activation requires the
  verified module installation path, not a flag or an MTP rename.
- Stage a complete generation while the current one plays. Validate and
  initialize before switch. Apply drawing changes at a safe frame boundary,
  and defer bank/code switches until voices, DMA and other consumers have
  released leases, or restart safely. Expose pending activation explicitly.
  Missing required roles enter recoverable maintenance or reject activation;
  never rebuild a factory directory behind the user's back.
- The current native UI and application policy still linked in C are not
  made editable by a new filesystem. Inventory and extract those parts into
  Forth programs or bounded modules separately. Check audible and visible
  behavior after editing, not just a successful file copy.

## File manager, migration and updates

All clients use the same Storage transaction API. MTP lists actual rows
with session handles tied to birth, correct parent associations, and
stable UIDs through rename/move. Support association creation, rename,
move and empty delete on **any** drawer; support staged file replacement.
Validate fragmented requests and names, refuse wildcard destructive
operations, recheck expected revision at commit, preserve pending events
and handle cancellation before/after durable publication. MTP temporary
filenames may exceed 8.2; report incompatibility, never silently shorten.
Verify both `gio` and graphical clients. A host's delete/create sequence
is not an atomic replace: use explicit versioned Companion transactions
for dependency bundles. Reads pin the exact version or signal a retry.

Companion imports legacy layouts once. Translate existing names, actual
parents, flags, preset references, numbered slots and settings. Assign
unique births even to all original drawers. Verify the full graph, role
bindings, provenance, revision floor, work state and every logical payload
with independent C/Python/Rust readers. Rebuild packaged helpers. Recognize
the new format from installed flash, not just the update envelope. Refuse
an older destination that would lose metadata. Preserve source-sector
checks, retry receipt and application-directory-last migration.

**Changing the scan floor is an offline migration, never a kernel overwrite.**
Resolve pending GC first. Freeze an independently verified full backup and
source geometry. Construct a complete destination image offline, relocating
all affected extents, bootstrap records and journal pages into their new
legal domains. Mount the destination using *only* its new floor and compare
the graph and bytes before creating a recovery job. Preserve the old image
and exact job off-device. Once any overlapping write begins, the old graph
cannot be assumed bootable: a durable receipt and retained staging loader
must force resumption of that job. Verify destination sectors, publish the
application directory last, then retire the receipt. Test cuts before and
after each step for both growing and shrinking kernels, especially when
the old COMMIT lies in the growth range. Block rollout until actual SPL
re-entry and independent restore have been demonstrated.

For a kernel-only update keep the graph intact; relocate payloads and
rebuild incompatible programs only with verified equivalence or explicit
resolution. For an optional package update merge **previous distribution,
installed graph, incoming distribution** by package ID and stable item ID
mapped to local births. Persist baseline fingerprints and intentional
deletions outside visible paths in the provenance manifest. Merge name,
parent, content and bindings independently. Preserve local changes and
deletions; flag conflicting edits, missing custom source, deleted parents,
collisions and ABI incompatibilities before writing. Never identify an
item by current path or grant privileges based on its origin.

## Design check and next gates

An in-memory exercise decoded the installed 21 parent entries, 59 extent
parents and work default from `backups/drawers-20261222-174142/after.zip`.
All 81 paths matched the physical MTP copy. With unique births, renaming
`Sounds` to `Voices`, creating `Live`, moving `MOON` there, renaming and
changing the content reference for `moon.bc`, moving the three panel
programs out of `System` and deleting `System` resolved the same bindings
to `Live/MOON/luna.bc` and `Live/policy.bc`. This tests **graph semantics
only**, not storage durability, executable behavior or device installation.

Before implementation approval:

1. Prototype the linked budget, role loader, SRAM index, packed payload
   costs and XIP safety. Resolve storage parity and demonstrate contiguous
   replacement scratch. Freeze versioned formats and cross-reader fixtures.
2. Model mount, commit, hot stream, GC and raw transitions. Test every
   program/erase cut including prefixes 1–3 of the first header (a known
   GFP1 gap), repeated resets, stale references and byte-identical copies.
   Prove old-or-new graph, no resurrection and no raw-as-journal scan.
3. Exercise migration and upgrades with completely renamed factory paths,
   removed default presets, changed source, conflicting dependencies and
   a new tree with **none of the original drawer names**. Verify an empty
   tree remains empty in recovery. Reject stale, partial or lossy jobs.
4. Only after independent review: validate MTP edits, package activation,
   cold boot, full readback, concurrent eight voices, MIDI and ten-channel
   audio. Require ≤8 ms ordinary input, zero starvation/overflow/loss,
   ≤5% median frame-time regression per preset and target ≤8 KiB net added
   peak SRAM. No device change is part of this design revision.
