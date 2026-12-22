# Separating the kernel and installed files

Experimental work on `more-forth`. The reference is G1I4 `2cac210`,
Companion `e8441a9`, `--freertos --forth --release 0.2.0`, dynamic map 4,
G1_INIT, G1_EXTENTS, G1_MTP, adaptive XQ and `build/sounds-v2`. Keep the
original image, ELF and NOR replay outside the candidate build directory.
The first experiment changes placement, not UI behavior.

| Reference | Measurement |
|---|---:|
| Executable / marker / embedded GFX1 | 278704 / 8 / 166240 B |
| Linked SRAM | 435424 B |
| First GFP1 sector / usable sectors | 0x71 / 137 |
| PLUNK strict 2700 ms, 8 notes | 24 frames, 56191.2 µs mean draw |
| Longest scan / audio block | 5681 / 2411 µs |

Reference update SHA256:
`4e296088acbc34d98e6465446aa6f122ebe6f581f771434f7d38e8b179985af5`.
The 59-file volume has the same logical bytes on the PLUNK fixture and
the populated device (22 numbered projects, work and startup). Neither
fixture is a factory reset image.

## Boundaries

* The resident side supplies boot, recovery, storage integrity, hardware
  drivers, scheduling, VM services, real-time voice/timing and native
  drawing primitives. No file I/O or relocation in an audio callback.
* Launch order and application references belong to `startup.fs` and its
  programs. Retain the current verified program ABI and reject incompatible
  code. A missing dependency must not trigger installation of defaults.
* First separate the existing packed files from the SDK application. The
  loader publishes the SDK directory last. Keep mapped files pinned until
  restart; the storage write floor must exclude all mapped bytes.
* Then replace fixed drawer associations with one mutable catalogue. Keep
  the global 60-bit key independent of compact parent numbers. Transactions
  must publish a complete graph, without cycles, dangling references,
  name collisions or fallback to a factory tree. Rotate catalogue pages,
  retain sharing and protect active readers. A work autosave must not
  rewrite the catalogue of unrelated applications.
* Further cuts need measured costs: decoder tables and sample descriptors,
  instrument-specific native drawing helpers, application logic. Moving
  bytes out of the executable does not by itself reclaim flash. Check
  physical sectors, stack high water and real audio/render traces.

## Experimental G1K4 contract

`G1_KERNEL=1` requires `G1_INIT=1`. Keep the map-4 identity and loader.
The SDK `app.bin` consists of the executable and the exact final eight
bytes `G1KERN01` at `_g1_system`. For application length `n`, require
`ceil((0x4120+n+1102)/4096) < 0x50` so legacy dynamic readers fail closed.
At `align32(0x4120+n+1102)` place the independent `extents.g1fs` using
the standard SDK mapped representation at its actual flash address. Keep
the SDK trailer intact. Require a complete validated aligned GFX1 with
DRW1 ending at or below `0x93000`. Journal start is the rounded-up end of
that volume, in sectors `0x50..0x93`, not the SDK end. The plaintext and
write windows start only at the journal. Bounds precede dereferences.

The G1K4 template carries the seed inside the existing SDK-sized flash
payload, with renewed UFW checks and named-template digest; offline jobs
use `G1Q4` (not resumable by legacy installers) and carry the complete
1 MiB. For this first experiment allow only G1I4 or
G1K4 sources into G1K4. Preserve the decoded installed volume exactly,
including programs and native module, or reject incompatibility. Re-encode
at the destination address. Reject downgrade, implicit seed restoration
and replacement options that bypass the checks. Existing G1I4 paths
remain independent. Keep the candidate offline.

## Gates

Keep the reference build selectable. Run Companion snapshot planning,
loader replay with cut recovery and full logical comparisons before boot.
Use strict simulation for normal boot, edited startup, missing startup
and damaged dependencies. Compare alternating warmed runs of the same
workload, requiring ≤8 ms input, zero starvation and event loss, eight
voices, ≤5% median frame-time regression per preset, and ≤8 KiB net added
peak RAM. A single preset or linked SRAM alone cannot qualify deployment.
Keep experimental images offline until the interoperability, recovery,
performance and physical storage gates pass.

## Offline evidence

The split at `51593cb` moved the same 166240 bytes to `[0x48600,0x70f60)`.
The 278664-byte SDK application includes the marker. Only 48 executable
bytes were saved; alignment consumes ten of them. Linked SRAM is unchanged.
`tests/kernel_bench.py` alternated the reference against the split image
on the same PLUNK journal (one warmup and three measured pairs per preset).
The median of run-average draw times changed by −2.09% to +1.38% across
17 presets. Maximum scan gap was 5969 µs, maximum audio block 4285 µs.
All eight notes were held; no starvation, event overflow or LCD timeout
was detected. These are short strict emulator traces, not individual frame
distributions, sustained USB stress tests or peak stack measurements.

The subsequent interrupted-header fix (`e7ba038`, build `6F6952D2`)
retained the same boundaries and linked memory. Its PLUNK smoke run gave
25 frames, mean draw 56391.4 µs, scan 5859 µs and audio 2418 µs. Its
G1Q4 plans from two G1I4 backups preserved 2 and 24 journal files; NOR
replay took 2059 and 4184 operations respectively, with stale and corrupt
sources rejected and six interrupted installs resumed per job.

## Writable catalogue pilot (host only)

Run `python3 tests/catalogue_nor.py JOB/emulated.bin BUILD` with the
populated 24-file fixture and matching K4 build. The harness imports all
21 drawers, 59 extents and 24 journal files into one authoritative graph
on a disposable copy. It never writes the supplied image. The K4 device
still uses DRW1. Do not mount a pilot image on the device.

The 2873-byte image uses 13 independently shared 221-byte fragments plus
one GFP1 ROOT. A row is a packed name with flags, a byte parent (zero
for root) and a 64-bit reference. Zero denotes a drawer, bit 63 selects
a one-based mapped extent, otherwise the value is one plus the backing
name's low 60 bits. Backing names are independent of visible names and
never transient RAM slots. Serial publication checks the expected ROOT
revision. Deletion unlinks before retiring the backing file. Ordinary
renames write one DATA and one ROOT plus occasional sector headers.

On the populated fixture 12000 edits over 21 drawers took 27595 programs
and 1790 erases (0–28 per sector), leaving 1000 live pages. These are
measured GFP1 costs, not a guarantee of evenly distributed lifetime wear.
The host test keeps a second image as an oracle. Transactions compare
leaves as they stream past and retain only a 256-byte ROOT snapshot.
Before device use, reserve an internal metadata key
without reducing the 64-key budget, enforce backing revision and reader
leases across cleanup/reuse, and integrate mount, autosaves, MTP and both
Companion readers. The pinned payloads still require offline repacking.
