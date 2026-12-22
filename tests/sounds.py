"""Round-trip a complete SND1 tree including a synthetic Companion readback."""
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
import sounds


def rejected(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError(f'accepted invalid input: {fn.__name__}')


def snapshot(path, flash):
    meta = json.dumps(dict(model='FM-1', firmware='G1', map=3, flash_read=True, size=len(flash),
                           crc32=zlib.crc32(flash), sha256=hashlib.sha256(flash).hexdigest())).encode()
    with zipfile.ZipFile(path, 'w') as archive:
        archive.writestr('flash.bin', flash)
        archive.writestr('manifest.json', meta)
        archive.writestr('manifest.sha256', hashlib.sha256(meta).hexdigest())


with tempfile.TemporaryDirectory(dir=ROOT/'build') as temp:
    root = Path(temp)
    tree = root/'sounds'
    sounds.init(tree)
    shutil.copytree(ROOT/'examples/sounds/moon', tree/'moon')
    (tree/'moon/extension.c').unlink()
    (tree/'moon/display.fs').write_text(': draw ( -- ) 120 120 42 level disc ;')
    cfg = tree/'cozy/config.json'
    cfg.write_text(json.dumps(dict(json.loads(cfg.read_text()), listed=False)))
    lib = sounds.pack(tree, root)
    entries = [sounds.ENTRY.unpack_from(lib, 32+i*44) for i in range(17)]
    assert entries[3][0].rstrip(b'\0') == b'MOON' and entries[3][1:3] == (3, 2)
    assert entries[-1][1] == 0 and not entries[-1][8]
    for bad in ('line', '1', 'ext0', 'nan 0 0 0 disc', '0 '*18+'disc '*4):
        rejected(sounds.compile_display, f': draw ( -- ) {bad} ;', False)
    flash = bytearray(b'\xff'*1048576)
    app = bytearray(b'\xff'*(sounds.pkg.FLASH_SIZE-0x4000))
    app[0x40000:0x40000+len(lib)] = lib
    sounds.pkg.sfc(app, 0, len(app), 0, sounds.pkg.KEY)
    flash[0x4000:sounds.pkg.FLASH_SIZE] = app
    snapshot(root/'backup.zip', flash)
    sounds.extract(root/'backup.zip', root/'restored')
    assert sounds.pack(root/'restored', root) == lib
    lib[-1] ^= 1
    (root/'bad.g1fs').write_bytes(lib)
    rejected(sounds.extract, root/'bad.g1fs', root/'bad')
    mixed = tree/'bard/samples/lute-00.adpcm'
    mixed.write_bytes(b'\0\0\xff' + mixed.read_bytes()[3:])
    rejected(sounds.pack, tree, root)
    print('SND1: visibility, priority, Forth, ADPCM, backup and corruption checks passed')
