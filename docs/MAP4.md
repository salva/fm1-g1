# Dynamic G1FS (experimental map 4)

See [USB file browsing](MTP.md) for the opt-in read-only MTP interface.

Set `G1_DYNAMIC=1` and `G1_SOUNDS` for a FreeRTOS Forth release. The
output `.g1update` is a template for G1 Companion. The application,
SYS2, [SND2](SOUNDS.md) and 1102-byte SDK trailer precede the first aligned writable
sector. GFP1 spans `[first, 0xe0)` and `[0xe5, 0xff)` in 4 KiB sectors.
The loader never installs the template SPL or overwrites the factory
sector. The five staging sectors are excluded from file storage.

Companion prepares the image from a checked snapshot. The RAM loader
validates the full transfer and source sector checksums before publishing
the retry receipt at `0xe4e00`. It writes the application directory last.
`python3 tests/migrate_loader.py JOB` replays the Companion job against
the BSP NOR harness and emits `JOB/emulated.bin`.

At mount, compare raw NOR with XIP before trusting the plaintext mapping.
Emulator 0.6.0 retains the original boundary at `0x93000`; on mismatch,
Storage uses raw reads below it. The resident SPL and power-loss recovery
on actual hardware remain unverified.

## Tail recovery experiment (simulation only)

Add `G1_TEST_TAIL=1` to the dynamic build. The separate `-tail-test`
directory produces a `.simulation` envelope rejected by Companion. The
test reports map 5 and uses `[first,0xFA)` for GFP1, `[0xFA,0xFF)` for
staging (crash history FC–FD, retry receipt `0xFEE00`, boot record
`0xFEF00`), then the untouched factory sector. Capacity is identical.

Run `python3 tests/tail_recovery.py JOB/emulated.bin` with a compacted
map 4 fixture with erased old staging and unused tail, same first sector,
and data in the first sector. This models an already converted unit, not
the initial transition. It puts a live GFP1 sector at E2, verifies the
files and a populated factory sentinel, and exercises six interrupted
writes. The NOR test enters the loader directly. The BSP's conventional
record cleanup scan stops at `0xFC000`; it does not establish that the
resident SPL sees `0xFEF00`. A real transition also needs a bridge: the
old app stages at E0–E4 and those sectors cannot be reclaimed while its
loader is active. Never stage over live tail pages on a map 4 unit.
