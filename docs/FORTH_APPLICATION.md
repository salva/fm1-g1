# G1: a musical application written in Forth

**Target design, not the current firmware.** Reference: `more-forth` at
`05f210f`, dual-core FreeRTOS + Forth + SND2, map 4. The first implementation
should be a vertical slice of the instrument, not another batch of translated
functions. [Acceptance and migration](FORTH_MIGRATION.md) is part of this design.
The [Forth memory model](FORTH_MEMORY.md) gives every running program
instance a private arena, automatically reclaimed by the supervisor.

## The dividing line

If adding a gesture, page, editor or save policy requires changing the
resident runtime, the application boundary is wrong.
If a slow or missing page can delay a note-off, corrupt a project, or
prevent recovery, the runtime boundary is wrong.

Forth is the **application entry point and coordinator**. It owns the
interaction state machines and calls services and optional native application
DLLs. The resident runtime owns the clock, physical
resources, data integrity and operations with hard timing or high throughput.
FreeRTOS still schedules the work. Neither a Forth busy loop nor a C switch
over application modes runs the instrument.

```text
                         CPU0 foreground
   BSP / FreeRTOS ──scan──> Control VM: app.boot, app.scan, app.resume
        │                    │         │                   │
        │         musical commands    view             requests/results
        │                    │         ▼                   │
        │                    │     Render VM               ├─ Storage → NOR
        │                    │     screen + sound          └─ Comms → USB
        │                    │       │    └─ cue only
        │                    │       ▼           │
        │                    │    surfaces → LCD/DMA
        │                    ▼                   ▼
        └─ audio IRQ ──> native event consumer, transport, voices, FX
                              └─ CPU1: bounded DSP jobs only
```

There are **two execution contexts, not two applications**. Many program
instances can run on them; a private arena does not imply a private task
or a separate interpreter. Only Control
can change application state. Render consumes a frozen view, owns visual
time and session state, and can be suspended while Control runs. Neither
context gets a file descriptor, device address, scheduler handle or raw
pointer. Existing trusted stock art is a separate internal ABI, not a way
to obtain those capabilities from application Forth.

| Domain | Forth decides | Native service guarantees |
|---|---|---|
| Startup | initial page, restored selection, onboarding, notifications | watchdog, boot loop handling, verified mount, recovery, engine initialization |
| Performance | key mapping, scale, octave, latch policy, routing, gestures, preset and algorithm choices | physical key lifetime, port/session accounting, event ordering, emergency release, voices and FP32 DSP |
| Sequencing | edit modes, grid, tools, track selection, arrangement, arm/play/record intent | timestamping, record capture, quantization math, tick execution, note lifetime, bounded edit commit |
| Interface | page model, labels, knob semantics, animation choice, composition order, speech, LEDs | text metrics, drawing kernels, palette differencing, DMA, LED/reader drivers |
| Projects | library, confirmation, dirty policy, retries, user-visible outcome | consistent capture, durable publication, GC, wear, restore, exclusive restart |
| Connectivity | user commands, export selection, progress, notices | USB ownership, MIDI framing, flow control, snapshot consistency, OTA |

An expensive primitive belongs in **resident** C only if it has a bounded contract and
either needs a native invariant or wins a measured budget. `line`, `notes-in`,
`capture` and `post-note` qualify. `handle-save-button`, `draw-settings-page`
and `run-song-editor` do not. Feature-specific native behavior belongs in
an application DLL, not in the permanent service catalogue.

## What must change

* [policy.fs](../core/forth/policy.fs) currently answers 18 small questions.
  C still decides **when** to ask and performs the next branch. The new
  application calls primitives, keeps its own state and sequences effects.
  The existing words can become ordinary definitions, not 18 VM crossings.
* [input](../app/app.c) and [ui.c](../core/ui.c) together determine gesture
  priority. `ui_frame` even detects WRITE, layer recording and LOOP FULL.
  These transitions belong to Control. Display backlog must not change
  which transitions are observed. Timed visual decay still belongs to Render.
* `st` is not an immutable UI model. It includes engine parameters, pattern
  and layer data, and some values can change in audio. Exposing its address
  or moving the whole struct into VM cells would preserve bad coupling and
  multiply memory usage. Keep compact typed storage; change its access paths.
* The current transport program reads live UI globals. A suspended parent
  cannot safely borrow the same scratch as an animation child. Reusing the
  interpreter does **not** make its existing calling convention suitable.
* Companion invokes `h1_button(PLAY, …)` and `h1_frame` in `native/render.c`.
  A firmware-only rewrite would leave a second instrument in the editor.
  Ports must exercise the same musical API and the same cue behavior.

## Application structure

Proposed source layout, independent of physical file boundaries:

```text
forth/
  app.fs                 roots, boot and scan order, lifecycle
  input.fs gestures.fs   ownership of edges, holds, chords and releases
  performance.fs         keyboard, MIDI mappings, preset browser
  pages/                 home, parameters, projects, layers, LOOP, STEP, SONG
  projects.fs            save, load and completion state machines
  feedback.fs            toasts, speech, lights, diagnostics
  screen.fs widgets.fs   composition, layout, animation and overlays
  lib/                   time, bounded iteration, fields, text and widgets
modules/                 optional native application DLLs, one per feature
runtime/
  words/                 one declarative catalogue of primitives and fields
  vm/                    shared execution, validation and module lifetime
  services/              adapters to existing engine, storage and platform
```

These are responsibilities, not a requirement to move all files first.
The host linker groups reachable words by context and lifetime. Several
source files can cost one directory entry. A new menu is data and Forth
words, not a new native dispatcher. Parameter descriptors supply limits,
steps, labels, formatting and semantic IDs to knob handling, screen reader,
screen and Companion. Keep one definition of each range.

Illustrative **target** source, not syntax accepted by today's compiler:

```forth
: app.scan ( -- )
    clock-advanced? if evaluate-holds read-transport then
    observe-engine
    projects-consume? if drain-panel else
        keys-each buttons-each encoders-each
    then
    midi-each
    frame-turn? if master-changed admit-view then
    feedback-due? if usb-notices lights speech then
    storage-results maintain-projects
;

: screen.frame ( -- )
    palette! clear
    home? if background instrument hud else current-page then
    transport toast home? if name then
    layers-visible? if layers then volume
;
```

The illustrative names above are **Forth definitions**, not imports. For
example, `projects-consume?` owns entry, release suppression and confirmation;
`admit-view` assembles an immutable presentation, not a call to `ui_frame`.
`instrument` requests a leaf draw as described below. Host compilation
must produce a call graph showing where each word ends up.

### Entry contract and time

| Root | Invocation | Can suspend? |
|---|---|---|
| `app.boot` | once after native validation, restore and service setup, before live input | no; bounded initialization |
| `app.scan` | once per admitted input pass, even with no surface or new millisecond | no |
| `app.resume` | after a reversible exclusive operation, with held-input baseline and invalidated requests | no |
| `screen.open` / `screen.close` | Render acquires/releases a view session, outside drawing | only through native preparation checkpoints |
| `screen.frame` | once for an accepted frame token | yes, at Render safe points |

Native code enters roots, never calls back into Control from a primitive.
Completions are data consumed on the next scan. No per-event VM startup.
No application timer fires from an interrupt. Time is sampled once per scan;
elapsed comparisons use wrapping unsigned differences, not absolute deadlines
or frame counts. Distinguish milliseconds, audio ticks, sample position and
visual `dt`. A delayed scan evaluates crossing holds once, in priority order;
it never replays missed frames or a queue of synthetic millisecond ticks.

Event handlers are ordinary bounded words called in scan order. Keep
operands on the stack only for the current call. A handler that requests
work records a ticket and returns; a later handler matches the completion
to that ticket, not to whichever page happens to be visible. No task,
event allocation or suspended Control stack per handler.

During migration a legacy adapter may itself need the policy interpreter.
End the current VM invocation at a verified empty-stack boundary **before**
calling such an adapter. Resume at the next action in the same logical
scan with the original input sample and remaining fuel. Never replay a
completed effect, permit a scheduler wait here or grant fresh fuel.

The runtime retains `app_loop`'s mandatory service pass, watchdog, LCD
publication and transport safety checks even if Forth asks for nothing.
It supplies a frame opportunity, never grants direct surface ownership to
Control. Feedback normally runs at 16 ms. Storage completion and urgent
mailbox progress cannot be hidden behind that cadence. Ordinary storage
admission retains its own 16 ms cadence. An exclusive operation is requested
during a turn and executed **after** the root returns, never with live VM
references across a flash-map change or restart.

### Boot and exclusive operations

```text
reset → native checks → mount/read → prepare → app.boot → running
            │               │           │          │         │
            └───────────────┴─ failure ─┴──────────┘         │
                                  ↓                          ↓
                                rescue → exclusive ←─────────┘
                                             ↓
                              restart or validated resume
```

Only successful `app.boot` enters running. Recovery does not call any VM
root. Start with outputs muted, initialize engine defaults before applying
the checked work image, bind the saved sound identity without reapplying
its factory knobs, and prepare required modules before arming live input.
An unavailable optional sound is not a failed system module. A missing or
inconsistent work root on map 4 must never cause automatic creation of an
empty project. Use native read-only recovery, preserving the original image.

At an exclusive boundary stop admissions, park Storage between operations,
cancel ordinary Comms, retire the drawing and fence the final DMA. A failed
or cancelled transition may return only if the flash mapping and loaded
programs are still valid. Reconcile held keys, stale packets, pending durable
results and service generations **before** `app.resume`; invalidate display
history for the next full repaint. A committed load or a changed image
requires restart. No script can cancel the native recovery route.
During fault drainage native ingress still reconciles physical releases
and services worker wakeups. A GC worker waiting for silence must not be
stranded by a stale held key from the last successful scan.

### One scan, ordered effects

1. Native ingress accounts for USB session changes, TRS loss and panic
   before exposing one sampled panel, encoder deltas, time, mailbox flags
   and bounded MIDI cursor. Preserve each read-to-clear delta even if a
   gesture changes mode. Do not copy the hardware FIFO into a second queue.
2. Forth evaluates holds on the **previous** pressed set before releases.
   Preserve existing hold versus transport-snapshot order. Native audio
   publishes counters/epochs for transient events; a single sampled boolean
   cannot report a start and stop between scans. Control turns changes into
   notices, even when Render is busy. Multiple LOOP FULL events may share
   one visible toast, but the count cannot be lost.
3. Give the project modal first refusal, then keys, buttons and encoders
   in existing index order. Latch who consumed each press until release.
   A modal must not swallow a sounding key's release. Drain MIDI even in
   a modal: up to 8 packets, 16 when more than 24 queued, as today.
   Preserve the CC 119 diagnostics path and no MIDI echo. Do not coalesce
   notes, ordered gestures or transport events. Defer cosmetic work first.
4. Publish musical effects **at their word**, not after all UI work or
   after a frame. A key press chooses pitch, velocity and routing in Forth.
   Native `key-on` latches the physical key's actual note; `key-off` takes
   the physical key, never recomputes pitch after an octave/preset change.
   Unaccounted physical releases are reconciled natively before leaving
   the turn. Keep emergency panic independent of queue capacity.
5. Dispatch ready feedback, view and storage work in application order.
   End the turn with no borrowed cursor, open transaction or value on
   either stack. If a VM fault occurs, effects already posted are **not**
   replayed or rolled back; the native fault path takes ownership.

The existing 64-word ring has **63 usable entries**. It is not a queue for
VM work. Keep one serialized CPU0 producer with no checkpoint inside `post`;
Render's sole exception is a generation-checked artistic cue at the original
call site. Preserve the cut index, post-cut notes, pending instrument and
fade behavior in [synth.c](../core/synth.c). Don't ship a second “fast MIDI”
implementation with different semantics. If interpreted mapping is too slow,
compile its tables to a bounded native lookup using the same definitions.

## State and service ABI

| Data | Writer / lifetime | Access |
|---|---|---|
| Press owners, hold stages, modal, timers, requested preset, announcement history | Control / boot | typed private RAM; clear ephemeral state on resume |
| Project parameters and selected sound ID | Control through engine adapter / project | bounded semantic fields; serialize only the existing project schema |
| Voice, transport position, recorded events, live layer/step mutations | native engine / project or performance | read snapshots, counters, ordered commands; never a VM pointer |
| Capture image, commit token and completion | Control fills, Storage owns while posted / request | single mailbox with durable result; no VM copies |
| Published view | Control produces, Render borrows / frame | one immutable slot, never patched while borrowed |
| Springs, RNG, art cells, selected display and extension | Render / frame or selection | typed arenas with explicit lifetime |
| Buffers, DMA, mount, journal, update records | native owner only | status and requests |

**One semantic field, one writer at a time.** Audit all writers, including
engine-side layer switches and recording, before assigning a field. In the
first slice use existing access points and timing. For scalar controls use
validated, naturally atomic stores where already safe. For coupled changes
use a fixed typed edit record, validated before publication, consumed at
the engine's existing safe boundary. Reserve the record **before** queuing
its reference, pin until acknowledged, return `busy` without partial writes
if full. Don't move immediate note events behind edit acknowledgements.
No whole-project double buffer, lock across DSP or copying 2,048 events in
an interrupt. A command epoch distinguishes requested from applied state;
save cannot acknowledge an unapplied edit. Prove ordering in traces before
replacing any currently synchronous write.

The host defines each primitive once: stable symbolic name, typed stack
effect, allowed contexts, side effects, worst-case work class, yield behavior
and implementation. Generate stubs, verifier tables, docs, trace names and
host mocks from that catalogue. Assign dense **build-local** IDs after dead
code elimination; use a compatibility fingerprint, not public opcode numbers.
Keep common fields and literals compact. No per-page binding tables.

Example contracts (one cell per argument unless described by a typed record):

| Word | Stack effect | Contract |
|---|---|---|
| `elapsed` | `then-ms -- ms` | wrapping difference from scan time |
| `param@` / `param!` | `field -- value` / `value field -- status` | typed field ID, checked range and ownership |
| `key-on` / `key-off` | `key note velocity -- status` / `key --` | latch/release, no yield |
| `transport!` | `intent -- status` | one ordered engine command; no blocking |
| `store-request` | `op slot -- ticket status` | capture or submit once; `retry`, `busy`, `readonly` are explicit |
| `store-result` | `-- ticket status durable` | stable until consumed; no destructive polling |
| `view!` | `value field --` | only while constructing an admitted view |
| `label` | `text-id x y style --` | Render only; source pinned across checkpoint |
| `sound-draw` | `--` | Render root only; one prepared leaf, no nested overlay |

`ticket` is an opaque request generation, not a buffer address. Reserve zero
for no request. Match both generation and operation, invalidate on restart,
and never recycle while a completion can still arrive. `status` is data;
the compiler rejects ignored fallible effects unless explicitly handled.
Bulk operations use bounded cursors or native algorithms, not 16,396
single-byte calls. Strings use interned IDs or bounded user-text slots.
USB names are copied and truncated at ingress. No borrowed text survives
its owner. Never retain a pointer into GFP1's rolling raw-read buffers.

## VM, compiler and files

### Redesign hypothesis: one resident VM, independent invocations

The goal is a simple, maintainable OS with predictable timing and small
resource costs. The following is a candidate for G/H, **not a mandate**.
Compare with the qualified baseline, fully offline linking, and a small
restricted evaluator where a shared interpreter would expose unsafe
operations or add hot-path checks. Do not equate fewer dispatch loops with
less total complexity. Include verifier, generator, ABI migration, testing,
maintenance and recovery costs as well as linked bytes and cycle counts.
Apply the preservation gates first. Among passing designs prefer the
smallest understandable set of contracts and the fewest duplicated rules.
Keep a specialized path only with a documented benefit.

Embed the **single Forth interpreter in the resident OS**. It must be
available before `startup.fs` or any other application is loaded, without
a G1FS interpreter file, per-application runtime or bootstrap VM. Keep
the bounded execution and admission mechanisms resident; store application
definitions, policy and resources as ordinary replaceable G1FS files.
The host can compile and link programs offline. Native recovery must still
work if the filesystem or startup program cannot be admitted.

Use one instruction semantics, one executable format and **one dispatch
loop**. “Control VM” and “Render VM” in the diagrams mean separate execution
contexts, not separate implementations. A suspended drawing keeps its own
PC, cells, return stack, module leases and checkpoint state. A scan runs in
another bounded frame without a global lock. No interpreter in an audio
interrupt or on the DSP core. The experimental device CTL1 evaluator and
its 800-byte browser are a differential reference, not a second VM to
retain in the redesigned OS.

The simplest extension is a named Forth definition with a checked stack
effect. For hardware or measured native kernels, declare the word once:
symbol, typed inputs/outputs, implementation, allowed contexts, effects,
work bound and yield policy. Generate checked adapters and documentation
from this declaration. Resolve names offline, retain reachable definitions
only, and assign dense local call IDs deterministically. Keep fixed
resident service IDs independent of application code layout. Bind modules
to the exact instruction and service ABI; a change to an application word
alone must not require relinking the kernel. A module may import only a
subset of its context's capabilities. No name searches on a scan or draw.
Start with ordinary source files and explicit imports; justify extra
library formats, registries or dynamic linking with measured use cases.
Native overlays keep their separate address and lifetime checks.

Compare this approach with retaining ArtForth's generated switches and
linking all exports at build time. Do not equate sharing a frontend, a
cell type or an API wrapping several interpreters with one VM. Audit
`startup_run`, `ctl_run`, `control_run`, `art_execute`, panel policy,
custom display and native overlay entry points. Editable startup source
needs a bounded frontend targeting the common VM, with no mutable runtime
dictionary. This is the only on-device source compilation: compile at boot,
before starting tasks, with source <1640 bytes and at most 3496 bytes of
temporary space (the existing 1640-byte `fs.raw` + 1856-byte `fs.coded`,
after journal reads). Bound names, definitions, emitted bytes and work;
reject overflow rather than allocate. Admit the entire image before running
it to produce a launch plan; validate all dependencies before activation.
Preserve boot recovery without depending on application code.
Keep trusted graphics-only pointer operations inaccessible to uploaded
programs. A separate verifier must recompute bounds from final bytes,
including native effects, transitive calls and both branch arms. Check
capabilities through every import and callback under the original caller's
profile. A native service cannot delegate greater privilege. Use typed
handles at the boundary, never cells that could be reinterpreted as pointers.

Non-yielding words complete atomically with respect to the scheduler. A
Render checkpoint suspends the **existing** native call on its task stack;
resume after the checkpoint, never by reissuing the call. Advance the VM
PC past the call before entry. Cancellation is observed at a safe boundary
and unwinds once before returning leases. Count the suspended C stack,
VM frame, grants, pending DMA and simultaneous scan/worker/IRQ stacks in
peak SRAM. For split-phase I/O publish a ticket, return, and consume the
completion in a later invocation; never suspend Control inside a primitive.

For G/H, require a minimal new pure Forth word and one native word usable
by two contexts **without editing the interpreter or a central switch**.
Check deterministic builds, missing/ambiguous imports, stale ABI, forbidden
effects, bad calls and over-budget programs. Compare browser, startup,
panel, custom display, audio and render traces with the frozen firmware;
measure full LCD intervals, input gaps, flash and simultaneous peak SRAM.
Identify which old interpreters, encodings and glue can be retired only
after parity. Plan the reviewed migration in reversible steps.

Keep the tested stack interpreter and offline compiler as the starting
point, not a commitment to their current encoding. Apart from the bounded
boot-only frontend above, no runtime source parser,
dictionary, general heap, recursion, dynamic execution tokens or arbitrary
memory operations. Application cells are 32-bit integers, canonical flags,
FP32, IDs or typed handles. Model wrap, signed comparisons, shifts, division
and FP rounding explicitly on host and target. Reject invalid literal
operands; trap invalid dynamic ones. Do not import art's unchecked pointer
and C-offset operations into the application language.

* Require stack-effect comments on roots and definitions. Verify types and
  depths at every join, call, return and module edge, including hidden stack
  use by iterators. Check initial assignment, field ranges, import capability,
  lifetime, and the absence of a yield with ephemeral data. Generate maximum
  data/return/local sizes for each **simultaneously live** call chain.
* Control has a closed acyclic call graph and statically bounded `each` /
  counted loops. Bounds come from the panel, fixed limits or granted MIDI
  budget. No scan over all sounds, tracks' events or flash inside a tick.
  Compile a worst-path work report, charging primitives as well as dispatch.
  Check fuel at basic-block entries and loop boundaries; fuel exhaustion is
  a fault, not a normal way to time-slice a half-applied gesture.
* Render may suspend with its PC, stacks and prepared modules pinned. Keep
  `[last scan + 1500 µs]` as a checkpoint threshold including workers and
  IRQs, not an extra 1500 µs per primitive. Place checks before long chains
  and inside measured native kernels. `band_poll` stays non-yielding.
* Link common definitions once within each lifetime. Compare factoring
  versus inlining by **final linked, compressed bytes and measured cycles**.
  Report the top bindings, code, constants, padding and maximum resident
  set. Retain source-to-PC mappings on the host. A crash needs only build
  ID, context, module, entry, PC and reason on the device.

**Physical policy:** use compressed immutable system objects alongside the
existing SYS2 programs. Group always-needed Control words in one resident
image prepared before input. Keep the screen compositor resident. If measured
size requires cold page code, load it in Render only during `open`, with
one mutually exclusive page arena and a resident transition view. During a
miss, performance input remains live; a requested modal cannot accept blind
destructive actions. Never demand-decompress in `app.scan` or `screen.frame`.
Control logic for a page must already be resident. Prefer compact page data
over separate programs. Measure the resident version as a baseline.

**Opening an app may take multiple turns. Music cannot wait for it.**
Keep the current view or a minimal loading view visible until the new
instance is ready. Control acknowledges the request, keeps servicing
keys, releases, transport and MIDI, and never waits on the loader.
Prepare inactive code and state in bounded worker slices. Yield before
the next input deadline, including time spent in other workers and IRQs;
defer non-interruptible work until safe. A user can cancel or supersede
the request. Publish only a fully initialized matching generation at a
turn boundary. An old instance need not stay resident if its last view
can be retained safely. Discard stale completions and retire their grants.
Measure request-to-ready time separately from input gaps and audio
deadlines. Test a deliberately slow open during playback, live note
releases, recording and MIDI bursts; reject lost events, changed musical
ordering, audio starvation or transport drift regardless of startup time.

SYS2 currently uses dense positions, generated counts and one shared Huffman
table with SND2. The current reader recognizes specific counts; never infer
new roles from a count alone. First reuse the `policy` object for the Control
root. Before adding independently addressed modules introduce an explicit
versioned manifest and update host readers together. Require format, profile,
build/word fingerprint, entries, contexts, required services, sizes, stack
bounds, dependencies, and content checks. Use 16-bit offsets only with
checked bounds; reject overflow at link time. Preserve existing legacy
readers. Bind each stock display to its owner and target table during
repacking, including hidden owners and shared paths.

**Delivery decision:** independent compilation does not imply live patching.
The initial unit of installation is a verified Companion transaction
containing the native runtime, system programs, compatible sounds and rebuilt
GFP1. A Forth-only change can reuse a matching native build once the manifest
and layout allow it; it cannot overwrite an executing image. No mutable
GFP1 override of the boot program. Revisit independent activation only with
space and power-cut proof for a prior known-good application. CRC detects
damage, not authorship. Native extensions remain trusted, build-linked code.

## Native application DLLs

The application can mix Forth and compiled C. Forth selects the feature,
owns its lifecycle and decides how to apply results. A DLL can implement
a complete specialist tool, including domain logic and drawing, rather
than just accelerate an individual opcode. For example, a STEP editor DLL
could expose `hit-test`, `select-range`, `plan-move` and `draw-grid`.
Control applies the returned edit through the normal engine transaction;
Render draws from the frozen view. The resident runtime need not know what
a grid is. Use Forth directly when a feature gains nothing from native code.

**Packaging.** A DLL here means a compressed, dynamically loaded functional
module, not a desktop shared library. Reuse the fixed-address overlay
mechanism of [sound extensions](SOUNDS.md), with distinct manifest roles:
application DLLs belong to the immutable system package; sound-owned modules
stay in SND2 and remain drawing-only. No DLL supplies synthesis, IRQ handlers,
CPU1 jobs or replacement OS services. The target linker binds the module
against the exact runtime ELF. Companion verifies the build fingerprint and
rebuilds or rejects incompatible modules before installation. Package a
host implementation from the same source for simulation; never execute
PI32v2 bytes on the host.

**ABI.** Each module declares its ID, ABI version, code and constant sizes,
compressed length, CRC, state budgets, required imports and multiple named
entries. Each entry declares an offset, signature, context, maximum work and
yield policy. Resolve symbolic imports offline. Check section bounds, entry
alignment, relocation targets and permitted imports before activation.
Forth gets a typed word backed by `(module ID, entry ID, generation)`, never
a function pointer. All calls go through one resident dispatcher. Mutable
state lives in separately reserved, typed session storage, never in the
replaceable code window. Split Control and Render state even when their
entries share one image. DLLs are trusted machine code, not sandboxed by
the Forth verifier.

**One execution address, no dedicated buffer.** Replace `sound_window[512]`
with a lease at the aligned low end of the Forth pool. The linked address
is stable; the length is the current module's aligned size, zero when
absent. The same bytes hold ordinary session data in a scene without a DLL.
At link time compute the union of required module IDs for each simultaneously active
scene. One distinct ID fits; a second requires a declared Forth fallback,
a single combined module, or a different scene. Reject unresolved conflicts.
For example, a translucent editor over MOON cannot evict MOON's native
display on every frame. Use a Forth editor overlay there, or explicitly
switch to an opaque editor scene and retire the sound display first.
Sound generation continues in either case. Never alternate DLLs per frame.

**Ownership.** Control requests a scene. Render coordinates preparation
with the resident loader at a session boundary. Stop admitting calls to
the retiring generation, finish the outstanding continuation, close the
old session, revoke execution, release its region, acquire and verify the replacement, synchronize
instruction visibility, enable the exact code range and publish readiness
last. A stale completion is discarded. A lookup never loads code. Control
continues scanning during preparation and never waits on the window.

Only one DLL call can be active, including across a Render suspension.
No nesting, reentry, indirect callback into a DLL, or saved code addresses.
Control entries must be bounded and non-yielding. A suspended Render entry
pins the entire window, even against a call to the same module. A feature
with both contexts must use short non-yielding drawing chunks that return
before a checkpoint, or handle `busy` in Forth without losing input. No
note release, panic, persistence fence or recovery path may require a DLL.
Missing or incompatible modules disable the feature or select its declared
fallback before interaction starts. A hardware fault uses native recovery.

## Rendering without a second UI

Control admits a view only when the runtime offers the free frame token.
Write one compact projection: generation, page/selection, semantic parameter
values and labels, toast/volume timestamps, relevant layer and transport
summary. Use a union for mutually exclusive pages. Do **not** copy `st`,
the event list or the framebuffer. A large editor needs a bounded visible
window tagged with the engine revision; skip it on an inconsistent read.
Render samples audio visualization at the established frame boundary,
including the private 512-sample PIP scope when needed. Never mix a new
instrument snapshot with an old selection. Snapshot transport inputs too;
the new transport word cannot keep reading live `seq` and `page`.

The parent `screen.frame` has its **own small frame**, separate from
`ArtFrames`. At `sound-draw`, park it, run one prepared stock/custom leaf
on the existing reusable art frame, return, then optionally draw the overlay
using that same leaf space. The leaf cannot call the parent or another
overlay. Transport can reuse the leaf frame only after it returns. Save
and restore graphics mode, origin, dim and poll hooks at leaf boundaries.
No additional FreeRTOS task, second art workspace or third surface.

Render owns `closed → preparing → ready → drawing → retiring → closed`.
Reserve code, persistent cells and native window during preparation;
initialize once per selection. A selection change during preparation
invalidates it. A change during drawing lets the continuation **finish
once**, suppresses stale cues after the cut, discards the frame and only
then releases the session. A→B→A still changes generation. Recheck at LCD
submission as well as draw completion. Do not invalidate every frame on
continuous knob motion; the next view carries fresh values. Preserve RNG
progression, `fresh`, visual time, HAUNT fog, palettes, dithering and the
existing two dedicated DMA bands. Keep artwork clocks independent of input.

## Projects and the future musical model

Control owns `closed → entering → browsing → confirming → submitting →
waiting → leaving`. Release suppression spans both entry and exit. Confirm
by **operation and slot**, invalidate on movement, cancel, expiry or changed
slot generation. Preserve the three-second window and immediate save to an
empty slot. A busy engine cannot authorize a destructive operation. Storage
revalidates eligibility at acceptance. A durable load blocks every autosave
until native quiesce/restart, even if Control fails before seeing the result.
Increment the slot revision on logical replacement or deletion, not when
GC merely relocates the same bytes. Compare elapsed milliseconds unsigned:
3000 still confirms, 3001 expires. Even a turn clamped at slot 1 or 32
invalidates confirmation.

On acceptance copy the operation, slot and ticket out of the browser and
retire its arena. The root retains the release gate and `SAVING` display
while the independent request is pending. A reserved COPY that could not
capture immediately has **not** posted a write. Recheck eligibility on the
16 ms admission cadence; cancel if playback intervened. Once posted, do
not submit again; process completions independently of the admission timer.

Keep the native single capture image and [comparison protocol](../app/rtos/storage.h).
Interrupted capture is `retry`, not success. A changed image stays dirty;
an interrupted comparison is unknown and must be repeated. A COPY can
publish current work durably yet fail to publish the slot: report both,
never claim the project was saved. Preserve the 350 ms admission interval,
state debounce, explicit SAVE, low-space retry and one save opportunity
between GC victims. Forth requests maintenance; native code enforces pending
reclaim priority, reserves, 250 ms quiet recheck, irreversible erase fences
and root-last publication. A stale completion cannot clear a later edit.

**Do not change the song format to move the application.** Retain `G1W1`,
the optional sound ID, `H1H1`, `H1LP`, `H1SG`, work and 32 slots. Preserve
unknown valid resources including factory archives. UI session cells and
PCs are never serialized. Restore by semantic identity, not browser index.

The next musical architecture should expose `track`, `note`, `viewport`,
`selection` and `section` to Forth, not separate LOOP and STEP byte arrays.
LOOP remains the real-time recorder. STEP becomes a grid **view and editor**
over the same performance; changing zoom or opening a grid cannot quantize
or discard off-grid notes. SONG sequences selections of stable track IDs,
not copies of note lists or preset positions. A sound, a track and a voice
are three different identities.

This is a separate format decision: today 2,048 LOOP events, 64 × 8 STEP
slots and 16 layers have distinct semantics. Don't silently identify a
layer with a track or flatten a song. Prototype a native indexed event store
and bounded window reads against dense and sparse projects. Prove duration,
overlap, sustain, velocity, microtiming, tempo, layer settings, selection
changes, note-off behavior at section boundaries and lossless import in
Companion before changing persistence. Until then expose the two legacy
views honestly. Forth owns editing intent; the audio clock never traverses
an interpreted song or waits for a screen.

## Faults and non-negotiable native paths

| Failure | Required response |
|---|---|
| System ABI, CRC, resource or boot validation fails | do not enter application; native read-only recovery with an independent display, backup and updater |
| Control trap, invalid service use or exceeded bound | latch first fault, stop application dispatch, cut notes, cancel new requests, fence workers and enter recovery; no implicit save or replay |
| One bad display or extension | retire safely, fall back to resident name/still, keep playing; no per-frame retry |
| Render root fails | discard token, restore drawing state, disable compositor, use native minimal status until explicit restart |
| Flash interruption or unrecognized volume | honor durable recovery intent or remain read-only; never autosave defaults over it |
| Lost USB/TRS data or queue overflow | native source accounting and panic cut before more application events; expose counters |

Native recovery must work with **zero usable Forth bytes**. Keep the SPL,
OTA checks, boot-failure accounting, watchdog, backup protocol and minimal
error path outside application modules. Don't attempt to unwind arbitrary
native extension code after a CPU fault; use the existing crash/reboot path.
Never write a crash report through a possibly damaged project filesystem.
The tail staging experiment remains independent of this architecture.

## Alternatives deliberately rejected

* **More tiny callbacks:** easy to validate, but duplicates sequencing in
  C and Forth and pays for a wrapper and VM entry per question.
* **A Forth OS or interpreter in audio:** buys no musical feature and puts
  hard deadlines, recovery and driver ownership in the wrong failure domain.
* **One shared VM with a lock:** a suspended drawing would hold up key
  releases. Two complete VMs or a task per page waste SRAM instead.
* **A command list for every pixel operation:** duplicates frame data,
  delays cues and creates unbounded queues. Compose directly in Render.
* **A permanent duplicate C application:** useful as a temporary test oracle,
  eventually a second specification. Keep a minimal native rescue interface
  and golden traces, not two competing implementations of musical behavior.
