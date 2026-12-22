# Packed device RAM: e2cf5a3

Run from the repository root with GNU readelf and the unstripped reference:

```sh
python3 tools/forth_ram.py build/arena-e2cf5a3/device/g1.elf
python3 tools/forth_ram.py build/freertos-forth-sounds-dynamic/app/build/g1.elf
```

Reference SHA-256 `f1cab3e8e29196baf6665cbf2476b9044be882bc4c22328222cee9b0d09cb3f8`;
candidate `f1c811c2bb5bc26f5a553042c6e09f5cc6fb5bef0707bcd0bff9de1a0f058a33`.
The complete RAM listings matched byte for byte. The second path is a
mutable build output; recheck declarations when the image changes.

## Address accounting

`base/device/app_packed.ld` defines the budget from `_sram_start` to
`_sram_end`. Occupied space ends at `_pool_end`. Addresses below are VMAs.

| Start | Allocation | Bytes |
|---|---|---:|
| 01c00000 | .ram_text | 5,612 |
| 01c015ec | gap | 20 |
| 01c01600 | .sound_code | 2,048 |
| 01c01e00 | .data | 368 |
| 01c01f70 | gap | 16 |
| 01c01f80 | .bss | 125,784 |
| 01c20ad8 | .pool | 294,192 |
| 01c68808 | free to 01c74000 | 47,096 |

**428,040 occupied + 47,096 free = 475,136 bytes.** CPU0 stack/guard
reservations at `01c74000..01c7c000` are outside this budget. Separate
`.noinit` at `01c7c000` holds 520 bytes of retained runtime state (crash,
panel, boot, debug, watchdog, CPU1 bar and stack diagnostics).

`-SW` supplies section extents and section alignment. `-sW` supplies symbol
extents. The tool splits sections at every endpoint and charges each interval
once. `.L_MergedGlobals*` are containers, even when exactly coextensive with
a member. Multiple non-container names on an interval would be listed and
charged once as `alias/overlap` (none here). Do not sum listing rows.
One assembly allocation needs zero-size boundary labels: `fm1_cpu1.S:24–32`
under `base/bsp/chip/` reserves 2,816 user + 256 exception bytes between
`01c14da0`, `01c158a0` and `01c159a0`. The tool includes both in runtime.

`actual` is the largest power of two dividing this address; `explicit`
is a verified source alignment directive in bytes. For example `sound_window`
lands on 512 but requests 32, `stacks` lands on 32 but requests 8, and
`bands` lands on and requests 4. `?` means unverified, including natural
type and peripheral constraints. Neither placement nor section alignment
establishes a member's required alignment.

## Ownership and concurrent use

These are static allocations. Pins below describe uses that prevent reuse;
they are not measured high-water marks or proof of a minimum viable size.

| Class | Charged bytes | Evidence and lifetime |
|---|---:|---|
| platform | 34,321 | BSP and device services, including CPU1, USB, MIDI, OTA, flash and interrupt state |
| rtos | 23,296 | `app/rtos/{scheduler.c,kernel/tasks.c}` worker stacks, task records and scheduler state |
| storage | 36,116 | FS, work capture, settings restore, SONG serialization, dirty and save tracking |
| comms | 862 | `app/g1.h` snapshot and `app/comms.h` export/incoming state across link progress |
| control | 124 | Input scan, annunciation history, USB retry, control task state and `core/h1.c` options |
| metrics | 52 | `app/app.c` sent and performance counters accumulated across frames and audio blocks |
| frame | 96,930 | `core/gfx.c` draw/previous pair (57,664) and pointers, `core/ui.c` queued tiles, `app/display.h` two bands (15,360), `base/device/{gfx,lcd}.c` canvas and fill buffer. Preserve previous for comparisons and each in-flight band through LCD completion. |
| engine | 215,335 | `core/synth.c` live LOOP (16,396), state (3,344), voice lines (65,536), voices, tables, queues and block history; `core/fx.c` echo/reverb (65,536 + 48,024); instrument DSP and `app/app.c` master gain. Audio continues while workers yield. |
| sound | 2,064 | Sound library roots and native executable window, live through extension calls |
| panel | 1,168 | Resident Forth panel programs and validity tags |
| art | 16,733 | Art files, VM, custom display session, native visual state and render callbacks |
| ui | 602 | `core/ui.c` interaction, presentation, timers and shared snapshots across input and draw |
| container-only | 22 | No named member covers these bytes |
| unnamed | 379 | In-section holes, including possible alignment fill |
| padding | 36 | Two inter-section gaps |

* `app/rtos/scheduler.c:27–45` allocates 22,568 bytes for idle, LCD,
  Storage, Comms and Render stacks with guards, plus separate TCBs.
  Suspended tasks retain their frames. Control borrows the live main stack.
  CPU1 stacks and mailbox, RAM flash/clock routines, `abuf`, USB audio
  ring and endpoint buffers have independent hardware or service users.
* `app/work.h:4–12` and `app/rtos/storage.h` keep a 22,600-byte capture
  through asynchronous storage while live edits continue. `core/h1.c`
  has separate SONG serialization scratch. `app/g1fs.h:66–86` holds
  `fs` (5,856) and `fs_io` (5,128): rolling NOR views, comparisons and
  root snapshots can coexist with that capture.
* `app/g1fs_system.h:96–117` reserves 521 + 197 + 447 resident bytes
  and three one-byte validity tags. `core/art.h:83–95` overlays alternative
  art pairs within 11,560 bytes; the active state prefix and its decoded
  file coexist. Preserve both, `art_frames` (1,196) and path scratch across
  suspended use. `core/sound_library.c` maintains separate display cells
  and code (1,120) and the executable `sound_window` (2,048, runtime).
  Display ownership can differ from current audio selection.

## Source audit

The 794 previously unresolved records in `0d66c21` reconcile as follows.
Counts include compiler fragments individually, not their parent containers.

| Origin | Records | Bytes |
|---|---:|---:|
| `base/device/unity.c` locals | 189 | 1,853 |
| `core/inst_*.c` locals | 347 | 2,348 |
| Other local units | 246 | 1,737 |
| Globals | 12 | 85 |
| **Resolved** | **794** | **6,023** |

Both reports now have **zero unresolved symbols**. The 888 non-container
records include eight `.noinit` objects and one synthesized CPU1 stack
range. The 44 merged containers are listed separately. The 379 unnamed,
22 container-only and 36 inter-section bytes remain charged; no source
ownership is inferred for holes.

* `tools/forth_ram.py` keys locals by `FILE` and declaration name, removing
  only a trailing numeric fragment suffix for lookup. `UNITS` covers locals
  in single-domain units, including synth, FX and scheduler. In `core/h1.c`
  the locals are SONG scratch and saved/given markers (`:53`, `:316`, `:343`);
  the global `opt` (`:46`) belongs to Control. `core/ui.c:136–205` mixes
  interaction, art hooks, transfer and persistence state, so these names
  are assigned individually. `seq` is a shared snapshot, not an engine buffer.
* Unity locals use explicit declaration paths. `tx` is the band transfer
  record (`app/display.h:28–37`), `usb` the device state (`base/bsp/chip/usb.c:365`),
  `ota_session.parm` the 112-byte local static (`ota.c:461`).
  `app/app.c:359–375` restores `saved_panel`; `:454–456` applies `gain_now`
  to audio. `tools/dynamic.py:49–57` inserts `g1_floor` into staged unity.
  `base/tools/build.py:879` names `FELUCCA_USB_SERIAL_FN`, explaining
  `fm1_usb_serial.sn` at `base/device/plat_fm1.c:472–474`.
* Each of the 16 instrument units has separate audio and visual lists.
  For instance `core/inst_bonk.c:65–66,183–185` separates `K`/`hat_gen`
  from visual `jit`; `core/inst_twang.c:48–49,209–212` separates `T`/`dc_y`
  from `motion`. `core/inst_ink.c:63,127` writes `ink_pitch` in DSP and
  reads it for drawing; charge the producer once and preserve both uses.
* Globals use explicit definitions, never the preceding ELF `FILE`:
  `core/synth.c:15,144,238,725` defines `eng_rng`, `eng_midi_fn`,
  `eng_bend`, `eng_wheel`, `songp`; `core/gfx.c:15` defines `g_poll_fn`;
  `core/ui.c:1609` defines `art_cancelled`. The remaining five are `opt`
  above, `pxCurrentTCB` (`app/rtos/kernel/tasks.c:333`), `lock_max` and
  `lock_from` (`base/device/plat_lock.c:15`), and `clock_fix`
  (`base/device/main_fm1.c:30`).

Unmapped records print `unresolved` and fail the command. Classification
identifies an allocation's domain, not every writer or a safe overlay.
