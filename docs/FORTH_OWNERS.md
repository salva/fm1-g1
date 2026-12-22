# Packed device RAM: e2cf5a3

Run from the repository root with GNU readelf and the unstripped reference:

```sh
python3 tools/forth_ram.py build/arena-e2cf5a3/device/g1.elf
```

ELF SHA-256 `f1cab3e8e29196baf6665cbf2476b9044be882bc4c22328222cee9b0d09cb3f8`.
The listing is the per-symbol inventory. Source mappings are specific to
this build; recheck declarations before applying them to a changed image.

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
| runtime | 94,808 | Hardware, RTOS, native services, storage and executable window; details below |
| frame | 96,676 | `core/gfx.c` draw/previous pair (57,664) and pointers, `core/ui.c` queued tiles, `app/display.h` two bands (15,360), `base/device/{gfx,lcd}.c` canvas and fill buffer. Preserve previous for comparisons and each in-flight band through LCD completion. |
| engine | 213,624 | `core/synth.c` live LOOP (16,396), state (3,344), voice lines (65,536), voices, tables, queues and block history; `core/fx.c` echo/reverb (65,536 + 48,024); `core/inst_pip.c` wavetable. Audio continues while workers yield. |
| panel/art | 16,472 | Existing Forth files, VM, display state and associated native UI/art work; details below |
| unresolved | 6,023 | 794 named symbols, largest 112 bytes |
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

For the open list filter output with `grep ' unresolved '`. Examples include
`ota_session.parm`, `usb`, `jit`, `motion` and `tx`. A local ELF `FILE`
hint such as `base/device/unity.c` is not a writer or lifetime assignment.
Keep all unknown bytes charged. This inventory does not resolve field-level
writers or establish safe overlays for migration.
