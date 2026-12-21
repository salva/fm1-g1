"""Shared BARD pixel limits and comparison of original vs VM panel captures."""
from pathlib import Path
import sys


def bard_error(where, changed, error, count):
    fraction, mae = changed / count, error / (12 * count)
    if fraction > 0.006 or mae > 0.0015:
        raise ValueError(f"{where}: changed={fraction:.4%} (limit 0.6%), "
                         f"index MAE/12={mae:.4%} (limit 0.15%)")
    return fraction, mae


def rgb565(c):
    return (c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


def panel(original, scheduled):
    from PIL import Image

    # panel.py uses BARD's factory ink at full brightness (ui.c build_palette).
    # Recover actual indices even when some ink levels are absent in the PNG.
    palette = (0, 0xffff, 0xf800, 0x07e0, 0x20e2, 0x3983, 0x4a05, 0x6286,
               0x7307, 0x8368, 0x9be9, 0xac6a, 0xbccb, 0xcd4c, 0xddad, 0xee2e)
    index = {rgb565(c): i for i, c in enumerate(palette)}
    with Image.open(original) as a, Image.open(scheduled) as b:
        if a.mode != "RGB" or b.mode != "RGB" or a.size != b.size or a.size != (240, 240):
            raise ValueError("expected two RGB 240x240 panel captures")
        changed = error = 0
        for x, y in zip(a.getdata(), b.getdata()):
            if x != y:
                if x not in index or y not in index:
                    raise ValueError(f"unexpected BARD color: {x} -> {y}")
                changed += 1
                error += abs(index[x] - index[y])
        fraction, mae = bard_error("bard.png", changed, error, a.width * a.height)
        print(f"PASS: bard.png changed={fraction:.4%}, index MAE/12={mae:.4%}")


if __name__ == "__main__":
    try:
        panel(*map(Path, sys.argv[1:]))
    except (OSError, ValueError) as error:
        sys.exit(f"artdiff: {error}")
