# Separating the kernel and installed files

Experimental work on `more-forth`. The reference is G1I4 `2cac210`,
Companion `e8441a9`, `--freertos --forth --release 0.2.0`, dynamic map 4,
G1_INIT, G1_EXTENTS, G1_MTP, adaptive XQ and `build/sounds-v2`. Keep the
original image, ELF and NOR replay outside the candidate build directory.
The first experiment changes placement, not UI behavior.

| Reference | Measurement |
|---|---:|
| Executable / marker / embedded GFX1 | 278704 / 8 / 166240 B |
| Linked SRAM | 435424 B |
| First GFP1 sector / usable sectors | 0x71 / 137 |
| PLUNK strict 2700 ms, 8 notes | 24 frames, 56191.2 µs mean draw |
| Longest scan / audio block | 5681 / 2411 µs |

Reference update SHA256:
`4e296088acbc34d98e6465446aa6f122ebe6f581f771434f7d38e8b179985af5`.
The 59-file volume has the same logical bytes on the PLUNK fixture and
the populated device (22 numbered projects, work and startup). Neither
fixture is a factory reset image.

## Boundaries

* The resident side supplies boot, recovery, storage integrity, hardware
  drivers, scheduling, VM services, real-time voice/timing and native
  drawing primitives. No file I/O or relocation in an audio callback.
* Launch order and application references belong to `startup.fs` and its
  programs. Retain the current verified program ABI and reject incompatible
  code. A missing dependency must not trigger installation of defaults.
* First separate the existing packed files from the SDK application. The
  loader publishes the SDK directory last. Keep mapped files pinned until
  restart; the storage write floor must exclude all mapped bytes.
* Then replace fixed drawer associations with one mutable catalogue. Keep
  the global 60-bit key independent of compact parent numbers. Transactions
  must publish a complete graph, without cycles, dangling references,
  name collisions or fallback to a factory tree. Rotate catalogue pages,
  retain sharing and protect active readers. A work autosave must not
  rewrite the catalogue of unrelated applications.
* Further cuts need measured costs: decoder tables and sample descriptors,
  instrument-specific native drawing helpers, application logic. Moving
  bytes out of the executable does not by itself reclaim flash. Check
  physical sectors, stack high water and real audio/render traces.

## Gates

Keep the reference build selectable. Run Companion snapshot planning,
loader replay with cut recovery and full logical comparisons before boot.
Use strict simulation for normal boot, edited startup, missing startup
and damaged dependencies. Compare alternating warmed runs of the same
workload, requiring ≤8 ms input, zero starvation and event loss, eight
voices, ≤5% median frame-time regression per preset, and ≤8 KiB net added
peak RAM. A single preset or linked SRAM alone cannot qualify deployment.
Keep experimental images offline until the interoperability, recovery,
performance and physical storage gates pass.
