"""Replay a verified C4 conversion in reverse, using only the NOR simulator."""
from pathlib import Path
import shutil
import subprocess
import sys

from c4_replay import root, simulated, updates


def restore(job, template, out):
    source = job/'simulated.zip'
    current, _ = updates.snapshot_data(source)
    original, _ = updates.snapshot_data(job/'before.zip')
    assert current == (job/'emulated.bin').read_bytes()
    assert updates.is_catalogue(updates.layout(current)[1])
    first, app = updates.layout(original)
    assert updates.kernel_offset(app) is None
    files = updates.sounds.projects(original, first)
    _, loader, product, *_ = updates.template(template)
    raw = updates.receipt(current, bytearray(original), first, len(files), loader, product)
    out.mkdir()
    shutil.copyfile(source, out/'before.zip')
    # Keep the reverse fixture offline even though its target is I4.
    (out/'migration.g1job').write_bytes(b'G1Q4'+updates.job_envelope(raw)[4:])
    subprocess.run([sys.executable, root/'tests/migrate_loader.py', out], check=True)
    restored = (out/'emulated.bin').read_bytes()
    assert restored == original
    simulated(source, restored, out/'restored.zip')
    updates.verify(source, raw, out/'restored.zip')
    assert updates.sounds.projects(restored, first) == files
    print(job.name, 'restored all 256 sectors;', len(files), 'journal files')


if __name__ == '__main__':
    build, replay, out = (Path(arg).resolve() for arg in sys.argv[1:])
    template, = build.glob('*.g1update')
    out.mkdir()
    for label in ('device', 'plunk'):
        restore(replay/label, template, out/label)
    subprocess.run([sys.executable, root/'tests/startup_boot.py', out/'plunk',
                    root/'build/kernel-ref-2cac210', out/'boot'], check=True)
