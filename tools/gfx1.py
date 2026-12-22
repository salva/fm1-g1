"""GFX1 packer for the matched SYS2 + SND2 Moon build.

Panel and stock bytecode: <owner>.bc (transport -> transprt). Sound
config.json, display.fs and extension.c become .js, .fs and .c respectively.
Moon also has .bc and .pi (native RAM code). Each .pr keeps SND2's first
28 bytes, then LE64 display and native identities without flags (0 absent).
Sizes live in the directory. mixed.sm includes the four guard bytes before
drums.sm. Neither bank needs decoding for direct sample access.
"""
import json
import sys
from pathlib import Path
import struct
import zlib

import forth_lz
import g1fs_system as sys2
import sounds


HEADER = struct.Struct('<4s4sIII')
ENTRY = struct.Struct('<QIIII')
ROLES = {sounds.default_name(i) for i in range(35)}
RESERVED = ROLES | {sounds.default_name(i) for i in range(35, 64)}
BANKS = {'mixed.sm', 'drums.sm'}
OWNERS = (*sounds.ENGINES, 'moon')
DRAWERS = ('Projects', 'System', 'Samples', 'Sounds', *(n.upper() for n in OWNERS))
SOURCE_EXT = {'config.json': 'js', 'display.fs': 'fs', 'extension.c': 'c'}


def _lzss(data, size):
    """SND2 custom displays use legacy LSB-first 12:4 tokens, not SYS2."""
    out = bytearray()
    pos = 0
    while pos < len(data) and len(out) < size:
        flags = data[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= size or pos >= len(data):
                break
            if flags & (1 << bit):
                token, = struct.unpack_from('<H', data, pos)
                pos += 2
                distance = (token & 4095) + 1
                if distance > len(out):
                    raise ValueError('bad Moon match')
                for _ in range(3 + (token >> 12)):
                    out.append(out[-distance])
            else:
                out.append(data[pos])
                pos += 1
    if len(out) != size or pos != len(data):
        raise ValueError('bad Moon stream length')
    return bytes(out)


def _moon(data, start, native, packed, raw, end, sources, build):
    size, coded = struct.unpack_from('<HH', data, start)
    if not 0 < raw <= 2048 or start+4+coded != native or native+packed != end:
        raise ValueError('bad Moon module geometry')
    code = _lzss(data[start+4:native], size)
    module = _lzss(data[native:end], raw)
    if (code != sounds.compile_display(sources['moon/display.fs'], True)
            or module != (build/'sound.bin').read_bytes()):
        raise ValueError('Moon program or module differs from build')
    return code, module


def corpus(build: Path) -> dict[str, tuple[bytes, bool]]:
    system = (build/'system.g1fs').read_bytes()
    data = (build/'sounds.g1fs').read_bytes()
    image = (build/'executable.bin').read_bytes() + system
    image += b'\xff' * (-len(image) % 4) + data
    reference = image + b'\xff' * (-len(image) % 4)
    actual = (build/'g1.bin').read_bytes()
    if actual != reference and not (build/'extents.g1fs').exists():
        raise ValueError('volumes do not match g1.bin')
    panel = sys2.unpack(system)
    if system[:8] != b'G1FSSYS2' or set(panel) != set(sys2.PANEL):
        raise ValueError('expected panel SYS2')
    table = sys2.HEADER.size + len(panel) * sys2.ENTRY.size
    decode = forth_lz.decoder(system[table:table+forth_lz.TABLE.size])

    magic, _, _, count, samples, drums, start, crc = sounds.HEADER.unpack_from(data)
    if magic != b'G1FS' or zlib.crc32(data[:28] + data[32:]) != crc:
        raise ValueError('bad SND2 header or CRC')
    stock, programs = sounds.stock_files(data)
    if data[drums-4:drums] != bytes(4):
        raise ValueError('missing sample guards')
    files = {'mixed.sm': (data[samples:drums], False),
             'drums.sm': (data[drums:drums+25696], False)}
    for owner, block in stock.items():
        size, = struct.unpack_from('<H', block)
        panel[owner] = decode(block[4:], size)
    for owner in sys2.FILES:
        if panel[owner] != (build/'forth-raw'/f'{owner}.bin').read_bytes():
            raise ValueError(f'{owner}: bytecode differs from build')
        name = 'transprt' if owner == 'transport' else owner
        files[name+'.bc'] = (panel[owner], False)

    sources = json.loads(zlib.decompress(data[start:]))
    owners = {zlib.crc32(o.encode()): o for o in [*sounds.ENGINES, 'moon']}
    expected = {o+'/config.json' for o in owners.values()}
    if count != len(owners) or set(sources) != expected | {'moon/display.fs', 'moon/extension.c'}:
        raise ValueError('expected stock sounds and Moon sources')
    for path, text in sources.items():
        owner, leaf = path.split('/')
        files[owner+'.'+SOURCE_EXT[leaf]] = (text.encode(), False)

    for i in range(count):
        pos = sounds.HEADER.size + i * sounds.ENTRY.size
        record = sounds.ENTRY.unpack_from(data, pos)
        identity, program, native, packed, raw = record[-5:]
        owner = owners.pop(identity, None)
        if owner is None:
            raise ValueError('duplicate or unknown preset')
        if owner == 'moon':
            if program != programs or record[3] != 255:
                raise ValueError('bad Moon display reference')
            code, module = _moon(data, program, native, packed, raw, start, sources, build)
            files['moon.bc'] = (code, False)
            files['moon.pi'] = (module, True)
            extension = sounds.packed_name('moon.pi')
        else:
            if any(record[-4:]) or record[3] != sounds.ENGINES.index(owner):
                raise ValueError(f'{owner}: unexpected display reference')
            extension = 0
        refs = struct.pack('<QQ', sounds.packed_name(owner+'.bc'), extension)
        files[owner+'.pr'] = (data[pos:pos+28] + refs, False)
    if actual != reference:
        exe = (build/'executable.bin').read_bytes()
        if actual in (exe + b'G1CAT001', exe + b'G1CTL001G1CAT001'):
            import catalogue
            if catalogue.pack(files) != (build/'extents.g1fs').read_bytes():
                raise ValueError('GFX2 volume differs from build')
            return files
        volume = pack(files)
        kernel = actual == exe + b'G1KERN01'
        if not kernel and len(actual) < len(exe) + len(volume):
            volume = pack(files, drawers=False)  # archived flat build
        if volume != (build/'extents.g1fs').read_bytes() or (
                not kernel and actual not in (exe + volume, exe + b'G1INIT01' + volume)):
            raise ValueError('GFX1 volume differs from build')
    return files


def _packbits(data):
    """G1 fs_pack, with a single stream per file."""
    out = bytearray()
    i = literals = 0
    while i < len(data):
        run = 1
        while run < 128 and i+run < len(data) and data[i+run] == data[i]:
            run += 1
        if run >= 3:
            out.extend((127 + run, data[i]))
            i += run
            literals = 0
        else:
            if not literals:
                out.append(0)
            out[-1-literals] = literals
            out.append(data[i])
            literals = (literals + 1) % 128
            i += 1
    return bytes(out)


def drawer_table(names):
    """One-based parent numbers; zero is the volume root."""
    data = bytearray(b'DRW1')
    for name in DRAWERS:
        data.extend(struct.pack('<Q', sounds.packed_name(name)))
    data.extend([0]*4 + [4]*len(OWNERS))
    # Journal classes: work/slots, settings/factory, arbitrary identities.
    data.extend([1, 2, 1])
    for name in names:
        owner = name.partition('.')[0]
        data.append(3 if name in BANKS else 5+OWNERS.index(owner) if owner in OWNERS else 2)
    data.extend(bytes(-len(data) % 4))
    return data


def pack(files: dict[str, tuple[bytes, bool]], drawers=True) -> bytes:
    return _pack(files, b'GFX1', BANKS, _packbits, RESERVED, drawers)


def _pack(files, profile, raw, compressor, reserved, drawers):
    if not files:
        raise ValueError('empty GFX1 corpus')
    directory = bytearray()
    payload = bytearray()
    base = HEADER.size + ENTRY.size * len(files)
    names = sorted(files, key=sounds.packed_name)
    for name in names:
        logical, ram_exec = files[name]
        if name in reserved or (drawers and name in DRAWERS) or not logical:
            raise ValueError(f'{name}: reserved name or empty file')
        stored = logical if name in raw else compressor(logical)
        flags = 1 << 62
        if len(stored) < len(logical):
            flags |= 1 << 60
        else:
            stored = logical
        if ram_exec:
            flags |= 1 << 61
        directory.extend(ENTRY.pack(sounds.packed_name(name) | flags, base + len(payload),
                                    len(stored), len(logical), zlib.crc32(logical)))
        payload.extend(stored)
        payload.extend(bytes(-len(stored) % 4))
    if drawers:
        payload.extend(drawer_table(names))
    volume = bytearray(HEADER.pack(b'G1FS', profile, len(files), base + len(payload), 0))
    volume.extend(directory)
    volume.extend(payload)
    struct.pack_into('<I', volume, 16, zlib.crc32(volume[:16] + volume[20:]))
    return bytes(volume)


def configure(target, tree):
    """Bind the native word tables and preset priority order to this link."""
    out = target/'app/build/forth-raw'
    names = [*sys2.PANEL, *sounds.ENGINES]
    configs = [(p.parent.name, json.loads(p.read_text())) for p in tree.glob('*/config.json')]
    configs.sort(key=lambda c: (not c[1]['listed'], c[1]['priority'], c[0]))
    def literal(name):
        return f'0x{sounds.packed_name(name):x}ULL'
    def define(name, values):
        return f'#define {name} {{' + ','.join(values) + '}\n'
    code = [f'#define G1_EXTENTS 1\n', define('G1_PRESETS', [literal(n+'.pr') for n, _ in configs]),
            f'#define G1_MIXED_NAME {literal("mixed.sm")}\n',
            f'#define G1_DRUMS_NAME {literal("drums.sm")}\n']
    code.append(define('G1_PROGRAMS', [literal(('transprt' if n == 'transport' else n)+'.bc')
                                       for n in names]))
    code.append(define('G1_PROGRAM_CRC', [str(zlib.crc32((out/(n+'.bin')).read_bytes()))+'u'
                                          for n in names]))
    with (target/'core/system_files.h').open('a') as f:
        f.writelines(code)


if __name__ == '__main__':
    build = Path(sys.argv[1])
    files = corpus(build)
    if sys.argv[2:] == ['--catalogue']:
        import catalogue
        volume = catalogue.pack(files)
    else:
        volume = pack(files)
    if len(files) > 64:
        raise ValueError('too many immutable MTP files')
    (build/'extents.g1fs').write_bytes(volume)
    print(f'{volume[4:8].decode()}: {len(files)} files in {len(volume)} bytes')
