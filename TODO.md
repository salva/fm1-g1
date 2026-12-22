# G1 TODO

- [ ] Preserve writable storage when moving all non-kernel assets into G1FS.
  The [GFX1 prototype](docs/GFX1.md) with PackBits projects a loss of four
  4 KiB sectors (141 → 137). Evaluate a better single filesystem-wide codec
  and verify the final linked image keeps the first writable sector at `0x6d`
  or earlier. Keep directly accessed audio samples raw and contiguous.
