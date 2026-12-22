# G1 resident kernel — execution ledger

Scope: `more-forth` 9d5952a, Companion 9db1349. No redesign of the UI or
changes to the original Companion. Reference device I4 2cac210, offline
bridge K4 `build/kernel-ref-9d5952a` (update SHA256 9deaa6d02e0795ed4893d79b720acb2a0311971fcbdb0e0be6e7cd7eb7789f11).
The fresh verified 1 MiB `device.zip` in that directory has flash SHA256
c2daf93248d0358afca46ee767891bffd6f09b7efc76d05ee6585ba7e9c88c92:
24 journal files, 816 pages free. Work has slot 21's sequence but tempo
110 instead of 94 and sound identity. Keep work bootable and share data;
never flash an old fixture. PLUNK reference is `build/init4-job` plus
`build/kernel-ref-2cac210`. K4: 435424 linked SRAM, 160 bytes flash margin.
Budget: two challenge/repair rounds per gate, one nested level, no unqualified
device writes. Keep tested baselines intact; fail closed at any failed gate.

## Installed C4 contract

* Opt-in `G1_CATALOGUE=1` requires K4 build flags. Map 4 `G1C4`, exact
  terminal marker `G1CAT001`, same SDK offsets/CRC/trailer and align32 as
  K4. Offline job `G1Q4`. Require SDK first <0x50, journal 0x50..0x93,
  release <=0x71. Never change SPL, factory, loader or receipt protocol.
* GFX2 has the GFX1 20-byte header and sorted 24-byte extent records, no
  DRW1. Names in the extent table are backing keys, not directory entries.
  Maximum 64. File offsets packed in order, 4-aligned, zero padding.
  `mixed.sm`, `drums.sm`, `buttons.bc`, `transprt.bc`, `policy.bc` and
  any directly bound code/data are raw. No XIP relocation while running.
* GFP2 uses the GFP1 geometry and page format with sector signature
  `G1FSGFP2` and CRC seed `0x32504647` for **all** pages. No mixed profiles.
  One general LZSS format or raw across both storage classes: LSB-first
  groups of eight tokens; 0 literal, 1 LE16 ((length-3)<<12 | (distance-1)),
  lengths 3..18, distances 1..2048, overlaps allowed, zero unused flag
  bits. Exact input and output consumption. Restart per extent or journal
  fragment (1640 bytes). Journal encoder bounded; raw catalogue. Dedicated
  2048-byte rolling MTP history, reset on offset zero, not Storage scratch.
* `catlog.g2` is an internal uncompressed ROOT in a dedicated extra slot
  (64), not counted against 64 user keys or published by MTP. Reject
  collisions on import. Exactly 13 distinct 221-byte fragments, each one
  DATA page. See `tests/catalogue_graph.h` for 169 rows and reference ABI.
  Rows 1..41 reserved for drawers, 42..169 files, blanks allowed anywhere.
  Parent zero is implicit root; otherwise 1..41. References for mapped
  backing = bit63 | one-based sorted index; journal = backing low60 + 1.
  Include mandatory bindings for all 35 role keys (work, 32 slots, settings,
  factory). Only these may have absent payloads, and only work must be live.
  Absent bindings are not files. Flags must match live payloads. Normalize
  backing slots 0..32 and 34 to compressed (also when absent), 33 to raw;
  no other flags on these slots. Thus clone, delete, recreate and autosave
  never invalidate the role rows. Validate
  bijection, no duplicates, orphans or cycles; catalogue name reserved.
* Bootstrap extent integrity, mount journal, validate complete graph, then
  resolve **visible** startup.fs and all dependencies. No backing-name
  fallback. MTP handles 0..63 journal, 64..127 mapped, 128..168 drawer
  internally, translated to protocol handles as before. Empty handles hidden.
  Autosave and numbered operations change only GFP2 ROOTs; catalogue and
  mapped content leased for the boot. Companion edits by verified offline
  repack, remaps sorted references, publishes directory last. No synthetic
  files, factory overlay, fixed metadata sectors or in-place replacement.
* Preserve I4/K4 logical files on explicit first import. C4 updates preserve
  compatible installed content and topology. Reject implicit replacements,
  malformed data, downgrade and insufficient GC/save reserve. Batch changes
  to names and referring files together. Never execute arbitrary uploaded
  native code; enforce ABI and verified code before dispatch.

### B interfaces (freeze before parallel edits)

`G1_CATALOGUE` is defined in staged app.h and core/system_files.h. Storage
defines `FS_KEYS=65`, `FS_CAT_KEY=64`, `FS_CAT_NAME=UINT64_C(0xdc70001cf314043)`,
and `fs_pack`/`fs_unpack` with existing signatures. `fs_lz.h` exports
`typedef ... FsLz;` (zero initializable, includes 2048-byte ring) and
`static int fs_lz_next(FsLz *state, const uint8_t *src, unsigned bytes,
unsigned size, uint8_t *out, unsigned capacity)` returning produced length
or -1. Caller supplies same complete input and total output size on each
call. Reject trailing bytes, bad padding etc on final output. Namespace
owns one shared boot/MTP instance and resets at file start.

Packer exports `tools/catalogue.py` functions `compress(data: bytes)->bytes`,
`decompress(data: bytes, size: int)->bytes`, `pack(files)->bytes` taking
the same dict as gfx1.pack. Companion uses these via existing G1 tools
path. Storage exposes `sounds.read_records(flash, first, mode='files',
*, catalogue=False)` using a distinct C4 preflight reader compiled with
`-DG1_CATALOGUE=1` and including the raw internal ROOT in files mode.
CAT2 metadata creation and validation in Companion Python owned by Python
worker. Keep CRC-protected DATA and ROOT layouts, named ROOTs only.
Namespace owns graph promotion, `fs_pinned`, `fs_parent`, boot after
`fs_mount`, and `mtp_catalog` index translation; `fs_lookup` remains
physical. Check `FS_CAT_KEY` before general lookup (holes in sparse cache).
`tests/c4_vectors.py` fixes independent wire examples. B1 storage and
packer first, B2 namespace and Python can code against these contracts but
run cross-owner tests only after B1 lands. Rust independent throughout.

## Dependency order and exclusive scopes

All commands from firmware root unless `cd ../g1-companion` is specified.
Build B = `G1_CATALOGUE=1 G1_KERNEL=1 G1_INIT=1 G1_EXTENTS=1 G1_MTP=1 G1_DYNAMIC=1 G1_SOUNDS=build/sounds-v2 ./build.sh --freertos --forth --release 0.2.0`
with JIELI_TOOLCHAIN and AC79_SDK in `/home/salva/g/ml/tmp/g1-mm7I4yrQ/`
(`jieli-linux-toolchains-20260730.1`, `sdk`). Set `G1_MTP_MEASURE=1` only
to diagnose oversized builds. `C=build/freertos-forth-sounds-dynamic-mtp-gfx1-init-kernel-catalogue/app/build`.

1. **A, coordinator**: freeze evidence above. Challenge contracts and plan
   independently before edits. Reconcile findings here. If disputed replay
   `python3 tests/catalogue_nor.py build/kernel-hdr-encore/emulated.bin build/kernel-ref-9d5952a`.
2. **B, parallel after A**. Storage owner `app/g1fs.h`, `app/fs_lz.h`,
   `tools/check_library.c`, `tools/sounds.py`, `tests/gfp2.c`: GFP2 and 65th
   key. Check `cc -O2 tests/gfp2.c -o build/gfp2 && build/gfp2`.
   Namespace owner `app/fs_extent.h`, `app/catalogue.h`, `app/fs_system_files.h`,
   `app/mtp*.h`, `tests/catalogue_mount.c`: C4 mount and enumeration. Check
   `cc -O2 tests/catalogue_mount.c -o build/catmount && build/catmount`.
   Packer owner `tools/gfx1.py`, `tools/catalogue.py`, `tools/kernel_seed.py`,
   `tools/build_freertos.py`: new staged profile, compare decoded inputs
   and image after B. Rust owner `src/gfp1.rs` only: independent reader and
   mutations, `cargo test --locked --lib` in Companion. Python owner Companion
   `fm1/updates.py`, `fm1/catalogue.py`, `tests/test_catalogue.py`: importer,
   editor, preflight and verification. `python3 -m unittest discover -s tests`.
   All legacy paths must remain selectable. Rollback by disabling C4.
3. **C, coordinator**: integrate B, build B. Own `tests/startup_boot.py`,
   `tests/c4_replay.py`, `tests/kernel_bench.py`, `tests/c4_nor.c` and
   `tests/c4_stress.py`. Recognize both terminal tags, check decoded
   GFX2 independently of template, locate startup by catalogue reference.
   `python3 tests/c4_replay.py "$C" NEW_DIR` must use absolute paths:
   `build/kernel-ref-9d5952a/device.zip` and
   `../g1-companion/backups/init-20261222-221420/after.zip` (verified
   identical to `build/init4-job/emulated.bin`). Plan each into a new JOB via
   `./g1-companion plan UPDATE BACKUP JOB` in Companion, then
   `python3 tests/migrate_loader.py JOB`.
   Wrap emulated.bin in a distinctly named simulated snapshot with matching
   hashes, run `./g1-companion verify JOB JOB/simulated.zip` and
   `target/release/g1-core songs list JOB/simulated.zip`. Swap cozy/plunk
   and remove optional callbacks via `--startup`; mutate visible dependency
   or remove startup ROOT on a test copy only. Compare complete graphs and data,
   then `python3 tests/startup_boot.py JOB "$C" OUT`;
   test corruption, stale/partial install,
   interrupted GC and same-name reuse. On failure discard candidate, retain
   before.zip, correct responsible layer before D.
4. **D, exclusive scopes in D1/D2 below**: move host browser into bounded device VM, load
   filename-selected verified program. Coordinator integrates staged build
   and startup vocabulary (`app/startup.h`, packer, Companion). Check
   `sh tests/run_control.sh`, B, C normal/edited/missing dependency, browser
   persistence. Preserve C4 storage-only fixture for rollback.
5. **E after D**: application owner `core/ui.c`, `core/h1.c`, `core/forth/`,
   `app/rtos/control.h`: migrate routing, gesture/hold, editor, selection,
   save/retry and presentation decisions without changing behavior. Native
   owner `core/inst_*.c`, `core/smp*`, `tools/samples/`, new module packer:
   extract verified static descriptors and measured application-specific
   helpers. Coordinator owns shared ABI/registration, filename graph and
   tool integration. Generic ISR, clock, note lifetime, synthesis, transport,
   hot graphics and recovery stay resident. Require independently replaceable
   Forth policy, page and instrument. `sh tests/run_rtos.sh`, `sh tests/run_mtp.sh`,
   `python3 tests/artbench.py --runs 1` for the audio/visual differential,
   B/C and separate rollback per batch. Do not trade guards for flash.
6. **F, coordinator + fresh reviewer**: compare identical audio, RNG, cues,
   projects and display first. `python3 tests/kernel_bench.py build/init4-job build/kernel-ref-2cac210 JOB "$C" OUT`
   (warmup + 3 alternating measured pairs), `python3 tools/forth_ram.py "$C/g1.elf"`,
   `python3 tests/mtp_music.py` after host build, plus
   `python3 tests/c4_stress.py "$C" JOB` compiling C4 NOR/MTP tests against
   actual payloads and recording stack watermarks from strict RAM dumps.
   `python3 tests/artbench.py --runs 1` also against frozen reference source
   (`git archive 9d5952a core tests` in isolated build directory); compare
   original raw audio/cues and frame bytes where exactness is required.
   Use C4-specific 12000-edit NOR and power
   cuts. Require all 17 presets ≤5% median frame regression, ≤8 ms input,
   no starvation/event loss, eight FP32 voices, unchanged ADPCM, ten-channel
   USB, ≤8192 B added peak incl stack and ≥137 sectors. Independently audit
   fixes and repeat affected gates. Only then qualify an installable profile
   (`G1R4`, never relabel Q4; separate explicit build digest allowlist
   in Companion, plan anew from fresh dump, replay and recheck all source
   sector CRCs). Verify readback, recovery, music and MTP. Before write,
   failure leaves I4. During interrupted write resume only same validated
   job with matching receipt and migration loader. After reboot retry only
   dump and verify, never reflash on read error.
7. **G after firmware qualification — OS architecture review**. Freeze
   qualified firmware, maps and traces. Two independent non-authors inspect
   ownership, layering, calls crossing task/ISR/VM boundaries, lifecycle,
   unnecessary abstractions and obsolete features. Compare simplified
   designs and challenge the deletion list against every supported profile
   (including recovery, tools and Companion). Use `readelf -sW "$C/g1.elf"`,
   `git grep`, build dependency graphs and measured execution, not symbol
   absence in one build. Publish the evidence and independent review;
   never classify an active capability as dead solely because it is optional.
   Include every Forth execution site, compiler, vocabulary and binding
   generator. Evaluate **one Forth VM embedded in the resident OS** as a
   candidate, not a requirement. Compare it with host-linked programs and
   small specialized execution paths. Libraries, VM count and placement
   are design choices. Prefer fewer concepts and ownership boundaries
   where measurements and failure isolation justify them. Record why
   the rejected designs lose, including the cost of doing nothing.
   See `FORTH_APPLICATION.md` for the working design and acceptance tests.
8. **H after G — plan only**. Build a separate prioritized implementation
   plan from actual OS findings, with architecture alternatives, counterexamples,
   batch dependencies, exclusive scopes, removal prerequisites, checks,
   measured thresholds and rollback. Have a fresh reviewer walk it from
   the frozen qualified build; revise and re-review. Stop this later OS
   improvement phase at the reviewed plan, not speculative deletions.

## D gate: restricted Control execution

The host adapter shares ArtForth dispatch with trusted graphics; graphics
opcodes include native pointer operations. Do not expose those to writable
Control. Both independent comparisons favored a closed byte-threaded Forth
ABI with no address words over guarding every hot graphics dispatch.

Opt-in `G1_CONTROL=1` requires C4 and adds `-control` to the build. Retain
the storage-only C4 baseline. Use a mandatory `"projects.bc" control`
binding before `engine` in an explicitly selected startup file. The
`projects.fs` source is editable on the host; install the compiled binary
as an actual raw mapped file. Never run source and binary out of sync.
Preserve the rest of the startup source. The raw `.bc` contents must be
checked by the kernel without relying on Companion, independent of CRC.

* `CTL1`, bytes definition count (1..64), string count (0..32), dispatch
  and finish IDs (distinct, zero based, empty effects). Definitions in
  source order: `<HHB` input/output type vectors, body length (0..255),
  body. Type vectors push by `(v<<3)|type`, u=1, flag=2, ms=3, ticket=4,
  text=5; maximum five for signatures, eight live. Then 17-byte
  NUL-terminated, zero-padded printable ASCII strings. Total <=4096 bytes.
  Tokens 0..63 native IDs in `app/control_spec.py` WORDS order, 64..85:
  `dup drop swap over + - < > u> = <> 0= and or xor elapsed true false
  literal32 if else then`. LE32 operand for literal32, one unsigned byte
  skip from after operand to after matching ELSE operand or THEN for IF;
  ELSE skips to after THEN. 96..127 text ID, 128..191 earlier definition,
  192..255 unsigned literal 0..63. Implicit return at end. No recursion.
  Arithmetic wraps. Max nesting eight, max call depth eight including entry.
  Charge one per executed opcode and implicit return (including entries);
  worst-case per turn <=512 incl 10 resident actions. Reject unknown or
  malformed operands, unreachable invalid definitions, type mismatch,
  invalid joins, bounds, trailing bytes, native arity/ID mismatches.
  Canonical signatures only (bits 15+, interior zeros, tags 6/7 invalid).
  Verifier live type stack `uint32_t`; verify every definition in order,
  both arms including dead code, exact instruction-boundary skips to
  matching delimiters and identical ordered joins. Include caller-retained
  cells in callee peak, charge call + callee incl implicit return, use
  maximum arm cost and reject overflows before addition. One dispatch and
  one finish plus ten actions per turn. Fixed native order/effects and
  operand semantics per `app/control_spec.py` and
  `tools/control_forth.py:instruction` at 9d5952a; changes require ABI bump.
  In particular literals u, true/false flag 1/0, `0=` u|flag -> flag,
  equality same types -> flag, signed `< >`, unsigned `u>`, `elapsed`
  ms ms -> u via wrapping subtraction. Bitwise operands match (u or
  flag); stack shuffles polymorphic.
* D1 compiler agent `tools/control_forth.py`, `tests/ctl_compile.py`,
  reuses typed frontend; exports `compile_device(source: str)->bytes`,
  `device_header()->str` generating `control_abi.h` (CW, CF, CA enums
  same as host, `static const uint16_t ctl_types[][2]` signatures and
  control_scan/resume arrays, CONTROL_ROOT_CELLS=3, CONTROL_CHILD_CELLS=4).
  Check `python3 tests/ctl_compile.py` and legacy `tests/control_compile.py`.
* D1 VM agent `app/ctl.h`, `tests/ctl.c`, `tests/ctl_vm.py`: include after generated ABI
  and artcell.h. `static int ctl_bind(const uint8_t *p,unsigned n)` returns
  1 after verification, otherwise 0 and unbound. `static const char
  *ctl_text(unsigned id)` NULL for invalid. `static int ctl_run(unsigned
  finish,ArtNative native,unsigned *fuel,const unsigned *fault)` returns
  1 for clean completion. XIP lease, fixed data/return stack; verifier
  workspace <=1640 B borrowed from `fs.raw` during boot. Test malformed
  images (including limit/one-over), compiler differential, stale bindings
  and callbacks via `python3 tests/ctl_vm.py` with sanitizers. Check faults
  immediately after every callback, fail closed before fuel underflows.
  `ctl_bind(NULL,0)` and all failures clear prior state. No release of
  XIP lease during the boot, even during MTP reads. Mapped bytes remain
  immutable throughout that lease. Unbind before remount. Only VM owns
  stack depth; check callback input depth and projected output depth
  against the native effect before continuing. Test invalid callback
  stacks and attempted mutation during lease.
* D1 Control owner `app/control.h`, `app/app.c`, `app/work.h`,
  `app/rtos/storage.h`, `core/h1.h`, `core/synth.c`: use `G1_CONTROL`
  device feature alongside host adapter. Init after START_PROJECT; MTP
  both scan paths, no extra render or yield; tiny arena, ticket/drain,
  native confirmation authorization and fault shutdown. `sh tests/run_control.sh`.
  Coordinator provides includes in fs_system_files.h after fs.raw definition.
* D2 coordinator owns startup, build, Companion and verified raw binding.
  Compile edited source offline and admit by name; generated ABI only in
  kernel. Test with `python3 tests/c4_replay.py "$C" NEW_DIR` including
  edited, missing and corrupt bindings; exercise physical chord with strict
  simulator. Source is a single immutable host input snapshot, compiled
  directly to CTL1, no separately uploaded binary accepted as a source
  replacement. No second stored source that can become stale. Boot verifies
  the installed executable even after independent edits. D1 edits only
  disjoint paths, coordinator requires B and successful C before D2. D is simulator-only;
  no device writes. Revert to storage-only build if >0x71 or earlier gate fails.

## Evidence, 2026-12-23 (offline)

* `build/c4-ref-b21d054`, `build/c4-run01`: 279688-byte executable,
  156748-byte GFX2, first writable sector 0x6f, 440112 bytes linked SRAM
  (+4688). Migration of the fresh I4 snapshot retained 83 files and 21
  drawers, 23 byte-identical projects including work. 14 shared fragment
  references. Free pages before reserves: 816 → 1316. Reinstall and both
  PLUNK variants replayed, six interruptions per job; no device writes.
* `python3 tests/c4_stress.py build/c4-ref-b21d054 build/c4-run01/device`
  checked 104 MTP objects before and after GC, 9252 save and 771 GC cut
  points, 256 alternating high-entropy/compressible saves crossing chunk
  boundaries, then 12000 clone/delete operations (926 erases; peak 20).
  Full journal survivors compared including tombstones. Host NOR evidence,
  not hardware wear or concurrent audio qualification.
* Review fixes `0f429e5` and Companion `ba379f5`: verify visible Moon
  dependencies before activation, reject executable startup and empty
  journal files, check project contents and cleared migration sectors.
* `tests/frame_probe.py` rebuilds a private stage with a 128-entry LCD
  completion ring. For matching instrumented jobs `kernel_bench.py` gates
  on pooled frame intervals after 1400 ms (three measured runs); otherwise
  its draw summary is only a diagnostic. Probe SRAM is not release SRAM.
  `G1_CONTROL=1` is the build option; use `G1_CTL_VM` in C to avoid
  colliding with scheduler task `G1_CONTROL`.

## E candidate batches (gate 3/4)

Use the existing checked handwritten `policy.fs` path. Extend the shared
SELECT decision to visible readings and absolute edits: preserve layer
priority only for relative input, fired EDIT only for the readout, held
EDIT for writes. Keep bounds, side effects and validation in adapters.
E1 reuses `policy_select` unchanged. No changed program assets in E1.
Then evaluate extraction of REC, SAVE and EDIT where it reduces branching
without polling the VM every idle scan. Keep PLAY native (deferred tap
`<600`, visibility `>250`). Preserve unsigned time wrap, strict `>` for
hold thresholds and multiple transitions in one late scan. Keep native delivery
of previously accepted releases, storage authorization and note lifetime.
No new parser, VM, build profile or UI changes. Generated policy still
uses the native build ABI: do not advertise arbitrary policy replacement.

* E1 and E2 sequential, application owner `core/ui.c`, `core/forth/policy.fs`,
  generated `core/forth/policy.h` and `.inc`, `tests/panel_forth.c` and
  `tests/panel.py`; one reversible commit per measured batch. Check
  `python3 tests/panel.py`, `python3 tests/kernel_diff.py` against
  `9d5952a`, `sh tests/run_control.sh`, targeted boundary traces with
  simultaneous edges, cancelled releases, hold just below/equal/above
  each threshold and tick wrap. Verify both C fallback and Forth.
* Coordinator reruns B/C/D replay against a **matching** generated policy
  and seed. Never silently replace installed code or authorize a different
  native ABI by just ignoring CRC differences. Require explicit migration
  for changed stock assets or roll back the batch. Compare linked and
  mapped deltas, written end incl CTL1 <=0x71000, then F.
* E2 prerequisite for any changed policy: separate Companion
  `--upgrade-policy` opt-in, compare the **visible binding selected at
  startup** against the exact frozen stock `policy.bc` bytes before
  transforming even renamed files. Validate all other assets normally,
  require a known target policy/ABI pair, replace only the matched payload,
  never accept unknown/custom mismatches. Revalidate complete graph and
  target dependencies. Test opt-out rejection, stock upgrade from both
  backups and C4, renamed binding, edited startup, unrelated asset,
  CTL1 coexistence, same-version reinstall and downgrade rejection.
  Plan → assert Q4 → loader → hashed simulated snapshot → verify → Rust
  songs and complete graph (only expected policy change) → strict startup.
  Actual mapped end `0x4000 + kernel_offset(app) + len(volume)` includes
  installed CTL1; preserve SPL, factory and cleared staging sectors.
  Reject E2 before introducing this machinery if measurement shows no
  simplification or net benefit.
* Alternative raw font/zone relocation: font use in recovery, ABI and
  admission costs must be proven first. Moving the 7544-byte font or
  5696-byte hot decoder table without compression saves no total flash.
  Avoid changing the audio hot path for an accounting-only reduction.
  Record rejected experiments. G/H evaluate more extensive changes after
  qualification.
