# Named, contiguous flash files (map 4)

The named journal is implemented separately in [GFP1](G1FS.md).
The `G1_EXTENTS=1` profile replaces SYS2 and SND2 on the device with
immutable GFX1 files in the same namespace. The old volumes are compiler
intermediates only. Boot validates the directory against the JLFS application
length, resolves audio pointers and loads presets before starting the engine.
The movable journal then mounts with immutable names reserved.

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

## Build and verification

With the same toolchain and 17-sound Moon tree as the [MTP build](MTP.md):

```
G1_EXTENTS=1 G1_MTP=1 G1_DYNAMIC=1 G1_SOUNDS=build/sounds-v2 \
  ./build.sh --freertos --forth --release 0.2.0
out=build/freertos-forth-sounds-dynamic-mtp-gfx1/app/build
python3 tests/gfx1.py "$out"
python3 tests/mtp_extents.py "$out"
```

The packer first decodes legacy assets and checks the matched executable
and bytecode. The C reader independently verifies every logical byte.
The new files use only raw storage or PackBits, with no embedded SYS2,
SND2 or compressed JSON archive. The test also checks malformed streams,
flag combinations, padding, duplicate identities and invalid extents.

Build `436dc09`: 59 files, 164,750 logical bytes, 165,984 bytes including
the directory. The linked image is 444,888 bytes (first writable sector
`0x71`, 137 sectors). G1 Companion `dc78d06` accepts the `G1X4` template
and checks the original sound assets and namespace before migration.
The installed FM-1 passed full readback and Linux GIO downloaded all 59
files and the 6,620-byte work file byte-for-byte. The existing native UI,
engine, VM and platform services remain linked into the executable.
