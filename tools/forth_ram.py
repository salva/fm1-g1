"""Inventory a packed G1 device ELF. See docs/FORTH_OWNERS.md for pin evidence."""

import argparse
from collections import Counter
import os
import re
import subprocess


# Declaration sites (unity.c folds many unrelated owners together). Categories
# describe the existing allocation, not permission to move or overlay it.
SOURCES = {
    "runtime": {
        "base/bsp/chip/fm1_flash.h": "fl_jedec_ram fl_uid_ram fl_status_ram fl_erase4k_ram "
                                      "fl_erase4k_begin_ram fl_erase4k_end_ram fl_prog_ram fl_read_ram",
        "base/bsp/chip/fm1_clock.h": "fm1_clock_set_stock_ram fm1_clock_pll1_ram",
        "base/bsp/chip/fm1_cpu1.h": "fm1_cpu1_main fm1_cpu1_mb fm1_cpu1_bar",
        "base/bsp/chip/fm1_cpu1.S": "fm1_cpu1_ustack..fm1_cpu1_sstack_top",
        "base/bsp/chip/fm1_irq.h": "fm1_crash fm1_crash_ctx",
        "base/bsp/boards/fm1/fm1_input.h": "fm1_in fm1_in_stat",
        "base/bsp/chip/usb.c": "ua_ring ep4tx sx_frame sx_out_q midi_in_q midi_out_q",
        "base/bsp/chip/usb_host.c": "uh_cfg",
        "base/bsp/chip/ota.c": "ota_dec ota_stage.hdr ota_stage.b",
        "base/device/main_fm1.c": "abuf bootguard fm1b_dbg wdt_stage",
        "base/device/panel.c": "panel",
        "base/device/stacks.c": "pst_crash",
        "base/device/announce.c": "ann",
        "base/device/storage.c": "st_buf",
        "base/device/midi_uart.c": "um_ring",
        "app/rtos/scheduler.c": "stacks tcbs",
        "app/rtos/storage.h": "storage",
        "app/g1fs.h": "fs fs_io",
        "app/g1.h": "g1",
        "app/comms.h": "ex_frame",
        "app/work.h": "work_image",
        "core/h1.c": "h1_song.b",
        "core/sound_library.c": "sound_window sound_drums sound_count sound_library sound_samples",
    },
    "frame": {
        "base/device/gfx.c": "cv_px",
        "base/device/lcd.c": "lcd_fillbuf",
        "app/display.h": "bands",
        "core/gfx.c": "g_frames g_draw g_previous",
        "core/ui.c": "queued",
    },
    "engine": {
        "core/synth.c": "ks_line loop_mem st voices sin_tab ir lrun scope stem_b vt "
                        "eng_render.L eng_render.R rec_lay rec_part lim_block.NL lim_block.NR "
                        "block.bl block.br evq",
        "core/fx.c": "rev_buf echo_buf",
        "core/inst_pip.c": "wt",
    },
    "panel/art": {
        "app/g1fs_system.h": "forth_lookup.transport forth_lookup.buttons forth_lookup.policy "
                             "forth_lookup.have_transport forth_lookup.have_buttons forth_lookup.have_policy",
        "core/artmemory.c": "art_storage",
        "core/artforth.c": "art_frames",
        "core/artpath.c": "art_scratch art_path.work",
        "core/sound_library.c": "display",
        "core/ui.c": "vis h1_control.buf",
        "core/inst_tilt.c": "M",
    },
}
OWNERS = {name: (owner, path) for owner, files in SOURCES.items()
          for path, names in files.items() for name in names.split()}
ALIGNED = {"sound_window": 32, "um_ring": 16, "stacks": 8, "bands": 4,
           "abuf": 4, "ua_ring": 4, "ep4tx": 4, "st_buf": 4,
           "fm1_cpu1_mb": 32, "fm1_cpu1_ustack..fm1_cpu1_sstack_top": 8}


def readelf(flag, elf):
    return subprocess.check_output(["readelf", flag, "--", elf], text=True,
                                   env=dict(os.environ, LC_ALL="C")).splitlines()


def load(elf):
    sections, labels = {}, {}
    for line in readelf("-SW", elf):
        match = re.match(r"\s*\[\s*(\d+)\]\s+(\..*)", line)
        if match:
            name, _, addr, _, size, _, flags, *rest = match[2].split()
            if "A" in flags and int(size, 16):
                start = int(addr, 16)
                sections[match[1]] = (start, start + int(size, 16), name, int(rest[-1]), [])
    source = "?"
    for line in readelf("-sW", elf):
        fields = line.split(maxsplit=7)
        if len(fields) != 8 or not re.fullmatch(r"\d+:", fields[0]):
            continue
        _, value, size, kind, bind, _, index, name = fields
        start, length = int(value, 16), int(size, 0)
        if kind == "FILE":
            source = name
        if name in ("_sram_start", "_pool_end", "_sram_end", "fm1_cpu1_ustack",
                    "fm1_cpu1_ustack_top", "fm1_cpu1_sstack_top"):
            labels[name] = start
        if length and index in sections:
            sections[index][-1].append((start, start + length, name, source if bind == "LOCAL" else "?"))
    # The assembly uses three zero-sized labels for two consecutive stacks.
    if "fm1_cpu1_ustack" in labels:
        lo = labels["fm1_cpu1_ustack"]
        hi = labels["fm1_cpu1_sstack_top"]
        if not lo < labels["fm1_cpu1_ustack_top"] == hi - 256:
            raise ValueError("unexpected CPU1 stack layout")
        bss = next(s for s in sections.values() if s[2] == ".bss")
        bss[-1].append((lo, hi, "fm1_cpu1_ustack..fm1_cpu1_sstack_top", "base/bsp/chip/fm1_cpu1.S"))
    return sorted(sections.values()), labels


def inventory(section, totals):
    lo, hi, name, align, symbols = section
    print(f"\n{name} {lo:08x}..{hi:08x} bytes={hi-lo} section_align={align}")
    if not symbols:
        raise ValueError(f"missing symbols in {name}")
    points = {lo, hi}
    for a, b, symbol, source in sorted(symbols):
        if not lo <= a < b <= hi:
            raise ValueError(f"{symbol} outside {name}")
        points.update((a, b))
        owner, path = OWNERS.get(symbol, ("unresolved", source))
        if symbol.startswith(".L_MergedGlobals"):
            owner = "container"
        required = ALIGNED.get(symbol)
        if required and a % required:
            raise ValueError(f"{symbol} violates aligned({required})")
        print(f"{a:08x} {b-a:6} actual={a & -a:7} explicit={required or '?':>2} "
              f"{symbol} {owner} {path}")

    # Partition at every endpoint: also handles partial overlaps and aliases
    # of identical extent, regardless of symbol-table order.
    points = sorted(points)
    for a, b in zip(points, points[1:]):
        names = [s for x, y, s, _ in symbols if x <= a < y]
        leaves = [s for s in names if not s.startswith(".L_MergedGlobals")]
        if len(leaves) == 1:
            owner = OWNERS.get(leaves[0], ("unresolved",))[0]
        elif leaves:
            owner = "alias/overlap"
            print(f"  {a:08x} +{b-a} {owner}: {' '.join(leaves)}")
        else:
            owner = "container-only" if names else "unnamed"
            print(f"  {a:08x} +{b-a} {owner} {' '.join(names)}")
        totals[owner] += b - a


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    args = parser.parse_args()
    sections, labels = load(args.elf)
    start, end, limit = (labels[k] for k in ("_sram_start", "_pool_end", "_sram_end"))
    cursor = start
    totals, retained = Counter(), Counter()
    for section in sections:
        a, b, name, _, _ = section
        if name == ".noinit":
            if a < limit:
                raise ValueError("unexpected .noinit placement")
            inventory(section, retained)
        elif a < limit and b > start:
            if a < cursor or b > end:
                raise ValueError(f"unexpected placement or overlap: {name}")
            if a > cursor:
                print(f"{cursor:08x} +{a-cursor} inter-section padding")
                totals["padding"] += a - cursor
            inventory(section, totals)
            cursor = b
    if cursor != end or sum(totals.values()) != end - start or end > limit or not retained:
        raise ValueError("packed SRAM bounds do not reconcile")
    print("\npacked", dict(totals))
    print(f"occupied={end-start} free={limit-end} capacity={limit-start}")
    print(f"separate .noinit={sum(retained.values())}", dict(retained))


if __name__ == "__main__":
    main()
