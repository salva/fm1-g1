# Dynamic G1FS (experimental map 4)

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
