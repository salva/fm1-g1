# USB file browsing (experimental, map 4)

The optional MTP interface presents **one read-only store** alongside
USB MIDI and ten-channel recording. It is for copying the last committed
version of a file. Changes still in RAM may not be visible until saved.
Use G1 Companion for editing, full backups, updates and repartitioning.

MTP decodes the stored 60-bit G1FS identity. The global namespace includes
custom names as well as the application names below. Older numeric
records acquire the equivalent identity at mount. File contents retain
the original G1W1 header where applicable.

| Legacy key | G1FS name | Contents |
|---|---|---|
| 0 | `work.g1` | Last persisted work |
| 1–32 | `01.g1` … `32.g1` | Saved project slots |
| 33 | `settings.cf` | Panel settings |
| 34 | `factory.bi` | Archived factory sector, if present |

Empty slots and deleted records are absent. An erased factory sector
doesn't produce a file. There are no generated exports. With [GFX1](GFX1.md)
drawers enabled, the device exposes the recorded hierarchy as standard
MTP associations:

- `Projects/`: persisted work, saved slots and other user files.
- `System/`: buttons, policy and transport bytecode, settings and factory data.
- `Samples/`: raw sample banks (`.sm`).
- `Sounds/<instrument>/`: presets (`.pr`), JSON configurations (`.js`),
  Forth bytecode (`.bc`), Moon sources (`.fs`, `.c`) and its RAM module (`.pi`).

Copy files
locally before opening them if a client doesn't support streaming reads.
Older SYS2/SND2 builds show only the journal.

## Scheduling and consistency

The interface uses EP3 for bulk packets and EP2 IN for events. The
serial console uses those same endpoints and cannot be enabled together
with MTP. EP1 remains MIDI and EP4 remains USB audio. The interrupt side
handles USB packets, not filesystem work. Control advances the protocol
after the normal storage service on both kinds of input scan.

Storage reads at most one GFP1 fragment per request, checks the root ID
and copies at most 1,640 bytes into a dedicated buffer. No physical page
pointer survives GC. Each fragment leaves an admission turn for ordinary
work. A stalled USB reader cannot pin the worker or the autosave image.
The last fragment must pass length and CRC checks. If a file is replaced
during a transfer, refresh the listing and retry any interrupted copy.

## Developer checks

Run `sh tests/run_mtp.sh` from the firmware root on Linux with the BSP
checked out and `libmtp-dev` and `libusb-1.0-0-dev` installed. This uses
simulated USB endpoints; it does not operate a connected instrument.
`build/mtp-roundtrip IMAGE FIRST` also accepts a migrated one-file NOR
fixture (1 MiB) and its first writable sector, e.g. `0x6d`.
For musical regression testing, run `./build.sh --freertos --forth --host`
and then `python3 tests/mtp_music.py`. The test builds a second, private
host with a continuous MTP reader, including backpressure and reads
interrupted by autosave. It compares all ten recorded channels, muted
stems, outgoing MIDI and the exported LOOP to the normal host.

With the device toolchain, SDK and sound tree configured as in
[SOUNDS.md](SOUNDS.md), the opt-in build is:

```sh
G1_MTP=1 G1_DYNAMIC=1 G1_SOUNDS=build/sounds-v2 \
  ./build.sh --freertos --forth --release 0.2.0
```

The staged output is `build/freertos-forth-sounds-dynamic-mtp/app/build`.
The MTP profile selects `-Oz` for BSP unity, h1 and sound_library, `-Os`
for ui. Synthesis, graphics primitives and scheduler stay at `-O2`.
The build checks the first writable sector against `0x6d` for the
17-sound reference. `G1_MTP_MEASURE=1` permits an oversized experiment
for measurements only. The GFX1 profile has a separate sector limit and
selects `-Oz` for the scheduler, kernel tasks/list, artpath and ORBIT as well.
The regular map-4 build does not enable MTP.

Before release, check a physical composite device with standard clients:
enumerate and copy every present file, compare to the same committed
roots in a Companion snapshot, cancel and reconnect during transfer,
then repeat during USB recording, eight held voices, live MIDI releases
and autosave. Check actual audio continuity, input gaps, queue loss,
stack margins and frame timing. A simulated USB link cannot establish
physical bandwidth, operating-system binding or interrupt deadlines.
