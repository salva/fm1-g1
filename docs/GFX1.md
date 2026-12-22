# Named, contiguous flash files (host prototype)

The named journal is implemented separately in [GFP1](G1FS.md).
The GFX1 prototype measures replacing SYS2 and SND2 with immutable files
in that same namespace. The device still boots the two old volumes.

## Contract

The 64-bit little-endian word contains an 8.2 name in bits 0–59.
Compare only those bits, including across storage classes. The upper
four bits do not affect lookup:

| Bit | Meaning |
|---|---|
| 60 | Stored bytes use G1 PackBits; clear means raw |
| 61 | Program requires loading into RAM for execution |
| 62 | Stored bytes occupy a single stable, contiguous flash extent |
| 63 | Reserved, must be zero |

GFX1 requires bit 62. The movable journal rejects it. A contiguous file
always has a stored pointer. A **logical** pointer is available only
when bit 60 is clear. The pointer lifetime is the mounted image, not a
GC cycle. Stop all consumers before updating or replacing that image.
Only verified raw pointers are appropriate for the audio callback.
ADPCM is the audio format, independent of filesystem compression.
For RAM execution, loading and verifying bytes does not replace checking
the program ABI, permissions, destination, entry point and cache state.

The 20-byte header is `G1FSGFX1`, count, total length, CRC32 over all
bytes except the CRC word. Entries are sorted by masked identity, each
24 bytes: name/flags, offset, stored length, logical length, CRC32 of
logical bytes. Except the name, integers are little-endian u32. Data
starts immediately after the directory. Pad each file to four bytes
with zeros. Empty entries, gaps, overlaps and duplicate identities are
invalid. The C reader validates the complete mapping before publishing
it and reserves its names against subsequent journal publications.

## Capacity experiment

After the 17-sound [MTP build](MTP.md), run:

```
python3 tests/gfx1.py build/freertos-forth-sounds-dynamic-mtp/app/build
```

The packer first decodes legacy assets and checks the matched executable
and bytecode. The C reader independently verifies every logical byte.
The new files use only raw storage or PackBits, with no embedded SYS2,
SND2 or compressed JSON archive. The test also checks malformed streams,
flag combinations, padding, duplicate identities and invalid extents.

On the measured build: 59 files, 164,750 logical bytes, 165,984 bytes
including the directory. Using the existing 278,928-byte executable as
a **proxy**, the resulting 444,912 bytes exceed the 141-sector budget
by 16,224 bytes (first writable sector `0x71`, 137 sectors). The real
linked size will change with removal of legacy loaders, boot code,
application extraction and unified MTP enumeration. No device build or
update package uses GFX1 yet. Preserve independent geometry validation,
the recovery area and the autosave reserve before enabling it.
