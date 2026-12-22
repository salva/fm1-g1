# G1 TODO

- [ ] Recover writable storage after the G1FS migration.
  The installed [GFX1 build](docs/GFX1.md) with PackBits uses four extra
  4 KiB sectors (141 → 137). Evaluate a better single filesystem-wide codec
  and verify the final linked image keeps the first writable sector at `0x6d`
  or earlier. Keep directly accessed audio samples raw and contiguous.
