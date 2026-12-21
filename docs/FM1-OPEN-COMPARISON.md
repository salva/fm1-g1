# G1 and M‑VAVE FM1 Open: architecture decision

**2026-12-21 · Recommendation:** keep interrupt-driven audio and the shared
portable core. Make foreground work interruptible at explicit service boundaries,
starting with MIDI and the LCD. Measure the remaining stalls before deciding
whether G1 needs a preemptive kernel. A memory arena, a scheduler and a new song
format are three independent decisions.

## What was compared

- G1 `b76725c127bc575f65e5238762ad334351852284`, fm1-base `548a2b0`,
  felucca-bsp `078a38e`. Local paths refer to that checkout including submodules.
  Device resource numbers come from the [dual-core release build](ARCHITECTURE.md#ram-and-flash-on-the-device).
- [M‑VAVE FM1 Open at `1c93fc6b`](https://github.com/m-vave/fm1_open/tree/1c93fc6b3cf8a121b0cd1f96c117583972779087).
  Its [version header](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/version.h)
  says **V14, FM-1_8000014**. Device application source, SDK headers, linker and
  build rules are public. The device engine is a [binary SDK](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/THIRD_PARTY.md#binary-sdk).
  The web engine is a separate implementation. This is a source comparison,
  not a benchmark of Open on a device.
- **Stock V16 is a different product line.** The [vendor release notes](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/releaseNote/firmware/FM-1.txt)
  specify eight timbral parts, 20 total synthesis voices, 16 patterns of up to
  64 steps and an 8 × 8 arrangement referencing patterns. The [emulator's stock
  notes](https://github.com/joakimeriksson/fm1-emu/blob/master/docs/stock-firmware.md)
  describe RTOS context switching and interrupt-driven V16 LCD transfers.
  This supports RTOS use, but does not establish a switch *in* V16, its kernel
  version or its task layout. Do not assign V16 polyphony to Open V14.

## 1. Scheduling and ownership

Open's [device API](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/include/fm1.h#L22-L110)
distinguishes control, routing and Bluetooth tasks from audio, timer and interrupt
contexts. Routing callbacks defer work. The [hardware API](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/include/fm1_device.h#L13-L18)
explicitly mentions the RTOS; FreeRTOS is credited in the notices. The public
interface does not establish task priorities, tick rate, stack depths or core
affinity. Stock JieLi SDK defaults are not evidence of those settings.

G1 already has two execution domains: `base/device/main_fm1.c:1452–1495`
services USB and chooses `app_frame()` roughly every 16 ms or
`app_input_only()` between frames. `app/app.c:380–408` draws, sends the
entire dirty frame, then services storage. Audio can interrupt that work;
ordinary input handling cannot. A 16 ms frame check is **not** an input latency bound.

| Choice | Benefit | Cost or limitation | Decision |
|---|---|---|---|
| Current loop | Small, simple and deterministic ownership | Long draw, send or flash calls delay the next poll | Keep as baseline |
| Stackless services in that loop | Respond between transfers; no private stacks; deterministic host replay | Long functions still need explicit return points | First experiment |
| Stackful cooperative tasks | Easier integration of blocking vendor APIs | Each task needs a stack; still no preemption | Only for a library that needs it |
| Preemptive RTOS | Can service a ready high-priority task during a long interruptible draw | Port, stack and synchronization costs; races over UI state; no help during masked interrupts or unavailable flash | Revisit after measurement |

`base/ble/shim/os.c` is a cooperative compatibility layer for radio libraries.
Its Bluetooth defaults include three 8 KiB task stacks, before queues. That is
neither a kernel cost estimate nor a reason to enable Bluetooth to get scheduling.
No measured G1 FreeRTOS footprint exists. Require an actual linked port, not a
generic size estimate, before budgeting for one.

## 2. Memory and cache

Open's [linker template](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/config/linker.ld.in#L13-L29)
sets SDRAM to zero, reserves seven 4 KiB data-cache ways as addressable RAM
and no instruction-cache ways. Its [cache sections](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/config/linker.ld.in#L378-L396)
include application registrations, timers and a memory pool. The [build checks](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/Build.ps1#L130-L148)
require **at least 49,152 bytes for the runtime heap**. This is a capacity floor,
not observed heap use, nor the size of the RTOS. A 28 KiB region in a linker
script does not prove all 28 KiB are occupied.

G1 uses 377,720 of 475,136 application SRAM bytes, leaving **89,224 bytes**
after the 8 KiB reserve. The 560,672-byte image leaves **20,892 bytes** in
the current app slot. The 64 KiB expansion reservation is not active image space.
`.cache_ram` is empty. Remapping seven ways would leave only one data-cache way;
it would not establish whether accesses to ordinary SRAM are cached.

**First recover memory by lifetime.** KNOT needs its 7,680-byte mask and 3,080
bytes of coordinates simultaneously. LAVA uses a 6,724-byte field and INK a
3,968-byte history. A typed union of those three visual workspaces would use
10,760 instead of 21,452 bytes, **10,692 bytes gross saved** before alignment or
ownership metadata. See `core/gfx.c`, `core/inst_{knot,lava,ink}.c` and
`core/ui.c:1501–1548`. Initialize on actual ownership change, including when a
page hides the first draw. Never alias audio, layer tails or DMA. Verify scene
captures and the linked ELF. No general heap or scheduler is needed.

If still short, try one cache way for **optional, reconstructible CPU-only**
scratch using `plat_cache_ram()` and the BSP startup test. Test the unavailable
path and time both cores under load. A permanent equal-size SRAM fallback saves
no RAM. Do not put DMA or mandatory musical state there without hardware evidence.

## 3. Audio and the second core

| | FM1 Open device | G1 device |
|---|---|---|
| Audio deadline at 44.1 kHz | 128 frames, 2.90 ms | 256 frames, 5.80 ms |
| Rendering | DMA IRQ invokes binary engine, then external mix | DMA IRQ invokes portable engine; 32-frame internal control blocks |
| Late block handling | Staging buffer, interval and DMA ownership checks before copy; counts overruns | Normally renders into free DMA half, detects late completion; base also offers `audio_aside` |
| Parallelism | Two audio-owner queue lanes are visible; device DSP partition is private | Second core processes alternate voices, main core mixes in order; one-core fallback |

Sources: [Open audio block](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/include/fm1_block.h),
[IRQ](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/board/audio.c#L27-L64),
`app/app.h`, `base/device/main_fm1.c:121–172`, `core/synth.c:1804–1874`.

Keep the DSP worker and sample-based transport. The 32-frame control quantum
is about 0.73 ms **inside** a render call, not a promise of physical input latency.
Open's smaller block doubles interrupt frequency. Test 128 frames separately
from scheduling changes, with USB audio and one-core fallback. First compare
the existing `audio_aside` option at 256 frames: one extra stereo int32 block
is 2,048 bytes plus copy time. Don't silently cut voices to meet a deadline.

## 4. Display and DMA

Open [draws 16-row bands](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/screen.c#L1643-L1690)
into one 7,680-byte RGB565 buffer. It merges damage, prioritizes fresh controls,
returns when DMA is busy and checks a 4 ms budget between submissions. That
budget is not a hard deadline. Its UI renderer can regenerate a band.

G1 keeps two complete 4-bit pictures with their own palettes, a 120-byte
8 × 8 tile bitmap and two dedicated 240 × 16 DMA bands. On FreeRTOS the next
draw overlaps transfer; the next swap waits for completion. Full-screen pixel time alone is about 21 ms
at 44 Mbit/s or 76.8 ms at 12 Mbit/s. These are wire-time estimates, not
measured key latency.

**Adopt nonblocking submission, keep full-frame drawing.** Retain the current
panel snapshot and a persistent cursor, ready rectangle, band ownership and
deadline. Convert into the free band; return to the loop while the other is in
flight. Progress from both frame and input-only passes. On completion submit
the ready band, then prepare the next one. Bound each pass. A busy flag alone
cannot detect hardware completion: provide a tested platform poll with timeout.
Do not dequeue work without retaining it. Only release the old frame after
the final DMA read or confirmed abort. Coalesce redraw requests, never overwrite
an active source. Drain or cancel before USB backup (`app/g1.h:114`), system
screens and reboot. Test a stalled transfer, repaint after abort and continuous
input. This addresses transfer stalls; measure drawing stalls independently.

## 5. MIDI and timing

Open's [router](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/midi_router.c#L225-L260)
uses bounded round-robin output, per-port recovery and dropped-event accounting.
It tracks note ownership so releasing one source need not end another source's
note. [Screen feedback](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/screen.c#L2582-L2601)
distinguishes audio overruns from MIDI losses.

G1's `app/app.c:28–41` drains MIDI input without a per-pass limit.
`core/synth.c:93–110` has a single-writer 64-slot ring with **63 usable entries**.
When full it silently discards the next event, which can be a note-off, pedal
release or panic. `core/ui.c:552–582` also writes some controls directly;
adding a second producer or a preemptive UI task would change the concurrency model.

First add queue depth, loss and recovery counters. Use an out-of-band recovery
request that cannot itself be dropped; let the audio consumer reconcile held
notes, pedal state and queued stale events at a defined boundary. Preserve
transport and recorded clips. Bound input draining and keep one producer.
Then timestamp at acquisition and carry source and track identity for external
clock, routing and accurate recording. Timestamping only after a long draw
cannot reconstruct missed input edges.

## 6. Projects, flash and samples

Open [stores 16 project records and one shared staging sector](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/project.c#L13-L34).
Each 4,096-byte record includes a 4,064-byte project. A committed replacement
is readable from staging before the destination is erased. Its [sample bank](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/samples.c#L9-L20)
is a **single copy**: CRC and a final commit detect interrupted replacement,
but do not preserve the old bank. Its [SDK](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/sdk/include/fm1.h#L143-L150)
explicitly permits brief audio silence on writes/erases. Its configured user
region is 536,576 bytes (`sdk/Build.ps1:346`), not a portable G1 partition.

Keep [G1FS](G1FS.md): 37 sectors (151,552 bytes gross), shared immutable roots,
32 project numbers subject to space, original H1 data preserved and PC-compressed
samples stored verbatim. `app/work.h:163–213` advances saves incrementally and
gates reclamation on idle. `plat_data_erase()` in `base/device/plat_fm1.c`
explicitly calls `audio_silence()`. A separate storage task cannot make that
operation glitch-free. Keep a single writer; measure individual flash stalls
and validate data, codec metadata and capacity before publishing new roots.
Test power cuts at every new commit boundary. Never import Open's physical map.

## 7. Tracks, LOOP, STEP and SONG

Open's [project structure](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/instrument.h#L174-L199)
has eight rows × 64 four-byte cells (2,048 bytes), presets, mixer and sequence
options. [Cells](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/app/instrument.h#L38-L52)
encode gate, chord, probability, tie or drum masks. Its [PLAY role](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/README.md#v14-features)
separates live performance from recorded tracks. Stock V16's pattern-reference
arrangement is a different useful idea.

G1 has 16 LOOP layers, 2,048 shared events, a separate STEP mode and up to
16 SONG parts using layer masks (`core/internal.h:8–16,113–121`,
`core/synth.c:717,875,1945–1954`). Preserve the recorded events as the canonical
timing data. STEP should project them onto a selectable grid and edit only
targeted events. Opening STEP must not quantize a take or discard overlapping
notes. Give tracks stable IDs, separate edit focus from playback, and let SONG
sections reference selections rather than duplicate events. Migrate old masks
losslessly. Test held notes, ties, sustain and loop boundaries before adding
probability, parameter locks or an independent live role.

## 8. Browser and host parity

Open's [web build](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/tools/Build-Web.ps1#L25-L41)
shares application code but uses `web/engine` and `web/synth`. Its
[sequencer](https://github.com/m-vave/fm1_open/blob/1c93fc6b3cf8a121b0cd1f96c117583972779087/web/engine/sequencer.c#L377-L408)
is evidence for the simulator, not proof of the device's scheduling.
G1 compiles the same portable DSP and UI across targets. Preserve this advantage.
The RFM1 port currently returns no MIDI output (`port/rfm1/rfm1.c:365`).
Add a bounded capture path before claiming browser routing parity. Replay the
same timestamped events on host and WASM, compare note order/times and panel
hashes, and use hardware separately for DMA, flash, stack and CPU measurements.

## 9. Implementation order and decision gates

| Order | Change | Evidence required to proceed |
|---|---|---|
| 1 | Instrument, then recover from queue saturation | Expose `plat_xruns()`, maximum audio load, queue high-water/loss, longest input service gap and draw/send/flash times. Force overflow including note-off and sustain release; no stuck notes or damaged recording. |
| 2 | Cooperative display pump | Delayed-DMA and timeout tests plus all-instrument pixel replay. Measure maximum and p99 input delay with animation, MIDI bursts, USB audio and saves, on FAST and SAFE. No new xruns or damaged frames. |
| 3 | Shared animation workspace, independent of scheduler | Compare ELF and captures after switching instruments and hidden pages. Audio must match the preceding build. |
| 4 | Common transport and event-backed STEP, then SONG references | Legacy import and power-cut tests, unchanged playback after a no-op STEP visit, deterministic host/WASM event traces. |
| 5 | Reconsider preemption only for a measured bottleneck | Compare a minimal static port against the same workload. Account for all stacks, kernel, flash, IRQ masking and one-core fallback. Accept only if it resolves the measured problem within both budgets. |

Record a baseline before changing policy. Include sustained eight-voice play,
rapid algorithm changes, dense clock plus chords, simultaneous USB traffic,
loop recording, backup entry/exit and an idle erase followed by a first key.
Measure hardware edge to audio output separately from software queue latency.
If delays come from long interruptible draws, test a higher-priority input
service. If they come from flash exclusion or audio saturation, address those
directly. A scheduler cannot recover unavailable CPU time.
