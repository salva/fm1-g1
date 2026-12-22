# Forth owns application RAM

Target contract for the [Forth application](FORTH_APPLICATION.md), not a
description of today's linker map. **Fixed address, stable lifetime and
permanently reserved capacity are different properties.** A module can need
the first without the third. A DMA transfer needs the second until completion.

## What to take from Forth

In traditional Forth, `CREATE table 64 CELLS ALLOT` claims space in the
dictionary's data area. `HERE` gives the next data-space address, `ALIGN`
aligns it and `ALLOT` advances it by bytes. `CREATE` defines a word for
the data; `ALLOT` does not initialize it. This is very cheap but normally
last-in, first-out to reclaim. It is not a general heap. A dictionary
`MARKER` can also forget later definitions, which is not appropriate for
live G1 code. The optional Memory-Allocation word set provides `ALLOCATE`,
`FREE` and `RESIZE` for independent lifetimes. Data and return stacks hold
short-lived operands and call state, not objects retained by a worker.

G1 has no writable runtime dictionary. Keep code and immutable descriptors
in flash, and implement the data-space idea as **regions owned by Forth**.
One backing store, **one private arena per running Forth program instance**,
simple linear allocation inside each arena. Do not rewind a global `HERE` across a suspended Render or
Storage call. Do not introduce a tracing garbage collector or allocate
individual notes, events, widgets or frames.

## Physical memory

* Keep fixed application storage only for the rotating framebuffers and
  sound effects/tables that require it. Prefer XIP for immutable tables
  where measured audio timing permits. No reason to copy a table into RAM
  just because it has a fixed size.
* Account separately for the irreducible native base: RAM-resident flash
  routines, bootstrap and recovery, live stacks and guards, hardware state,
  interrupt-safe engine state and minimal allocator metadata. A stack
  cannot free itself; recovery must start without a working interpreter.
  Measure these bytes, justify each symbol and limit stack sizes by tested
  high-water marks plus margin. A subsystem name is not an exemption.
* Give the remaining usable span to Forth using linker bounds, **not** an
  additional fixed `heap[N]` on top of existing feature buffers. Place it
  immediately after `.ram_text` with the required alignment; pack other
  non-movable sections outside it. Preserve the platform spare and guards.
  Verify the memory map, boot copy/clear ranges and SRAM accounting together.
* `resident` means acquired at boot and pinned while needed. `dedicated`
  means exclusive use during a lease. Neither implies a fixed C array.
  For instance, allocate both 240 × 16 RGB565 bands on LCD service open,
  keep them independent through all DMA completions and release only after
  fencing and closing the service. They still cost 15,360 B while active.

## An arena follows an instance, not a file

Opening a program creates a fresh arena and a generation. It costs only
its actual grant, possibly zero bytes for a stateless word. An ordinary
colon definition is a call, not a new program. A library word uses its
caller's arena and cannot retain the caller's references. Two instances
of one display may share validated immutable code, never mutable cells.
No arena exists merely because a file is installed.

| Instance | Lifetime |
|---|---|
| Control root | boot to shutdown; persistent interaction state only |
| Screen compositor | display service open to close |
| Project browser or editor | enter to leave, including cancelled entry |
| Sound display and optional overlay | separate child arenas per selection, not per frame |
| Short-lived tool | invocation through completion or cancellation |

A scene is a group of grants, not a shared writable arena. Pack its
independently bounded children into one extent when they retire together.
If a child can restart independently, give it an independently reclaimable
grant. Keep shared code under the loader's ownership, with one lease per
user. A caller may pass values, immutable views or explicitly borrowed
slices; it cannot free another program's memory. Pass worker data by copy
or transfer a separately owned service grant, not by retaining arbitrary
application pointers. In particular a pending SAVE must not retain an
entire closed editor.

```text
new → opening → active → closing → drained → released
         └── failure ──────┘
```

The supervisor owns teardown, not the program. Normal exit, replacement,
failed initialization, cancellation and VM traps converge on one idempotent
close path. Stop dispatch, invalidate external handles, cancel children,
finish or cancel outstanding work, then release children before parents.
An optional close word may perform domain cleanup on normal exit; **no
Forth finalizer is needed to free memory**. Skip it on VM failure. Track
every grant, code lease and borrow at acquisition, before exposing it to
the program. Reject ownership cycles; only the supervisor can issue pins,
and every pin has a named completion or cancellation fence.

Whole-arena reclamation prevents forgotten individual frees. It does not
prevent a permanently growing root or a worker stuck holding a pin. Seal
root layouts too, put temporary features in children, and report closing
owners and outstanding pins with age. A timeout is a fault, never permission
to reuse memory still visible to DMA or a suspended native call.

## Ownership and placement

Forth defines the region vocabulary, layouts, admission policy and teardown.
Native code exposes bounded storage, checked access, pinning and hardware
permission operations. The boot stub must be able to establish the first
Control code image and VM stacks before any Forth allocation word can run.
Bootstrap consumes the compiler's checked layout from the same pool, then
hands its accounting to Forth. Do not maintain a second application heap.

```text
low address immediately after RAM code                     high address
| current scene → |        free         | ← service leases | boot roots |
| DLL? | state | bytecode | scratch |        (illustrative, not partitions)
```

1. The native supervisor on the Control task is the single writer of the
   region ledger. Forth chooses layouts and requests lifetimes, but a
   trapped VM cannot be responsible for executing teardown. Open/close requests
   from Render and services complete through their mailboxes. Never wait
   for Render from a scan. A cancellation or fence can drain and release
   already granted leases without needing another normal application turn.
2. The scene grows from the low end. A DLL, if any, occupies the first
   aligned bytes. This keeps one link address and the PC guard contiguous
   with RAM code. Disable execution before reuse as data. With no DLL the
   **same bytes** hold Forth data. Do not make arbitrary pool pages executable.
3. Boot allocations are packed from the top. Independent service regions
   use the highest fitting gap below them. Track live intervals in a
   bounded, sorted ledger; gaps are implicit, so releasing adjacent leases
   automatically coalesces space. Bound the number of records by the verified
   concurrent owner graph, not the number of sounds or files. Search only
   at lifetime transitions. Never move a live region.
4. Within each grant, its owner advances a local aligned cursor during
   initialization. The compiler folds constant offsets. Check alignment,
   multiplication, padding and remaining length before advancing. Zero
   mutable cells explicitly. Seal the layout before dispatch. Ordinary
   reads/writes take no allocator lock. Use already sized stack frames and
   scratch while running; no `ALLOCATE`, resize or decompression per scan,
   note, audio block or frame.
5. References are typed `(region, generation, offset)` handles or verified
   lexical fields. Only native adapters may borrow a physical address.
   Pins survive worker handoff, VM suspension, storage completion and DMA.
   Give each borrow its own single-use identity. If two workers hold A and
   B, a duplicate completion of A must never consume B, even after the
   pin slot has been reused. Refuse acquisition before identity wrap.
   Close rejects new borrows, waits asynchronously for the last return,
   invalidates the generation and returns the interval. No handle escapes
   to a longer-lived object without an explicit pin. A failed initialization
   unwinds the partial grant without publishing it.

Illustrative G1 dialect, **not** standard Forth or implemented syntax:

```forth
: editor.open ( visible-rows -- )
    \ A checked grant has already been sized from the view description.
    cells allot-zeroed rows!
    2 cells allot-zeroed selection!
    seal-region
;

: editor.draw ( -- )
    rows@ selection@ paint-grid
;

\ No FREE or mandatory close word. Leaving the editor retires its arena.
```

`rows!` and `selection!` store typed references in this session's own
descriptor. The host checks stack effects, bounds and legal phases. No
raw Forth address arithmetic, unbounded dictionary growth or individual
`FREE` calls inside a session. The region API is useful even if the host
precomputes every field offset.

## Lifetime map and migration

| Existing reservation or consumer | Target lifetime and release condition |
|---|---|
| Panel bytecode and VM frames | boot contract, sized from linked roots and maximum simultaneously live stacks |
| `sound_window[512]` | zero bytes without a DLL; otherwise aligned actual unpacked length until last native return and PC guard revocation |
| `ArtStorage`, custom 1,024-byte program and 24 cells | selected scene only; stock state + selected code + actual overlay code/cells if both run; release after continuation ends |
| Project modal, view and dynamic text | modal or outstanding frame; completion ticket outlives the modal if necessary |
| `work_image` (22,600 B today) | acquire before capture from checked lengths, pin through write and comparison, release after acknowledgment or cancellation |
| `fs_io` raw fallback (5,128 B today) | mount probe followed by a lease only if the raw path is actually required; retain through outstanding reads |
| Recorder, engine queues and live audio work | prepare before arming audio; pin while playing or recording, release only after native quiescence. Never grow on note-on |
| Export and optional tools | operation lifetime; reuse capture storage only if mutually exclusive by protocol, not by assumption |

Moving a symbol out of `.bss` **is not a saving** if the lease is always
live. Track peak simultaneous demand. For variable recordings, pre-admit
the complete promised recording capacity; never shorten a take to open
a menu. A capture whose lengths change during preparation must retry
without writing past its grant. If a failed save retains its image for
comparison, that image is still live.

## Admission, failure and evidence

Compute each legal simultaneous combination including transitions, alignment,
metadata, active stacks, decoder scratch, LCD, audio, maximum project capture
and raw fallback. Use the maximum of exclusive lifetimes and the sum of
overlapping ones. Verify placement as well as total bytes: a large free
sum does not imply a sufficiently large gap at the DLL address. Companion
checks the package against the target memory contract before installation;
the device rechecks actual grants. Protect mandatory future operations by
testing their placement on a copy of the proposed ledger, not by leaving
per-feature arrays permanently idle. Optional leases must not invalidate
those guarantees.

On pressure, retire idle optional sessions, use a smaller declared view or
decline the new tool. Keep notes, input, active project and recovery viable.
Never compact live native code, steal a worker buffer or double-allocate a
scene during a switch. A transition that requires retirement first uses
the boot-resident minimal view until the new selection is ready.

Report fixed bytes, pinned bytes by owner, current/peak committed bytes,
largest free interval, low-end contiguous space, alignment waste and failed
grants. Test both release orders for independent leases, stale handles,
failed initialization at each allocation, no-DLL → DLL → no-DLL reuse,
switches at suspended calls, concurrent SAVE/GC, two instances sharing
code, repeated close, parent cancellation during child initialization,
traps without cleanup and low-memory recovery. Require return to the same
live set, pin counts and free intervals after every completed cycle.
