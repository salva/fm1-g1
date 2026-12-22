"""Strict FM-1 replay: python3 tests/startup_boot.py JOB BUILD OUTPUT [mode].

JOB is a Companion plan replayed with migrate_loader.py. BUILD contains
the corresponding g1.elf. 'broken' erases the startup ROOT in the simulator
copy only; 'edited' expects a swap of cozy/plunk and both outputs off.
'corrupt' and 'oversize' damage the detached volume, not the SDK area.
'invalid' takes a prebuilt negative fixture (valid ROOT, missing dependency).
"""
import os
from pathlib import Path
import struct
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
job, build, out = map(Path, sys.argv[1:4])
mode = sys.argv[4] if len(sys.argv) > 4 else 'normal'
missing = {'invalid': 'buttons.bc', 'missing-code': 'moon.bc', 'missing-module': 'moon.pi'}
missing['missing-control'] = 'projects.bc'
assert mode in ('normal', 'broken', 'edited', 'reference', 'corrupt', 'oversize', 'bad-control',
                'browser', 'copy') or mode in missing
recovery = mode in ('broken', 'corrupt', 'oversize', 'bad-control') or mode in missing
out.mkdir()
flash = bytearray((job/'emulated.bin').read_bytes())
sys.path.insert(0, str(root/'base/tools'))
import fm1pkg_make as pkg

# Independent of Companion: derive the layout from the replayed NOR,
# then check the complete linked application and individual asset volume.
assert len(flash) == 1048576
mapped = bytearray(flash[0x4000:0x93000])
pkg.sfc(mapped, 0, len(mapped), 0, pkg.KEY)
size, = struct.unpack_from('<I', mapped, 40)
image = (build/'g1.bin').read_bytes()
assert len(image) == size and image == mapped[0x120:0x120+size]
end = 0x4120 + size + 1102
catalogue = image.endswith(b'G1CAT001')
detached = catalogue or image.endswith(b'G1KERN01')
if detached:
    assert (end+4095)//4096 < 0x50
    start = (end+31) & ~31
    assert flash[end:start] == b'\xff'*(start-end)
    total, = struct.unpack_from('<I', mapped, start-0x4000+12)
    end = start+total
    assert end <= 0x93000
    if catalogue:
        import c4_image
        sector, volume, paths, roots = c4_image.read(flash)
        assert sector == (end+4095)//4096
        assert mapped[start-0x4000:end-0x4000] == volume
    else:
        assert mapped[start-0x4000:end-0x4000] == (build/'extents.g1fs').read_bytes()
elif mode in ('corrupt', 'oversize'):
    raise ValueError('detached build required')
first = (end+4095)//4096
assert 0x50 <= first <= 0x71
if mode == 'corrupt':
    flash[end-1] ^= 1
if mode == 'oversize':
    # Preserve the SDK, change only the independent volume length.
    replacement = bytearray(mapped[start-0x4000:start-0x4000+32])
    struct.pack_into('<I', replacement, 12, 0xfffffffc)
    flash[start:start+32] = replacement
    pkg.sfc(flash, start, 32, 0x4000, pkg.KEY)
if mode == 'bad-control':
    c4_image.damage_control(flash)
elif mode in missing and catalogue:
    c4_image.rename_visible(flash, missing[mode], missing[mode].capitalize())
elif mode == 'broken' and catalogue:
    pos = roots['startup.fs']
    flash[pos:pos+256] = b'\xff'*256
elif mode == 'broken':
    # Lose only the startup root; work and all DATA records remain intact.
    alphabet = ' abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_'
    name = sum(alphabet.index(c) << (6*i) for i, c in enumerate('startup fs'))
    removed = 0
    for sector in (*range(first, 0xe0), *range(0xe5, 0xff)):
        for page in range(1, 15):
            pos = sector*4096 + page*256
            if (flash[pos:pos+5] == b'G1PG\2' and
                    struct.unpack_from('<Q', flash, pos+40)[0] == name | (1 << 60)):
                flash[pos:pos+256] = b'\xff'*256
                removed += 1
    assert removed == 1
(out/'flash.bin').write_bytes(flash)
(out/'job.fwsc').write_bytes((job/'migration.g1job').read_bytes()[36:])
notes = [60, 64, 67, 71, 72, 76, 79, 83]
keys = ','.join(f'{1400+i*100}:m90{note:02x}5f' for i, note in enumerate(notes))
if mode in ('browser', 'copy'):
    assert image.endswith(b'G1CTL001G1CAT001')
    keys = '1200:EDIT,1300:SAVE,1400:SAVE^,1500:EDIT^'
    if mode == 'copy':
        assert 'Projects/01.g1' not in paths
        keys += ',1700:SAVE,1800:SAVE^'
    notes = []
preset = 0 if mode == 'edited' else 16
if len(sys.argv) > 5:
    preset = int(sys.argv[5])
    assert mode == 'normal' and 0 <= preset <= 16
    if preset != 16:
        keys = f'1100:e6:{preset-16},'+keys
emu = root/'build/fm1-emu-0.6.0-linux-x86_64/fm1-live'
proc = subprocess.run([emu, '--fwsc', 'job.fwsc', '--flash', 'flash.bin', '--bench',
                       '6500' if recovery else '2700'], cwd=out, text=True,
                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90,
                      env=dict(os.environ, FM1_STRICT='1', FM1_DUMPRAM='ram.bin', FM1_BENCH_KEYS=keys))
(out/'log').write_text(proc.stdout)
proc.check_returncode()
ram = (out/'ram.bin').read_bytes()
symbols = subprocess.check_output(['readelf', '-sW', build/'g1.elf'], text=True)
objects = {x[7]: (int(x[1], 16)-0x1c00000, int(x[2], 0)) for line in symbols.splitlines()
           if len(x := line.split()) == 8 and x[3] == 'OBJECT'}


def value(key, offset=0):
    return struct.unpack_from('<I', ram, objects[key][0]+offset)[0]


for callback in ('stem_get', 'eng_midi_fn'):
    assert bool(value(callback)) == (not recovery and mode != 'edited'), callback
if recovery:
    assert not value('sound_count') and not value('pf.0') and not value('pf_audio_max')
    assert ram[objects['startup_recovery'][0]] == 1
    after = (out/'flash.bin').read_bytes()
    assert after[:0xe0000] == flash[:0xe0000]
    assert after[0xe5000:] == flash[0xe5000:]
    print(mode, 'recovery, no engine frames or journal changes')
else:
    start, size = objects['voices']
    gates = sorted(ram[j+2] for j in range(start, start+size, size//8) if ram[j+1])
    engine = 15 if mode == 'edited' else preset if preset < 4 else preset-1
    assert gates == notes and value('sound_count') == 17, (gates, value('sound_count'))
    assert value('cur_i') == engine and value('preset') == preset, (value('cur_i'),value('preset'))
    assert not value('ev_overflows') and 'starved: 0' in proc.stdout
    assert not value('fm1_lcd_timeouts') and value('g1_first') == first
    assert not value('scan.3'), 'input queue drops'
    if image.endswith(b'G1CTL001G1CAT001'):
        assert value('ctl_image')
        assert not value('control_state'), 'Control fault'
        if mode == 'browser':
            assert value('project') == 1
        if mode == 'copy':
            assert not value('project') and not value('control_result')
            assert value('control_store') == value('control_store', 8) == 1
            # Autosave leaves superseded roots; the compact seed oracle
            # deliberately rejects those. Use Companion's live reader.
            from c4_replay import updates
            before = updates.c4.read(bytes(flash))
            saved = updates.c4.read((out/'flash.bin').read_bytes())
            assert saved.roles()[1].data == saved.roles()[0].data
            assert saved.roles()[1].data.startswith(b'G1W1')
            for i, row in before.items():
                if row.backing not in ('work.g1', '01.g1'):
                    assert saved[i] == row
    base, length = objects['stacks']
    mark = struct.pack('<I', 0x4753544b)
    remaining = {}
    pos = base
    for task, n in zip(('idle','lcd','storage','comms','render'), (2048,4096,6144,4096,6144)):
        assert ram[pos:pos+8] == mark*2, task
        pos += 8
        remaining[task] = next((i for i in range(0,n,4) if ram[pos+i:pos+i+4] != mark), n)
        pos += n
    assert pos == base+length and min(remaining.values()) > 0
    bounds = {x[7]: int(x[1],16)-0x1c00000 for line in symbols.splitlines()
              if len(x := line.split()) == 8 and x[3] == 'NOTYPE'}
    for task, prefix in [('main','_ustack'), ('irq','_sstack')]:
        lo, high = bounds[prefix+'_lo'], bounds[prefix+'_top']
        remaining[task] = next((i-lo for i in range(lo, high, 4)
                                if ram[i:i+4] != b'PSTK'), high-lo)
        assert remaining[task] > 0, task
    lo, high = bounds['fm1_cpu1_ustack'], bounds['fm1_cpu1_ustack_top']
    remaining['dsp'] = next((i-lo for i in range(lo, high, 4)
                             if ram[i:i+4] != b'KM1C'), high-lo)
    assert remaining['dsp'] > 0, 'DSP stack exhausted'
    if notes:
        assert remaining['dsp'] < high-lo, 'no DSP activity during polyphony'
    (out/'stacks.txt').write_text(''.join(f'{k} {v}\n' for k,v in remaining.items()))
    if 'frame_stats.lcd_ticks' in objects:
        count = value('frame_stats.lcd_count')
        ticks = [value('frame_stats.lcd_ticks', 4*(i % 128)) for i in range(max(0,count-128),count)]
        intervals = [((b-a) & 0xffffffff)/24 for a,b in zip(ticks,ticks[1:]) if a >= 1400*24000]
        assert len(intervals) >= 5 and min(intervals) > 0
        (out/'intervals_us.txt').write_text(''.join(f'{t:.3f}\n' for t in intervals))
    if mode != 'reference':
        assert value('launch', 38*8) == (0 if mode == 'edited' else 3)
    print(mode, 'frames/draw_us/input_us/audio_us', value('pf.0'),
          round(value('pf.1') / value('pf.0'), 1), value('scan.1'), value('pf_audio_max'))
    assert value('scan.1') <= 8000
