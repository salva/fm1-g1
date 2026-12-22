"""Editable /sounds tree <-> SND2 volume. Only pack trusted sources."""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'base/tools'))
import fm1pkg_make as pkg
ENGINES = 'cozy orbit koi haunt tide pip bonk urchin twang lava knot ink bard turbo tilt plunk'.split()
ENTRY = struct.Struct('<16s8B5I')
HEADER = struct.Struct('<4s4s6I')
# ABI 1: Art Forth native ID, input count, output count.
WORDS = {'disc': (7, 4, 0), 'line': (9, 6, 0), 'ring': (11, 5, 0),
         'rect': (15, 5, 0), 'glow': (25, 4, 0), 'sin': (0, 1, 1),
         'cos': (8, 1, 1),
         **{k: (64+i, 0, 1) for i, k in enumerate('time level k1 k2 k3 k4'.split())}}


def compile_display(source, extension):
    """A bounded straight-line Forth vocabulary; no addresses or branches."""
    tokens = re.sub(r'\\[^\n]*', '', source).split()
    if tokens[:5] != [':', 'draw', '(', '--', ')'] or tokens[-1] != ';':
        raise ValueError('expected : draw ( -- ) ... ;')
    code = bytearray()
    depth = 0
    words = tokens[5:-1]
    cells = 0
    if len(words) >= 2 and words[1] == 'cells':
        cells = int(words[0])
        if not 1 <= cells <= 24:
            raise ValueError('reserve 1..24 temporary cells')
        words = words[2:]
    for word in words:
        if re.fullmatch(r'v[0-9]+[!@]', word):
            slot = int(word[1:-1])
            depth += 1 if word.endswith('@') else -1
            if slot >= cells or not 0 <= depth <= 17:
                raise ValueError('temporary cell or stack out of bounds')
            code.extend((9 if word.endswith('@') else 10, slot))
            continue
        if word in WORDS:
            op, take, give = WORDS[word]
        elif extension and re.fullmatch(r'ext[0-9]', word):
            op, take, give = 70 + int(word[-1]), 0, 0
        else:
            literal = float(word)
            if depth >= 17 or not -1024 <= literal <= 1024:
                raise ValueError('display literal outside drawing range')
            code.extend(struct.pack('<Bf', 8, literal))
            depth += 1
            continue
        if depth < take or depth > 17 or depth-take+give > 17:
            raise ValueError('display stack violation')
        depth += give-take
        code.extend((174 + 2*take + give, op))
    if depth or len(code) >= 1024:
        raise ValueError('display must fit 1024 bytes and leave an empty stack')
    return bytes(code) + b'\0'


def module(path, out, target=None):
    """Link one RAM-only PI32v2 module at this executable's overlay address."""
    tc = Path(os.environ['JIELI_TOOLCHAIN']).resolve()
    symbols = subprocess.check_output(['readelf', '-sW', target or out/'g1.elf'], text=True)
    address, = [int(s.split()[1], 16) for s in symbols.splitlines() if s.endswith(' sound_window')]
    obj, elf, script, binary = (out/('sound.'+x) for x in ('o', 'elf', 'ld', 'bin'))
    script.write_text(f'''SECTIONS {{
      .text {address:#x} : {{ KEEP(*(.text.sound_draw)) *(.text*) *(.rodata*) }}
      .state : {{ *(.data*) *(.bss*) *(COMMON) }}
      ASSERT(SIZEOF(.state) == 0, "module must be stateless")
      ASSERT(sound_draw == ADDR(.text), "bad entry")
    }}''')
    subprocess.run([tc/'pi32v2/bin/clang', '-target', 'pi32v2', '-mcpu=r3', '-mfprev1',
                    '-ffp-contract=off', '-ffunction-sections', '-ffreestanding', '-Oz',
                    '-I', ROOT/'core', '-c', path, '-o', obj], check=True)
    subprocess.run([tc/'pi32v2/bin/ld', '-e', 'sound_draw', '-T', script, obj, '-o', elf], check=True)
    subprocess.run([tc/'common/bin/objcopy', '-O', 'binary', '-j', '.text', elf, binary], check=True)
    raw = binary.read_bytes()
    if not 0 < len(raw) <= 2048:
        raise ValueError('module exceeds RAM window')
    return raw


def zones():
    for z in json.loads((ROOT/'assets/xq/mixed.json').read_text()):
        bank = z['bank'].lower()
        owner = ('shared' if bank == 'cello' else 'twang' if bank in
                 ('concertharp', 'guitar_soft', 'guitar_hard', 'sitar', 'banjo', 'koto', 'bass') else 'bard')
        yield z, Path(owner)/'samples'/f"{bank}-{z['zone']:02}.adpcm"


def write_banks(tree, mixed, drums):
    for z, path in zones():
        (tree/path).parent.mkdir(parents=True, exist_ok=True)
        (tree/path).write_bytes(mixed[z['offset']:z['offset']+z['size']])
    (tree/'plunk').mkdir(exist_ok=True)
    (tree/'plunk/drums.adpcm').write_bytes(drums)


def init(tree, build=None):
    tree.mkdir(parents=True)
    for i, engine in enumerate(ENGINES):
        folder = tree/engine
        folder.mkdir()
        config = dict(name=engine.upper(), engine=engine, display=f'{engine}/display.g1f', priority=10*i, listed=True)
        if build:
            (folder/'display.g1f').write_bytes((build/'sounds'/engine/'display.g1f').read_bytes())
        (folder/'config.json').write_text(json.dumps(config, indent=2)+'\n')
    text = (ROOT/'core/plunk_data.c').read_text().split('const uint8_t plunk_data[25696] = {')[1].split('}')[0]
    write_banks(tree, (ROOT/'assets/xq/mixed.adpcm').read_bytes(), bytes(map(int, re.findall(r'\d+', text))))


def banks(tree):
    mixed = bytearray()
    drums = (tree/'plunk/drums.adpcm').read_bytes()
    for z, path in zones():
        recording = (tree/path).read_bytes()
        if len(recording) != z['size'] or len(mixed) != z['offset']:
            raise ValueError(f'wrong recording geometry: {path}')
        mixed.extend(recording)
        pos = z['offset']
        for n in (z['loop'], z['samples']-z['loop']):
            if not n:
                continue
            if mixed[pos+2] > 88:
                raise ValueError('invalid ADPCM restart index')
            align = 32 if z['bits'] == 5 else 8
            pos += 4 + (n-1+align-1)//align*align*z['bits']//8
    if len(mixed) != 83272 or len(drums) != 25696:
        raise ValueError('sample geometry mismatch')
    return mixed + bytes(4) + drums


def display_paths(cfg, folder):
    """Resolve paths from /sounds, never relative to the referring preset."""
    display = cfg['display']
    overlay = cfg.get('overlay')
    if display is None or display in ENGINES:  # SND1 source tree
        if (folder/'display.fs').is_file():
            overlay = f'{folder.name}/display.fs'
        display = f'{display}/display.g1f' if display else overlay
        if display == overlay:
            overlay = None
    if not isinstance(display, str):
        raise ValueError('missing display path')
    if display.endswith('.fs'):
        if overlay is not None:
            raise ValueError('overlay needs a stock base display')
        overlay, display = display, None
    if display is not None and display not in (f'{e}/display.g1f' for e in ENGINES):
        raise ValueError('unknown stock display path')
    if overlay is not None and (not isinstance(overlay, str) or not re.fullmatch(r'[a-z0-9_-]{1,32}/display\.fs', overlay)):
        raise ValueError('invalid Forth display path')
    return (ENGINES.index(display.split('/')[0]) if display else 255), overlay


def art_block(files, start):
    offsets = bytearray()
    payload = bytearray()
    for engine in ENGINES:
        data = files[engine]
        if len(data) <= 4 or struct.unpack_from('<H', data, 2)[0] != len(data)-4:
            raise ValueError(f'invalid {engine}/display.g1f')
        offsets.extend(struct.pack('<I', start+4*len(ENGINES)+len(payload)))
        payload.extend(data)
    return offsets + payload


def stock_files(data):
    """Return each owner's compressed file once, without the render dictionary."""
    _, profile, n, count, samples, drums, sources, _ = HEADER.unpack_from(data)
    if (profile != b'SND2' or n != len(data) or not 1 <= count <= 128 or
            samples != HEADER.size + count*ENTRY.size or drums != samples+83276 or sources > n):
        raise ValueError('invalid SND2 geometry')
    start = drums + 25696
    end = start + 4*len(ENGINES)
    files = {}
    for i, name in enumerate(ENGINES):
        if end+4 > sources or struct.unpack_from('<I', data, start+i*4)[0] != end:
            raise ValueError('invalid sound file offset')
        size, packed = struct.unpack_from('<HH', data, end)
        if not size or not packed or end+4+packed > sources:
            raise ValueError('truncated sound animation')
        files[name] = data[end:end+4+packed]
        end += 4+packed
    return files, end


def pack(tree, out, *, elf=None):
    from g1fs_system import compress
    configs = []
    sources = {}
    for path in sorted(tree.glob('*/config.json')):
        folder = path.parent
        if (not re.fullmatch('[a-z0-9_-]{1,32}', folder.name) or folder.name == 'samples'
                or folder.is_symlink() or path.is_symlink()):
            raise ValueError('invalid sound directory')
        cfg = json.loads(path.read_text())
        if set(cfg) - {'name', 'engine', 'display', 'overlay', 'priority', 'listed', 'algorithm', 'knobs'}:
            raise ValueError(f'unknown sound option in {path}')
        if type(cfg['listed']) is not bool or type(cfg['priority']) is not int:
            raise ValueError('listed must be boolean and priority integer')
        configs.append((folder, cfg))
        for name in ('config.json', 'display.fs', 'extension.c'):
            if (folder/name).is_symlink():
                raise ValueError(f'unsafe source: {folder/name}')
            if (folder/name).is_file():
                sources[f'{folder.name}/{name}'] = (folder/name).read_text()
    configs.sort(key=lambda c: (not c[1]['listed'], c[1]['priority'], c[0].name))
    if not 1 <= len(configs) <= 128 or not configs[0][1]['listed']:
        raise ValueError('need 1..128 sounds and at least one visible')
    samples = HEADER.size + len(configs)*ENTRY.size
    buf = bytearray(samples) + banks(tree)
    build = elf.parent if elf else out
    stock = {}
    for engine in ENGINES:
        path = Path(engine)/'display.g1f'
        target = build/'sounds'/path
        local = tree/path
        if local.is_symlink() or local.parent.is_symlink():
            raise ValueError(f'unsafe animation: {path}')
        if not target.is_file() and not local.is_file():
            raise ValueError(f'missing animation {path}; use a G1 sound build')
        stock[engine] = (target if target.is_file() else local).read_bytes()
        if local.exists() and local.read_bytes() != stock[engine]:
            raise ValueError(f'{path} belongs to another firmware build')
    buf.extend(art_block(stock, len(buf)))
    programs = {}
    identities = {0}
    for i, (folder, cfg) in enumerate(configs):
        identity = zlib.crc32(folder.name.encode())
        if identity in identities:
            raise ValueError('sound ID collision; rename the directory')
        identities.add(identity)
        engine = ENGINES.index(cfg['engine'])
        display, path = display_paths(cfg, folder)
        if cfg['display'] is None or cfg['display'] in ENGINES:
            cfg['display'] = f'{ENGINES[display]}/display.g1f' if display != 255 else path
            if display != 255 and path:
                cfg['overlay'] = path
            sources[f'{folder.name}/config.json'] = json.dumps(cfg, indent=2)+'\n'
        algo = cfg.get('algorithm', 255)
        knobs = cfg.get('knobs', [255]*4)
        if ('algorithm' in cfg and (type(algo) is not int or not 0 <= algo < (9 if engine == 9 else 8))
                or 'knobs' in cfg and (len(knobs) != 4 or any(type(k) is not int or not 0 <= k <= 100 for k in knobs))
                or not re.fullmatch('[ -~]{1,15}', cfg['name'])):
            raise ValueError(f'invalid preset: {folder}')
        program = offset = packed = raw = 0
        if path and path not in programs:
            forth = tree/path
            ext = forth.with_name('extension.c')
            if (not forth.is_file() or forth.is_symlink() or forth.parent.is_symlink() or
                    ext.is_symlink() or path not in sources):
                raise ValueError(f'missing or unsafe display: {path}')
            code = compile_display(forth.read_text(), ext.exists())
            coded = compress(code)
            program = len(buf)
            buf.extend(struct.pack('<HH', len(code), len(coded)) + coded)
            if ext.exists():
                data = module(ext, out, elf)
                coded = compress(data)
                offset, packed, raw = len(buf), len(coded), len(data)
                buf.extend(coded)
            programs[path] = program, offset, packed, raw
        if path:
            program, offset, packed, raw = programs[path]
        ENTRY.pack_into(buf, HEADER.size + i*ENTRY.size, cfg['name'].encode(), engine, algo,
                        display, *knobs, cfg['listed'], identity, program, offset, packed, raw)
    start = len(buf)
    buf.extend(zlib.compress(json.dumps(sources, sort_keys=True).encode(), 9))
    HEADER.pack_into(buf, 0, b'G1FS', b'SND2', len(buf), len(configs), samples, samples+83276, start, 0)
    struct.pack_into('<I', buf, 28, zlib.crc32(buf[:28]+buf[32:]))
    (out/'sounds.g1fs').write_bytes(buf)
    print(f'SND2: {len(configs)} sounds, {len(buf)} bytes')
    return buf


def backup(path):
    """Verify the complete Companion snapshot before considering a replacement."""
    with zipfile.ZipFile(path) as archive:
        for name, limit in [('manifest.json', 65536), ('manifest.sha256', 128), ('flash.bin', 1048576)]:
            if archive.namelist().count(name) != 1 or archive.getinfo(name).file_size > limit:
                raise ValueError('missing, duplicate or oversized backup entry: '+name)
        manifest = archive.read('manifest.json')
        if hashlib.sha256(manifest).hexdigest() != archive.read('manifest.sha256').decode().strip():
            raise ValueError('backup manifest checksum mismatch')
        meta = json.loads(manifest)
        flash = archive.read('flash.bin')
    if (meta['model'] != 'FM-1' or meta['firmware'] != 'G1' or meta['map'] not in (2, 3, 4) or
            not re.fullmatch(r'FM-1_471[0-9]*', meta['identity']) or meta['protocol'] != 1 or
            meta['source'] != 'G1 USB-MIDI' or meta['page_size'] != 256 or
            len(flash) != meta['size'] or len(flash) != 1048576 or not meta['flash_read'] or
            hashlib.sha256(flash).hexdigest() != meta['sha256'] or zlib.crc32(flash) != meta['crc32']):
        raise ValueError('invalid Companion backup')
    return flash, meta


def extract(volume, tree):
    if volume.suffix == '.zip':
        flash, meta = backup(volume)
        if meta['map'] < 3:
            raise ValueError('backup predates SND1')
        app = bytearray(flash[0x4000:pkg.FLASH_SIZE])
        pkg.sfc(app, 0, len(app), 0, pkg.KEY)
        start = app.find(b'G1FSSND2', 0x120)
        if start < 0:
            start = app.find(b'G1FSSND1', 0x120)
        if start < 0:
            raise ValueError('no sound directory')
        data = app[start:start+HEADER.unpack_from(app, start)[2]]
    else:
        data = volume.read_bytes()
    magic, profile, n, count, samples, drums, start, crc = HEADER.unpack_from(data)
    if (magic != b'G1FS' or profile not in (b'SND1', b'SND2') or n != len(data) or
            samples != HEADER.size + count*ENTRY.size or drums != samples+83276 or
            not drums+25696 <= start < n or zlib.crc32(data[:28]+data[32:]) != crc):
        raise ValueError('invalid SND1 volume')
    files = json.loads(zlib.decompress(data[start:]))
    tree.mkdir(parents=True)
    for name, text in files.items():
        if not re.fullmatch(r'[a-z0-9_-]{1,32}/(config\.json|display\.fs|extension\.c)', name):
            raise ValueError('invalid source path')
        (tree/name).parent.mkdir(exist_ok=True)
        (tree/name).write_text(text)
    write_banks(tree, data[samples:samples+83272], data[drums:drums+25696])
    if profile == b'SND2':
        for owner, code in stock_files(data)[0].items():
            (tree/owner).mkdir(exist_ok=True)
            (tree/owner/'display.g1f').write_bytes(code)


def read_records(flash, first=None, mode='files', *, catalogue=False):
    if catalogue and first is None:
        raise ValueError('GFP2 requires a dynamic journal boundary')
    bundled = ROOT/'tools'/('read-catalogue' if catalogue else
                            'read-dynamic' if first is not None else 'read-fixed')
    if bundled.is_file():
        return subprocess.check_output([bundled, mode] + ([str(first)] if first is not None else []), input=flash)
    with tempfile.TemporaryDirectory(dir=os.environ.get('G1_TEMP', ROOT/'build')) as temp:
        reader = Path(temp)/'check_library'
        flags = ['-DG1_DYNAMIC'] if first is not None else []
        if catalogue:
            flags.append('-DG1_CATALOGUE=1')
        subprocess.run(['cc', '-O2', *flags, ROOT/'tools/check_library.c', '-o', reader], check=True)
        return subprocess.check_output([reader, mode] + ([str(first)] if first is not None else []), input=flash)


def packed_name(text):
    base, _, ext = text.partition('.')
    if not 1 <= len(base) <= 8 or len(ext) > 2 or text.endswith('.') or ' ' in text:
        raise ValueError('invalid G1FS name')
    alphabet = ' abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_'
    return sum(alphabet.index(c) << (6*i) for i, c in enumerate(base.ljust(8)+ext))


def default_name(k):
    return {0: 'work.g1', 33: 'settings.cf', 34: 'factory.bi'}.get(
        k, f'{k:02}.' + ('g1' if k <= 32 else 'bi' if k < 48 else 'sm'))


def projects(flash, first=None):
    records = read_records(flash, first)
    slots = {packed_name(default_name(k)): k for k in range(64)}
    files = {}
    while records:
        entry, size = struct.unpack_from('<QI', records)
        name = entry & ((1 << 60) - 1)
        # Preserve numeric application API; arbitrary names cannot overlap it.
        key = slots.get(name, (1 << 60) | name)
        if size > len(records)-12 or key in files:
            raise ValueError('incomplete GFP1 extraction')
        files[key] = records[12:12+size]
        records = records[12+size:]
    return files


def update(snapshot, build, tree, output):
    """Repackage without relinking G1. The existing OTA loader only writes
    the application slot, so the GFP1 projects stay at their original offsets."""
    flash, meta = backup(snapshot)
    if meta['map'] == 4:
        raise ValueError('map 4 requires G1 Companion')
    files = projects(flash)
    print(f'Validated {len(files)} GFP1 files, {sum(map(len, files.values()))} logical bytes')
    if output.exists():
        raise ValueError('choose a new output file')
    original, = build.glob('*.fwsc')
    raw = original.read_bytes()
    product = ''.join(chr(raw[48*i+47]-i-1) for i in range(20) if raw[48*i+47] != 125)
    if product != meta['identity']:
        raise ValueError('backup and target identities differ')
    executable = (build/'executable.bin').read_bytes()
    system = (build/'system.g1fs').read_bytes()
    prefix = executable + system + b'\xff'*(-len(system)%4)
    ota = (build/'loader/ota.bin').read_bytes()
    def package(sounds):
        image = prefix + sounds + b'\xff'*(-len(sounds)%4)
        if len(image) > pkg.APP_SLOT:
            raise ValueError(f'library exceeds slot by {len(image)-pkg.APP_SLOT} bytes')
        return pkg.ufw(pkg.flash_image(image, pkg.KEY), ota, product)
    if package((build/'sounds.g1fs').read_bytes()) != raw:
        raise ValueError('target build artifacts disagree')
    with tempfile.TemporaryDirectory(dir=build) as temp:
        data = pack(tree, Path(temp), elf=build/'g1.elf')
        candidate = package(data)
    with output.open('xb') as file:
        file.write(candidate)
    print(f'{len(prefix)} B executable + SYS2; {pkg.APP_SLOT-len(prefix)-len(data)} B before padding')
    print('Resident boot SHA256:', hashlib.sha256(flash[:0x4000]).hexdigest())


def verify(before, package, after):
    old, _ = backup(before)
    new, meta = backup(after)
    image = package.read_bytes()
    if meta['map'] != 3 or old[:0x4000] != new[:0x4000] or old[0xff000:] != new[0xff000:]:
        raise ValueError('unexpected map, boot or factory sector')
    if new[0x4000:pkg.FLASH_SIZE] != image[1044+0x4000:1044+pkg.FLASH_SIZE]:
        raise ValueError('application or sound readback mismatch')
    if projects(old) != projects(new):
        raise ValueError('GFP1 files differ; compare snapshots before accepting the migration')
    print('Application and sound slot match; resident boot and factory sector unchanged')


if __name__ == '__main__':
    {'init': init, 'pack': pack, 'extract': extract, 'update': update,
     'verify': verify}[sys.argv[1]](*map(Path, sys.argv[2:]))
