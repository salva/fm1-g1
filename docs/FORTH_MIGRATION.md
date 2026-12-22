# Building the Forth application: experiments and release gates

Companion to the [target architecture](FORTH_APPLICATION.md). This is a
plan, **not** a claim that the proposed runtime exists. Baseline numbers
below are observations. Limits are design decisions. Only measurements
of a complete candidate can establish feasibility.

## What the present machine can afford

Reference `05f210f`, `--freertos --forth --release 0.2.0`, `G1_DYNAMIC=1`,
17-sound fixture (16 stock engines plus MOON), XQ, two cores. Freeze the
fixture, build flags, SDK, compiler, emulator and input traces by digest
before comparing revisions. Don't use the USB identity to identify a build.

| Linked device data | Bytes | Interpretation |
|---|---:|---|
| Executable | 279,900 | includes the current application, bindings and VM |
| SYS2 | 1,524 | 660 directory + shared table, 411 transport, 141 buttons, 312 policy |
| SND2 | 146,233 | plus 3 bytes final alignment |
| Total image | 427,660 | app starts at `0x4120`; SDK trailer adds 1,102 |
| SRAM used / free | 428,040 / 47,096 | 475,136 total; keep at least 8,192 spare |
| Panel bytecode in SRAM | 1,165 | 521 + 197 + 447, excluding tags and alignment |
| Work capture / live LOOP / engine state | 22,600 / 16,396 / 3,344 | different owners; cannot alias |
| Art storage / VM leaf frame / raw NOR fallback | 11,560 / 1,196 / 5,128 | cannot lend to Control during a suspended render |

`align4(image) + 0x4120 + 1102 = 0x6CBFA`. Just **1,030 bytes**
remain before the next 4 KiB boundary (1,028 usable in aligned growth).
At `first=0x6D` the writable map has 141 sectors, 564 KiB raw. Each extra
sector consumed loses 14 record pages and reduces the live-page admission
limit by ten. To **gain** a sector the aligned image must shrink by at
least 3,068 bytes. Neither moving recovery nor using factory is a budget.

The last policy conversion grew the linked image by 724 bytes and SRAM
by 432. The interpreter `execute` is 1,292 bytes; `policy_eval` is 62.
Nine ELF symbols (`input`, `work_service`, `holds`, `h1_key`, `h1_encoder`,
`h1_control`, `h1_master`, `h1_button`, `h1_midi`) total **5,154 bytes**.
`ui_frame` is 7,110 bytes including inlined work. These are investigation
targets, **not savings**. They include native mechanisms we still need;
the compiler can move or inline them. Compare final linked images, including
retained constants, stubs, generated tables, alignment and changes in
compressed stock art. Don't extrapolate a compression ratio from `policy`.

### First resource envelope

* **Flash:** release gate `first <= 0x6D` at equal content. Target net
  shrinkage, not merely fitting in the padding. During a slice report
  `new VM + services + manifest + packed code + changed assets − removed C`
  and show the actual image delta. Host-only experiments can exceed the
  gate. Do not recover space by dropping sounds or reducing sample quality.
* **SRAM:** first target **≤8 KiB net added at peak**, leaving ≥38,904 B
  free in the same fixture. Provisional costs below are accounting targets,
  **not** carved-out regions. Compare free RAM at the worst admitted
  simultaneous peak, not just at link time. See [Forth memory](FORTH_MEMORY.md).

  | Additional simultaneous use | Cap (B) |
  |---|---:|
  | Resident Control bytecode growth, including common words | 3,072 |
  | Screen root and mutually exclusive page code growth | 1,536 |
  | Typed interaction state, timers, request IDs | 768 |
  | One published view including page union and dynamic text | 1,024 |
  | Control and parent Render VM frames, including returns | 1,024 |
  | Additional service records, cache tags and alignment | 768 |

  Reserve nothing twice: stack-resident VM frames count against task
  high-water margins; charge stack growth in the linked delta. Report
  effective stack headroom too. Include preparation, cancellation, nested
  transport/art calls, raw-read fallback, storage and DMA **together**.
  Eliminate the dedicated 2,048-byte window. Charge the actual aligned DLL
  and concurrent session state against the shared pool, once per scene.
  Keep both DMA bands intact. No allocator or hidden C buffer per frame.
* **Time:** at 240 MHz a 1,500 µs Render threshold spans 360,000 elapsed
  cycles, **not** 360,000 available VM cycles. Start with a provisional
  250 µs (60,000-cycle) added Control budget at the busiest ordinary scan.
  Measure target dispatch, worst native primitive and IRQ interference
  separately. Do not derive a safe instruction count from host wall time.
  Native guards must also bound a single primitive between checkpoints.

The reference strict-emulator HAUNT run with eight note-ons recorded
5,929 µs max input interval, 4,164 µs max audio half, zero missed halves,
overflows and reported MIDI loss. That is one workload, **not** available
slack for every sound. Re-measure all presets. Physical timing and SPL
recovery are separate, still unverified gates for this build.

## Implementation order

Each phase ends in a runnable host build and, once the device profile is
available, a measured linked image. Keep the existing implementation as a
separately built oracle. No dual execution of effects on a running device.
If a phase fails, retain the previous build and its compatible Companion
tooling; never switch application versions halfway through a session.

### 0 — Establish the oracle and inventory

First host checks against `e2cf5a3`:

* `G1_FORTH=1 sh tests/run_rtos.sh` builds a fresh host and runs the
  [browser replays](../tests/browser.py) and [arena tests](../tests/arena.c).
  Only the final host timing summary is excluded from transcript comparison.
  The exact 3000/3001 ms check runs the compiled policy directly.
* `python3 tests/forth_mutations.py` compiles private copies under `build/`.
  Each mutant must build, run and produce its specific incorrect trace.
  When moving a decision into Forth, move its mutation site too.
* [The supervisor](../app/rtos/arena.h) operates on caller-supplied memory.
  It currently exercises ordinary high-end grants in isolation. No device
  pool, DLL placement or VM dispatch is enabled by these checks. The
  browser replays observe the current implementation; they do not capture
  every intermediate worker transition.

For the isolated supervisor batch (`5d7114b`), accept one documented
exception to byte identity against `e2cf5a3`: the BSP hashes every app
header, even an unused one. Only the three `FM1B_BUILD` literals changed
(`B7E46168` → `0ECF8ED1` at byte offsets 48158, 49422 and 49438 in
`g1.bin`). The new ID distinguishes crash records and resets the CPU2
fallback bar for a new build. Keep that behavior. Both images occupy
427,660 bytes with 47,096 bytes free SRAM. This comparison does not
measure the future cost of connecting the supervisor to the VM.

Run `python3 tests/trace/run.py all` after `./build.sh --freertos --forth
--host`. The driver copies the staged host, inserts probes **only in the
copy** and compares two runs of each schedule against `e2cf5a3`. Pass
`--stage PATH` for a separate staged build and `--output NEW_DIRECTORY`
to retain the event text. Compare matching schedules only. The probes
replace the wall-clock Render budget with a fixed checkpoint schedule;
do not infer performance from these tests. See [SRAM inventory](FORTH_OWNERS.md)
for ownership and unresolved symbols.

Known host defect: the final EDIT tap on LOAD ends at 6493 ms. In the
synchronous trace, restart at 6479 ms exposes a held EDIT to the new
session. Its release dirties state and leads to an extra autosave. In
the delayed trace restart is at 6503 ms, after release. Both outcomes
are pinned to identify the change explicitly when held-input reconciliation
lands. The delayed save also proves that the captured K1 value 40 cannot
acknowledge a live value of 41; a later capture of 45 succeeds.

1. Instrument the boundaries of `app/app.c`, `core/ui.c`, `core/synth.c`,
   `app/rtos/{control,render,storage}.h` and `core/sound_library.c`. Inventory
   each shared field, all writers including audio, and all reads across a
   yield. Classify each RAM symbol as hardware/runtime minimum, fixed
   framebuffer or DSP data, or a Forth-owned lifetime. Record size, alignment,
   pins and overlapping uses. Resolve every ambiguous writer before migrating.
2. Record deterministic host traces at identical virtual clocks, initial
   project, preset, RNG, audio block boundaries and injected worker delays.
   Record input samples, ordered engine effects with audio-consumer index,
   dirty/commit generations, UI transitions, frame/cue/RNG outcomes and
   service results. Compare semantic IDs, never addresses or task switches.
3. Keep trace capture off in timing runs. Use small counters for scan, VM,
   primitive and stack maxima; collect before CC 119 resets counters. Report
   median, p95, p99 and max per preset and workload, not just averages.

**Exit:** replay the reference against itself, then deliberately reorder a
note-off, shift a hold threshold and acknowledge a stale save. All three
mutations must be caught. Store generated synthetic fixtures, not a private
device dump, in version control.

### 1 — Prove ownership with one end-to-end feature

The opt-in **host prototype** runs [projects.fs](../core/forth/projects.fs)
for modal decisions and ticket completion. It is separate from the
default host and device builds. Run `sh tests/run_control.sh` from the
repository root for the complete prototype suite (including standalone
VM, transport shutdown and storage tests), or run the main steps:

```sh
python3 tests/control_compile.py
G1_APP_HOST=1 ./build.sh --freertos --forth --host
python3 tests/browser.py build/freertos-forth-app-host/app/build/host/g1_host
python3 tests/trace/run.py all --stage build/freertos-forth-app-host
python3 tests/control_host.py
```

The only accepted scan action order is currently the reviewed migration
sequence in [control_spec.py](../app/control_spec.py). The manifest splits
the turn at the simulator's Render wait. Each half exits with empty VM
stacks. The compiler emits 490 bytes for dispatch and 89 for completion,
excluding text and metadata; the stacks need four data cells and six
return addresses. The maximum is 213 fuel units against a 512-unit host
limit. That is a bound on dispatch count, not a PI32v2 timing guarantee.
Control keeps three cells (12 bytes); opening the browser grants four
more (16 bytes), returned on submit, exit or trap. The host backs these
grants with a simulated span. The existing 22,600-byte image remains
owned by Storage through comparison. An acknowledged request no longer
depends on the lifetime of the browser that submitted it.

`tests/control_host.py` injects faults in a private copy and mutates the
timeout by editing only the Forth source. It also trickles a second copy
of the dispatch image into a separate arena over 3500 simulated ms while
recording, playing and handling a MIDI burst. It compares audio, outgoing
MIDI and exported LOOP bytes against an ordinary run. This tests delayed
delivery, not flash latency or a complete cold loader. The prototype
still uses copied toast text and legacy presentation, not a new Render
compositor. Device admission and on-device recovery remain separate gates.

Use the **project browser**, not a synthetic calculator. It crosses holds,
modal capture, encoder movement, storage, text, view lifetime and restart
without requiring a new musical format.

* Extend `tools/panel_forth.py` and `tools/artforth.py` with typed state,
  bounded iterators, calls and service contracts. First run the actual
  `app.scan` root on host, then use SYS2's existing policy slot. Keep other
  code behind temporary native adapters **outside** the new feature.
* Implement the shared region allocator and lifetime checks with this
  slice. Give the project browser its own instance arena. Prove automatic
  reclamation without a close word on normal exit, failed open, VM trap
  and cancellation with a storage ticket outstanding. Account for
  pinned boot state and the maximum legal save before admitting the modal.
* Replace `project_input`, `project_show`, the project-specific part of
  `storage_complete`, confirmation globals and the callback wrappers for
  slot, prompt, confirmation and project action. Implement slot selection,
  modal, strings, dirty semantics and results in Forth. Retain the single
  native capture, `fs_publish`, storage worker, fencing and restart.
* Compose the project label in Render from a frozen view with native font
  primitives. Prove a suspended parent survives a leaf, including a Control
  pass in the middle. Do not add a `draw-project-browser` binding.
* Demonstrate one behavior-only change (e.g. confirmation timeout) by
  editing only `.fs`. Generated outputs may change. The native service
  catalogue, scheduler and C source must not.

**Exit:** exact reference effects on ordinary traces, reproduced failure
cases below, explicit space/time report, no new permanent project-specific
resident C operation. Reject the design if most behavior still lives in adapters.
If crossings dominate, merge words and specialize common data access
before adding opcodes. If RAM dominates, compact fields and split cold
Render lifetimes before considering more memory.

### 2 — Own the performance path

Migrate button/chord priorities, press ownership, key routing, preset and
algorithm selection, master pickup, settings, encoders, MIDI maps and
transport intent. Replace per-decision calls with one root and direct
Forth definitions. Preserve physical note latches and the native panic cut.
Compare `core/ui.c`'s simulator absolute controls with relative encoder
edits; both must derive from the same semantic descriptors. Instrument
engine reads and writes before changing publication timing.

**Exit:** eight-voice stress, no new note-on/off audio-block shifts in
deterministic replay, no event or transport loss across fades or USB loss.
No resident C dispatch on button, page or gesture in converted paths.

### 3 — Own lifecycle, persistence and feedback

Move boot choices, notices, LEDs, speech order, autosave and GC admission,
completion processing, export progress and USB policy. Keep native
ingress/error accounting, emergency release and flash permission checks.
Build and exercise an independent recovery display and backup path **before**
removing the old startup path. An invalid app must not require a valid app
to repair it. Use the existing verified updater, not a new update protocol.

**Exit:** durability, interrupted retry and safe-mode tests pass with each
application root missing or damaged; app faults cannot cause a new save.
Hardware boot and recovery validation require a separate installation decision.

### 4 — Make Render a compositor and prove the DLL boundary

Move screen selection, layout, HUD, names, toasts, page columns, layer
view, volume, transitions and transport composition into `screen.fs` and
widgets. Replace live transport/parameter globals with the view contract.
Keep common graphics kernels resident. Leave the existing stock-art ABI
behind one leaf boundary until its replacement is measured. Add page
loading only if the all-resident trial misses the memory cap.

Build one application DLL with multiple Control and Render entries, for
example grid selection and drawing. Compare it to the equivalent Forth
implementation for behavior, compressed bytes, peak session RAM, entry
latency and scan gaps. Exercise HOME with MOON → editor → HOME, a transparent
overlay conflict, a switch during preparation, Control during a suspended
DLL call, stale handles, bad ABI, oversized code and failed initialization.
Require zero in-frame loads, no nested calls, no stale execution and no
dedicated DLL buffer. The resident runtime must not dispatch on
the editor's identity.

**Exit:** no visual code updates application state. All 16 instruments,
shared displays, overlays, animation-off, repeated cancellations and
palette/timeout paths pass. A missing leaf cannot break keyboard input.

### 5 — One application on device, desktop and mobile

Start the port work in phase 0. Finish by building host and device from
the same Forth sources and word schema. Keep the `fm1_v1_*` external ABI.
Replace Companion's synthetic PLAY gesture with the shared musical intent
or run the same input root; compare actual audio. Do not remove frame
stepping from offline export until cue equivalence is demonstrated.
Package the host compiler and verifier for offline builds; the mobile
reader need not run a desktop toolchain. Verify old archives and delivery
with the old and new system directory shapes.

Remove dead wrappers, resident page logic and duplicated constants from
production. Keep selected feature DLLs as application assets. Preserve
old traces and a pinned reference revision. Only
then decide on an event-store and song-format redesign. Changing the
sequencer representation in this migration would destroy the oracle.

## Adversarial acceptance cases

Use time relative to the accepted press. Test thresholds at `t−1`, `t`,
`t+1`, missed scans that cross multiple thresholds, and 32-bit tick wrap.
The reference uses strict `>` in `holds`, not `>=`.

| Scenario | Required observation |
|---|---|
| EDIT down, SAVE down, release in either order; same-scan chord | enter once; neither EDIT tap nor SAVE reset leaks out; MIDI still drains |
| Select 01 or 32 then turn beyond limits; confirmation at 3,000 and 3,001 ms; change operation or slot | clamp, accept at 3,000 only for matching confirmation, never delete another slot |
| REC 700 ms and 3 s with layers, then release | short clear only when due; second stage requires a separate REC tap for clear-all |
| SAVE 900/2,200/4,000 ms; SEQ/GLO 550 ms; EDIT 350 ms; both octave buttons 1 s | each stage once, release cannot double-trigger, USB changes only after both thresholds |
| Hold a key, change octave, enter layer view, switch instrument, release | no stranded gate, release uses original mapping or prior panic cut |
| FIFO backlog 24/25, port loss during a burst, sustain down, overflow while fading | correct 8/16 budget, stale source suppressed, no echo, panic cut keeps later notes |
| Render suspended at every legal point during A→B→A, ANIM OFF, OTA or project load | no mixed view, stale cue, double RNG advance, pinned-window reuse or lost `fresh` |
| IRQ during capture and comparison; edit after publication; COPY's second root fails | retry unknown, don't clear newer dirty state, distinguish saved work from failed slot |
| Power cut at header, fragment, root, reclaim, receipt or directory publication | previous or complete new state per transaction; no silent reformat, verified recovery |
| Corrupt entry, bad stack effect, forged field, wrong ABI, oversized arena, exhausted fuel | reject before use or fault into bounded native recovery with no automatic project write |
| Missing sound ID, hidden display owner, shared program, changed native extension | retain musical state; verify binding, reset session, require compatible rebuild where needed |

**Precedence:** real-time safety and durable data outrank exact reproduction
of a bug. For an intentional difference, record a failing old trace, new
invariant and regression before changing the comparison. Example: a WRITE
notice can arrive before a delayed frame; it cannot change the edit itself.

## Final gates

1. **Correctness:** host event traces and serialized projects match, including
   the optional sound ID. Compare FP32 engine output for all 129 algorithms
   using the same sample bank and scheduling. Test shared engine exports,
   reopening, MIDI attacks and edit/save/reload in Companion.
2. **Real time:** worst ordinary input gap ≤8 ms, zero starved audio halves,
   unplanned event overflows, MIDI loss, stuck gates or lost transport.
   Exercise all presets and dense notes with simultaneous draw, LCD and
   save. Measure exclusive operations and NOR erases separately, including
   an input arriving just after erase begins. Never average those into a
   passing real-time result.
3. **Graphics:** compare against G1, not upstream H1. Preserve cue sequence,
   RNG and palette semantics at matched times. Require ≤5% regression in
   median frame interval per preset under matched workloads; investigate
   p95/max outliers separately. Exercise DMA timeout and complete repaint.
4. **Capacity:** same content, no lost GFP1 sector, SRAM and stack margins
   above, no allocation/decompression in steady-state Control or drawing.
   Show module lifetimes and simultaneous maxima, not summed averages.
5. **Recovery:** rerun the 12,000-save wear/fault model, SYSTEM corruption,
   Companion migration from maps 2–4 and verified foreign dumps, populated
   factory and protected recovery regions, stale-source rejection and
   interrupted-update replay. No update is hardware-proven by NOR simulation.

Current starting points: `tests/run_rtos.sh`, `tests/artforth.py`,
`tests/g1fs_system.py`, `tests/artbench.py`, `tests/migrate_loader.py`,
`tests/cores.c` and Companion's `tests/test_updates.py`. The new trace,
fault and budget gates above are deliverables, not existing test coverage.
