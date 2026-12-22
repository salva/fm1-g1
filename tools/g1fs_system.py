"""Build the immutable G1FS system profile from resolved PI32v2 bytecode."""
from collections import defaultdict
import struct
import subprocess
import sys
import zlib

from compile_art import MODULES
import forth_lz

PANEL = ('transport', 'buttons', 'policy')
FILES = (*MODULES, *PANEL)
HEADER = struct.Struct('<4sIII')
ENTRY = struct.Struct('<HHHHI')


def compress(raw):
    """LZSS. One LSB-first flag byte per eight tokens; 12:4 distance/length.

    Choose matches on the host. Include the flag-byte position in the cost:
    a short match now may prevent a more valuable one at the next byte.
    """
    size = len(raw)
    positions = defaultdict(list)
    for i in range(size):
        positions[raw[i:i+3]].append(i)
    costs = [[0] * 8 for _ in range(size + 1)]
    choices = [[] for _ in range(size)]
    for i in reversed(range(size)):
        matches = [(1, 0)]
        for j in reversed(positions[raw[i:i+3]]):
            if j >= i:
                continue
            if i - j > 4096:
                break
            n = 3
            while n < 18 and i + n < size and raw[j+n] == raw[i+n]:
                n += 1
            for length in range(max(3, matches[-1][0] + 1), n + 1):
                matches.append((length, i-j))
            if n == 18:
                break
        for bit in range(8):
            cost, n, dist = min((costs[i+n][(bit+1) % 8] + (2 if d else 1), n, d)
                                for n, d in matches)
            choices[i].append((n, dist))
            costs[i][bit] = cost + (bit == 0)
    out = bytearray()
    i = bit = 0
    while i < size:
        if not bit:
            flags = len(out)
            out.append(0)
        n, dist = choices[i][bit]
        if dist:
            out[flags] |= 1 << bit
            out.extend(struct.pack('<H', (n-3) << 12 | (dist-1)))
        else:
            out.append(raw[i])
        i += n
        bit = (bit + 1) % 8
    return bytes(out)


def volume(files, legacy=False, *, encoded=None):
    directory = bytearray()
    payload = bytearray()
    table, packed = encoded or ((b'', {k: compress(v) for k, v in files.items()}) if legacy else forth_lz.encode(files))
    names = PANEL if set(files) == set(PANEL) else FILES
    base = HEADER.size + len(names) * ENTRY.size + len(table)
    for key, name in enumerate(names, 1):
        raw = files[name]
        coded = packed[name]
        directory.extend(ENTRY.pack(key, base + len(payload), len(coded), len(raw), zlib.crc32(raw)))
        payload.extend(coded)
    total = base + len(payload)
    if total > 65535:
        raise ValueError('G1FS system volume exceeds 16-bit offsets')
    return HEADER.pack(b'G1FS', 0x31535953 if legacy else 0x32535953, len(names), total) + directory + table + payload


def unpack(system):
    """Independent host reader for packaging checks and binary inventories."""
    if len(system) < HEADER.size:
        raise ValueError('short G1FS header')
    magic, profile, count, size = HEADER.unpack_from(system)
    names = {len(n): n for n in (PANEL, FILES, PANEL[:-1], FILES[:-1])}.get(count, ())
    if magic != b'G1FS' or profile not in (0x31535953, 0x32535953) or not names or size != len(system):
        raise ValueError('bad G1FS system header')
    offset = HEADER.size + len(names) * ENTRY.size
    decode = None
    if profile == 0x32535953:
        end = offset + forth_lz.TABLE.size
        if end > len(system):
            raise ValueError('short SYS2 prefix table')
        decode = forth_lz.decoder(system[offset:end])
        offset = end
    files = {}
    if offset > len(system):
        raise ValueError('short G1FS system directory')
    for key, name in enumerate(names, 1):
        number, start, size, raw, crc = ENTRY.unpack_from(system, HEADER.size + (key-1)*ENTRY.size)
        if number != key or start != offset or not raw or start + size > len(system):
            raise ValueError(f'{name}: invalid directory entry')
        offset += size
        data = bytearray()
        if decode:
            data = decode(system[start:offset], raw)
            start = offset
        while len(data) < raw:
            if start >= offset:
                raise ValueError(f'{name}: missing flags')
            flags = system[start]
            start += 1
            for bit in range(8):
                if len(data) >= raw:
                    break
                if start >= offset:
                    raise ValueError(f'{name}: truncated token')
                if flags & (1 << bit):
                    token = int.from_bytes(system[start:start+2], 'little')
                    start += 2
                    distance = 1 + token % 4096
                    if start > offset or distance > len(data):
                        raise ValueError(f'{name}: invalid match')
                    for _ in range(3 + token // 4096):
                        data.append(data[-distance])
                else:
                    data.append(system[start])
                    start += 1
        if start != offset or len(data) != raw or zlib.crc32(data) != crc:
            raise ValueError(f'{name}: invalid size or CRC')
        files[name] = bytes(data)
    if offset != len(system):
        raise ValueError('unexpected trailing system data')
    return files


def stage(target, library=False):
    out = target / 'app/build'
    raw = out / 'forth-raw'
    subprocess.run([sys.executable, 'tools/forth_inventory.py', out / 'g1.elf', '--export', raw], check=True)
    files = {name: (raw / (name + '.bin')).read_bytes() for name in FILES}
    names = PANEL if library else FILES
    encoded = forth_lz.encode(files)
    if library:
        # A stock .g1f uses its owner's native word table. Keep the one
        # shared prefix dictionary, but put the actual code in the sound.
        decode = forth_lz.decoder(encoded[0])
        for name in MODULES:
            data = encoded[1][name]
            if decode(data, len(files[name])) != files[name]:
                raise ValueError(f'bad stock animation: {name}')
            folder = out/'sounds'/name
            folder.mkdir(parents=True, exist_ok=True)
            (folder/'display.g1f').write_bytes(struct.pack('<HH', len(files[name]), len(data)) + data)
    selected = {name: files[name] for name in names}
    system = volume(selected, encoded=encoded)
    if unpack(system) != selected:
        raise ValueError('G1FS system compression changed bytecode')
    directory = system[:HEADER.size + len(names) * ENTRY.size + forth_lz.TABLE.size]
    (out / 'system.g1fs').write_bytes(system)
    config = ['#define G1_SYSTEM 1', f'#define SYS_FILES {len(names)}u',
              f'#define SYS_SIZE {len(system)}u', f'#define SYS_DIRECTORY_CRC {zlib.crc32(directory)}u',
              f'#define SYS_ART_SIZE {max(len(files[m]) for m in MODULES)}u']
    if library:
        from sounds import ENGINES
        config.append('#define G1_ART_FILES(X) ' + ' '.join(f'X({m},{len(files[m])})' for m in ENGINES))
        config.append('#define G1_ART_CRC {' + ','.join(str(zlib.crc32(files[m]))+'u' for m in ENGINES) + '}')
        for key, name in enumerate(ENGINES, len(names)+1):
            config.append(f'#define SYS_{name.upper()} {key}u')
    for key, name in enumerate(names, 1):
        config.append(f'#define SYS_{name.upper()} {key}u')
        if name not in MODULES:
            config.append(f'#define SYS_{name.upper()}_SIZE {len(files[name])}u')
    (target / 'core/system_files.h').write_text('\n'.join(config) + '\n')
    for path in (target / 'app/app.h', target / 'core/internal.h'):
        path.write_text('#include "../core/system_files.h"\n' + path.read_text())
    # Keep the linked executable and the read-only volume distinct. The
    # standard installer delivers both together in the application slot.
    ld = target / 'base/device/app_packed.ld'
    marker = '_data_load = LOADADDR(.data);'
    text = ld.read_text()
    if text.count(marker) != 1:
        raise ValueError('review G1FS system placement')
    if library:
        # A NOLOAD slot immediately after RAM text keeps data, BSS and
        # stacks outside the executable range. It costs no flash padding.
        anchor = '_rt_load = LOADADDR(.ram_text);'
        if text.count(anchor) != 1:
            raise ValueError('review native display window placement')
        text = text.replace(anchor, anchor + '''
    .sound_code (NOLOAD) : {
        . = ALIGN(32); KEEP(*(.sound_code))
    } > SRAM''')
    ld.write_text(text.replace(marker, marker + '\n    _g1_system = ALIGN(LOADADDR(.data) + SIZEOF(.data), 4);'))
    print(f'G1FS system: {len(system)} B including {len(directory)} B directory', flush=True)


def install_hook(target):
    build = target / 'base/tools/build.py'
    marker = '    errors, notes = check(img, syms, dis, rt)'
    text = build.read_text()
    if text.count(marker) != 1:
        raise ValueError('review G1FS package hook')
    build.write_text(text.replace(marker, '''    volume = OUT / "system.g1fs"
    if not volume.exists():
        return 0  # layout pass only; no package with embedded programs
    start = re.search(r"^([0-9a-f]+) .*\\s_g1_system$", syms, re.M)
    if not start or int(start[1], 16) != APP_XIP + len(img):
        raise SystemExit("G1FS system volume not adjacent to executable")
    (OUT / "executable.bin").write_bytes(img)
    img += volume.read_bytes()
    img += b"\\xff" * (-len(img) % 4)
    (OUT / (NAME + ".bin")).write_bytes(img)
''' + marker))
