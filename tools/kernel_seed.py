"""G1K4/G1C4: place the independent mapped volume before SDK UFW packaging."""


def layout(image, volume):
    end = 0x4120 + len(image) + 1102
    profiles = {b'G1KERN01': b'G1FSGFX1', b'G1CAT001': b'G1FSGFX2'}
    if profiles.get(bytes(image[-8:])) != volume[:8] or len(image) % 4 or end > 0x4f000:
        raise ValueError('invalid kernel marker, alignment or SDK end')
    off = (end + 31) & ~31
    stop = off + len(volume)
    if not 0x4f000 < stop <= 0x93000:
        raise ValueError('kernel volume outside map 4')
    return end, off, stop


def seed(pkg, image, out):
    volume = (out/'extents.g1fs').read_bytes()
    end, off, stop = layout(image, volume)
    flash = bytearray(pkg.flash_image(image, pkg.KEY))
    if len(flash) != 0x93000 or flash[end:] != b'\xff' * (len(flash) - end):
        raise ValueError('unexpected SDK flash size or trailer')
    flash[off:stop] = volume
    pkg.sfc(flash, off, len(volume), 0x4000, pkg.KEY)
    return bytes(flash)


def verify(pkg, package, out):
    image = (out/'g1.bin').read_bytes()
    volume = (out/'extents.g1fs').read_bytes()
    end, off, stop = layout(image, volume)
    flash = bytearray(package[0x414:0x414 + pkg.FLASH_SIZE])
    pkg.sfc(flash, 0x4000, stop - 0x4000, 0x4000, pkg.KEY)
    if (int.from_bytes(flash[0x4028:0x402c], 'little') != len(image)
            or flash[0x4120:0x4120 + len(image)] != image
            or flash[off:stop] != volume):
        raise ValueError('decoded kernel or seed differs from build')
    profile = 'G1C4' if image.endswith(b'G1CAT001') else 'G1K4'
    print(f'{profile}: SDK end {end:#x}, verified seed [{off:#x}, {stop:#x})')
    return (stop + 4095) >> 12
