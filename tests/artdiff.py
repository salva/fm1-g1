"""Shared artwork limits and comparison of original vs VM panel captures."""
from pathlib import Path
import sys


# QUAKE can cover the whole screen with closely spaced contour lines.
LIMITS = {"BARD": (0.006, 0.0015), "LAVA": (0.15, 0.03), "TIDE": (0.10, 0.03),
          "TWANG": (0.04, 0.01)}


def art_error(name, where, changed, error, count):
    fraction, mae = changed / count, error / (12 * count)
    pixels, magnitude = LIMITS[name]
    if fraction > pixels or mae > magnitude:
        raise ValueError(f"{where}: changed={fraction:.4%} (limit {pixels:.2%}), "
                         f"index MAE/12={mae:.4%} (limit {magnitude:.2%})")
    return fraction, mae


def rgb565(c):
    return (c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


def panel(original, scheduled):
    from PIL import Image

    # panel.py uses the factory ink at full brightness (ui.c build_palette).
    # Recover actual indices even when some ink levels are absent in the PNG.
    name = original.stem.upper()
    palette = (0, 0xffff, 0xf800, 0x07e0) + {
        "BARD": (0x20e2, 0x3983, 0x4a05, 0x6286, 0x7307, 0x8368, 0x9be9, 0xac6a, 0xbccb, 0xcd4c, 0xddad, 0xee2e),
        "LAVA": (0x2063, 0x3885, 0x50c7, 0x68e8, 0x792a, 0x894b, 0xa16d, 0xb1af, 0xc1d0, 0xd9f2, 0xea33, 0xfa54),
        "TIDE": (0x1104, 0x21a7, 0x2a2a, 0x32ad, 0x432f, 0x4bb1, 0x5434, 0x5cb6, 0x6538, 0x6dbb, 0x763d, 0x869f),
        "TWANG": (0x20e1, 0x3982, 0x5202, 0x6a83, 0x7b04, 0x8b64, 0xa3e5, 0xb445, 0xc4c6, 0xdd46, 0xeda7, 0xfe07),
    }[name]
    index = {rgb565(c): i for i, c in enumerate(palette)}
    with Image.open(original) as a, Image.open(scheduled) as b:
        if a.mode != "RGB" or b.mode != "RGB" or a.size != b.size or a.size != (240, 240):
            raise ValueError("expected two RGB 240x240 panel captures")
        changed = error = 0
        for x, y in zip(a.getdata(), b.getdata()):
            if x != y:
                if x not in index or y not in index:
                    raise ValueError(f"unexpected {name} color: {x} -> {y}")
                changed += 1
                error += abs(index[x] - index[y])
        fraction, mae = art_error(name, original.name, changed, error, a.width * a.height)
        print(f"PASS: {original.name} changed={fraction:.4%}, index MAE/12={mae:.4%}")


if __name__ == "__main__":
    try:
        panel(*map(Path, sys.argv[1:]))
    except (OSError, ValueError) as error:
        sys.exit(f"artdiff: {error}")
