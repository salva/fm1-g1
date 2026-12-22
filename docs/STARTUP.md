# Forth startup (experimental G1I4)

`G1_INIT=1` adds an editable [startup.fs](../core/forth/startup.fs) to
the map-4 boot contract. The file is ordinary GFP1 source, not a bytecode
cache or a fallback embedded in the application. The kernel looks it up
by its 60-bit name without consulting a drawer path. Changing a reference
requires editing the referring program. No inode or binding manifest.

## What executes

The BSP establishes flash access and recovery. Before enabling DSP or
audio it checks the boot guard, the `G1INIT01` marker, GFX1 and GFP1,
then interprets the single source fragment into a launch plan. It binds
programs against the target's native word tables and CRCs, checks direct
sample access and validates the sound list. Only then does `app_init`
dispatch the service words in source order. The CPU1 DSP enable window,
interrupts, physical USB, scheduling and recovery remain kernel services.
The project is restored before audio. Animation loading stays lazy.

This is a small Forth dialect, separate from the drawing VM. Whitespace
separates tokens; `\` starts a line comment. `: name ... ;` defines a word
using previously defined words. Quoted 8.2 names push one packed value;
`program`, `preset`, `mixed` and `drums` consume it. A maximum of eight
definitions, eight return addresses, one data cell, 512 tokens including
expansion and 1,639 source bytes bound execution. No arbitrary memory
access, recursion, loops or native addresses.

The three panel and sixteen drawing programs still use **ordered ABI
slots**. Supply all 17 distinct presets in any desired browser order.
The saved project references musical identities independently of menu order.
After binding both sample banks and all programs, call `engine`, optionally
`midi-out` and/or `stems`, then `project ui`. Omitting the optional words
disables the corresponding callbacks, not MIDI input or USB enumeration.
Try swapping `"cozy.pr"` and `"plunk.pr"` and deleting the `midi-out stems`
line. No recompilation of the firmware is required.

Missing or invalid startup, binding failure or a failed prior boot selects
the BSP safe loop. It has no application, audio, autosave or scheduler.
The loop services G1 snapshots synchronously and retains OTA recovery.
PLAY retries, REC selects chip update mode. A damaged project discovered
later by the existing project loader still selects read-only operation.
Hardware USB recovery needs physical qualification.

## Reproduce offline

Use the [GFX1](GFX1.md) toolchain and environment. From G1:

```sh
G1_INIT=1 G1_EXTENTS=1 G1_MTP=1 G1_DYNAMIC=1 G1_SOUNDS=build/sounds-v2 \
  ./build.sh --freertos --forth --release 0.2.0
cc -std=c99 -O1 -fsanitize=address,undefined -no-pie tests/startup.c -o build/startup-san
build/startup-san
b=build/freertos-forth-sounds-dynamic-mtp-gfx1-init/app/build
../g1-companion/g1-companion plan "$b/g1-0.2.0.g1update" "$BACKUP" build/init-job \
  --startup core/forth/startup.fs
python3 tests/migrate_loader.py build/init-job
python3 tests/startup_boot.py build/init-job "$b" build/normal
python3 tests/startup_boot.py build/init-job "$b" build/missing broken
```

Use new directories for each run. The emulator test uses the PLUNK project
from the installed G1D4 fixture and `fm1-live` 0.6.0. Repeat with the edited
source described above and `edited` mode. On conversion Companion refuses
a pre-existing unrelated `startup.fs`. Later plans preserve it unless an
explicit replacement is supplied. Extract with `g1-companion startup
BACKUP.zip OUTPUT.fs`. Updates use a full migration, not an MTP write.

## Measured on the G1D4 PLUNK fixture

Build `C41A04CA`: 444,952 bytes (+2,208), 435,424 bytes linked SRAM
(+336), 137 writable sectors, 1,898 free pages after conversion (−6).
This leaves only 120 aligned executable bytes before losing a sector.
Linked SRAM is not a measurement of peak stack use.

Strict emulator, 2,700 ms, eight notes, one warmup and three measured
runs per build in alternating order. All measured runs were identical
within each build. Reference → G1I4: 25 → 24 frames, mean drawing time
per frame 56,031.8 → 56,191.2 µs (+0.28%), max input gap 6,046 → 5,681 µs,
peak audio 2,393 → 2,411 µs. No starvation or event overflow. The edited
run restored PLUNK at index 0 instead of 16 with both output callbacks
unset. Missing ROOT and a valid journal naming absent bytecode both
entered recovery for 6.5 s with no application frames or journal changes.
The loader replay rejected stale/corrupt input and resumed six cuts.
These tests do not establish all-preset timing or physical USB behavior.

## Physical deployment, 2026-12-22

Installed `C41A04CA` from G1D4 using Companion `49d4a70`. The first
automatic post-reboot dump reported busy. Retried only `g1-core dump`
and `g1-companion verify`. All 256 sectors of the readback matched the
replay, including SPL and factory data. SHA-256:

- G1I4 template: `4e296088acbc34d98e6465446aa6f122ebe6f581f771434f7d38e8b179985af5`
- Migration job: `5dae7d75993080eef74b7a33fc6e4da93a9c1e09167f18477896974a9e5c0d6a`
- Installed flash: `0f6d61f1a0cd9be633b831952724652a46d9848495d8a9ad4f653be80948910b`

The device reported PLUNK and no saved crashes. GIO retrieved 61 files
in 21 drawers (172,521 logical bytes). All original files matched the
previous physical copy; `Projects/startup.fs` matched the source. During
the transfer check, a USB MIDI note and release yielded a 132,300-frame
capture at 44,100 Hz, 10 channels S16_LE, signal on master and channels
9–10. This was a short smoke test, not sustained timing qualification.
The physical safe loop and power-interruption recovery remain untested.
The local Companion recovery directory is `backups/init-20261222-221420/`.

## Scope of this step

The current 59 GFX1 files and DRW1 hierarchy are still fixed. G1I4 makes
startup policy writable; it does not finish migrating application assets or
the native UI into editable files. Next: replace DRW1 with rotating packed
metadata for **all** drawers, use names for files and compact drawer numbers
for placement, qualify relocatable sample extents, and replace build-bound
program checks with verified ABI-aware loading. Filesystem integrity should
not require knowledge of instrument dependencies or a factory inventory.
