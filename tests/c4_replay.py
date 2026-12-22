"""C4 end-to-end migration fixtures. Never opens a device or runs update/resume."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import zipfile
import zlib

from c4_image import root, read

companion = root.parent/'g1-companion'
sys.path.insert(0, str(companion))
from fm1 import updates


def simulated(before, flash, path):
    with zipfile.ZipFile(before) as archive:
        meta = json.loads(archive.read('manifest.json'))
    meta.update(sha256=hashlib.sha256(flash).hexdigest(), crc32=zlib.crc32(flash), simulation=True)
    m = json.dumps(meta).encode()
    with zipfile.ZipFile(path, 'x', compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr('flash.bin', flash)
        z.writestr('manifest.json', m)
        z.writestr('manifest.sha256', hashlib.sha256(m).hexdigest())


def migrate(source, update, job, *options):
    cli = companion/'g1-companion'
    subprocess.run([cli, 'plan', update, source, job, *options], check=True)
    assert (job/'migration.g1job').read_bytes()[:4] == b'G1Q4'
    subprocess.run([sys.executable, root/'tests/migrate_loader.py', job], check=True)
    old, _ = updates.snapshot_data(source)
    flash = (job/'emulated.bin').read_bytes()
    assert old[:0x4000] == flash[:0x4000] and old[0xff000:] == flash[0xff000:]
    first, volume, paths, _ = read(flash)
    snapshot = job/'simulated.zip'
    simulated(source, flash, snapshot)
    subprocess.run([cli, 'verify', job, snapshot], check=True)
    rust = companion/'target/release/g1-core'
    for path in (source, snapshot):
        songs = subprocess.check_output([rust, 'songs', 'list', path])
        (job/(path.stem+'.songs.json')).write_bytes(songs)
        if path == source:
            previous = json.loads(songs)['proyectos']
        else:
            assert json.loads(songs)['proyectos'] == previous
    print(job.name, 'first', hex(first), len(volume), 'mapped bytes,', len(paths), 'objects')
    return paths


def run(build, out, boot):
    out.mkdir()
    update, = build.glob('*.g1update')
    assert update.read_bytes()[:4] == b'G1C4'
    control = (build/'g1.bin').read_bytes().endswith(b'G1CTL001G1CAT001')
    source = root/'core/forth/projects.fs'
    plunk = companion/'backups/init-20261222-221420/after.zip'
    device = root/'build/kernel-ref-9d5952a/device.zip'
    assert updates.snapshot_data(plunk)[0] == (root/'build/init4-job/emulated.bin').read_bytes()
    for label, src in [('device',device), ('plunk',plunk)]:
        before, _ = updates.snapshot_data(src)
        first, app = updates.layout(before)
        assets = updates.gfx_files(updates.gfx_tail(app))
        files = updates.sounds.projects(before, first)
        options = []
        if control:
            init = out/(label+'.fs')
            old_start = files[updates.STARTUP]
            assert old_start.count(b'\nengine\n') == 1
            files[updates.STARTUP] = old_start.replace(b'\nengine\n',b'\n"projects.bc" control\nengine\n')
            init.write_bytes(files[updates.STARTUP])
            options = ['--startup',init,'--control-source',source]
        paths = migrate(src, update, out/label, *options)
        visible = {p.split('/')[-1]: data for p,data in paths.items() if data is not None}
        for name, data in assets.items():
            assert visible[name] == data, name
        for k, data in files.items():
            name = 'startup.fs' if k == updates.STARTUP else updates.sounds.default_name(k)
            assert visible[name] == data, name
        assert sum(d is None for d in paths.values()) == 21
        if label == 'device':
            again = migrate(out/label/'simulated.zip', update, out/'again')
            assert paths == again
    edited = out/'edited.fs'
    init = visible['startup.fs']
    edited.write_bytes(init.replace(b'cozy.pr', b'TMP').replace(b'plunk.pr', b'cozy.pr')
                       .replace(b'TMP', b'plunk.pr').replace(b'midi-out stems', b''))
    assert edited.read_bytes() != init
    edited_paths = migrate(plunk, update, out/'edited', '--startup', edited,
                           *(['--control-source',source] if control else []))
    assert edited_paths == {k: edited.read_bytes() if k.split('/')[-1]=='startup.fs' else v
                            for k,v in paths.items()}
    if boot:
        def replay(mode):
            job = out/('edited' if mode == 'edited' else 'plunk')
            subprocess.run([sys.executable, root/'tests/startup_boot.py', job, build,
                            out/('boot-'+mode), mode], check=True)
        with ThreadPoolExecutor(4) as pool:
            modes = ['normal','edited','broken','invalid','oversize','corrupt',
                     'missing-code','missing-module']
            if control:
                modes += ['missing-control','bad-control','browser','copy']
            list(pool.map(replay, modes))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--no-boot', action='store_true')
    args = parser.parse_args()
    run(args.build.resolve(), args.output.resolve(), not args.no_boot)
