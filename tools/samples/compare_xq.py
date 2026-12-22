#!/usr/bin/env python3
"""Offline BARD/TWANG audition. Never rewrite the firmware banks.

Build dbry/adpcm-xq (2000733c) with:
  cc -O3 -shared -fPIC adpcm-lib.c adpcm-dns.c -lm -o libxq.so
Run: python3 tools/samples/compare_xq.py /path/to/libxq.so build/xq
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
import csv
import ctypes as c
from pathlib import Path
import re
import subprocess

import numpy as np
from scipy import signal

import build
import dsp
import sources


def zones():
    text = (Path(build.ROOT) / 'core/smp_data.c').read_text()
    rows = text.split('const SmpZone smp_zones')[1].split('};')[0]
    meta = sorted(tuple(float(x.rstrip('uf')) for x in line.split(', '))
                  for line in re.findall(r'    \{([^{}]+)\}', rows))
    blob = bytes(map(int, re.findall(r'\d+', text.split('const uint8_t smp_data')[1].split('{')[1].split('}')[0])))
    items = [(name, kind, opt, src) for name, kind, _, opt, entries in sources.BANKS for src in entries]
    assert len(items) == len(meta) == 56
    for i, ((off, n, loop, key, gain, g, t60, pre), (name, kind, opt, src)) in enumerate(zip(meta, items)):
        yield i, name, kind, opt, src, int(loop), key, g, t60, pre, blob[int(off):int(off+n)]


def original(kind, opt, src, g, t60, length):
    """Recreate the floating-point cut before quantization, using the shipped string fit."""
    url = src[1]
    if kind == 'pluck':
        x = dsp.load(build.fetch(url))
        x = x[dsp.onset(x):]
        x = x / np.abs(x[:dsp.SR // 2]).max()
        f0 = dsp.f0_any(x[int(.08*dsp.SR):int(.45*dsp.SR)])
        return dsp.down2(build.excite(x, 2 * length, f0, g, t60))
    cuts = []
    encode = build.encode

    def capture(y):
        cuts.append(y.copy())
        return encode(y)

    build.encode = capture
    try:
        build.make_loop(url, opt, src[2])
    finally:
        build.encode = encode
    return cuts[0]


def codec(lib, pcm, rate, bits, shaping, weight=None):
    ptr = c.c_void_p
    lib.adpcm_create_context.restype = ptr
    lib.adpcm_encode_block_ex.argtypes = [ptr, ptr, ptr, ptr, c.c_int, c.c_int]
    lib.adpcm_decode_block_ex.argtypes = [ptr, ptr, c.c_size_t, c.c_int, c.c_int]
    lib.adpcm_free_context.argtypes = [ptr]
    # Independent attack and loop blocks. Each starts with a predictor/index
    # header, so wrapping requires no seeking or prediction from the last turn.
    align = 32 if bits == 5 else 8
    x = np.pad(pcm, (0, (1-len(pcm)) % align), mode='edge')
    buf = c.create_string_buffer(4 + (len(x)-1)*bits//8)
    size = c.c_size_t()
    ctx = lib.adpcm_create_context(1, rate, 6, shaping)
    try:
        if weight is not None:
            lib.adpcm_set_shaping_weight(ptr(ctx), c.c_double(weight))
        ok = lib.adpcm_encode_block_ex(ctx, buf, c.byref(size), x.ctypes.data, len(x), bits)
        if not ok or size.value != len(buf):
            raise RuntimeError('ADPCM block size mismatch')
    finally:
        lib.adpcm_free_context(ctx)
    y = np.empty_like(x)
    if lib.adpcm_decode_block_ex(y.ctypes.data, buf, len(buf), 1, bits) != len(x):
        raise RuntimeError('ADPCM sample count mismatch')
    return buf.raw, y[:len(pcm)]


def preview(samples, loop, rate, key, g, t60):
    """Dry single-zone sound at recorded pitch, before preset processing."""
    n = 2 * dsp.SR
    if loop == len(samples):
        sound = build.pluck_note(dsp.up2(samples), dsp.hz(key), g, t60, 0, n)
    else:
        tiled = np.concatenate([samples[:loop], np.resize(samples[loop:], 2 * rate - loop)])
        sound = signal.resample_poly(tiled, dsp.SR // rate, 1)
    sound[-2205:] *= np.linspace(1, 0, 2205)
    return sound


def snr(ref, x):
    return 10 * np.log10(np.dot(ref, ref) / np.dot(ref-x, ref-x))


def run(job):
    args, zone = job
    i, name, kind, opt, src, loop, key, g, t60, pre, stored = zone
    rate = opt.get('rate', dsp.ZSR)
    ref = original(kind, opt, src, g, t60, len(stored))
    q, lift, pk = build.encode(ref)
    if len(ref) != len(stored) or lift != pre:
        raise ValueError(f'{name} {i}: source cut changed ({len(ref)}, {lift} vs {len(stored)}, {pre})')
    original_bytes = np.frombuffer(stored, dtype=np.uint8)
    # µ-law de-emphasis state continues across the seam on the FM-1.
    mu = build.decode(original_bytes, pre) * pk
    if loop < len(mu):
        repeated = np.concatenate([original_bytes[:loop], np.resize(original_bytes[loop:], 2*rate-loop)])
        mu_sound = signal.resample_poly(build.decode(repeated, pre) * pk, dsp.SR // rate, 1)
        mu_sound[-2205:] *= np.linspace(1, 0, 2205)
    else:
        mu_sound = preview(mu, loop, rate, key, g, t60)
    sounds = {'ref': preview(ref, loop, rate, key, g, t60), 'mu': mu_sound}
    row = dict(zone=i, bank=name, kind=kind, key=round(key + 12*np.log2(rate/dsp.ZSR), 2),
               samples=len(ref), loop=loop, rate=rate, mu_mismatch=int(np.sum(q != original_bytes)),
               mu=snr(sounds['ref'], mu_sound), mu_raw=snr(ref, mu))
    scale = np.max(np.abs(ref)) / 32000
    pcm = np.rint(ref / scale).astype(np.int16)
    lib = c.CDLL(str(args.library.resolve()))
    decoded_cuts = {'ref': ref}
    for bits in (4, 5):
        label = f'x{bits}'
        choices = []
        for mode, shaping in [('flat', 0), ('dynamic', 0x200)]:
            parts = (pcm,) if loop == len(pcm) else (pcm[:loop], pcm[loop:])
            blocks, outputs = zip(*(codec(lib, p, rate, bits, shaping) for p in parts))
            decoded = np.concatenate(outputs) * scale
            sound = preview(decoded, loop, rate, key, g, t60)
            score = snr(sounds['ref'], sound)
            row[label+'_'+mode] = score
            choices.append((score, mode, sound, b''.join(blocks), snr(ref, decoded), decoded))
        score, mode, sounds[label], packed, raw_score, decoded_cuts[label] = max(choices, key=lambda x: x[0])
        row.update({label: score, label+'_mode': mode, label+'_bytes': len(packed), label+'_raw': raw_score})
        (args.out / f'{i:02}-{label}.adpcm').write_bytes(packed)
    gain = .88 / max(np.abs(x).max() for x in sounds.values())
    for label, x in sounds.items():
        build.write_wav(str(args.out / f'{i:02}-{label}.wav'), x * gain)
    row['scale'] = scale
    for label, cut in decoded_cuts.items():
        (cut / pk).astype('f4').tofile(args.out / f'{i:02}-{label}.f32')
    return row


def instrument_renders(out, rows):
    """Run the same MIDI note through the host engine with predecoded samples.

    The µ-law case still executes the unmodified reader. Use the same zone
    gain in every case. This measures sound, not on-device decoding cost.
    """
    core = Path(build.ROOT) / 'core'
    reader = (core / 'smp.c').read_text()
    before = 'e = smp_mu[d[idx++]] + pre * e;'
    assert reader.count(before) == 1
    reader = reader.replace(before, 'e = use_pcm ? pcm[z->off + idx++] : smp_mu[d[idx++]] + pre * e;')
    harness = out / 'reader.c'
    harness.write_text('static int use_pcm;\nstatic float pcm[162048];\n' + reader + r'''
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
int main(int argc, char **argv) {
    int inst = atoi(argv[1]), algo = atoi(argv[2]), note = atoi(argv[3]);
    use_pcm = argc == 5;
    if (use_pcm) {
        FILE *f = fopen(argv[4], "rb");
        assert(f && fread(pcm, sizeof pcm, 1, f) == 1);
        fclose(f);
    }
    h1_init(44100);
    h1_encoder(H1_ENC_PRESET, inst);
    h1_encoder(H1_ENC_ALGO, algo - h1_algorithm());
    assert(h1_instrument() == inst && h1_algorithm() == algo);
    int32_t buf[512];
    for (int i=0; i<552; i++) {
        if (i==208) h1_midi(0x90, note, 108);
        if (i==470) h1_midi(0x80, note, 0);
        h1_render(buf, 256);
        if (i>=208) fwrite(buf, sizeof buf, 1, stdout);
    }
}
''')
    exe = out / 'reader'
    subprocess.run(['cc', '-O2', '-std=c99', '-ffp-contract=off', '-I', core, harness,
                    *(p for p in core.glob('*.c') if p.name != 'smp.c'), '-lm', '-o', exe], check=True)
    for k in ('ref', 'x5', 'x4'):
        cuts = [np.fromfile(out / f'{i:02}-{k}.f32', dtype='f4') for i in range(len(rows))]
        blob = np.concatenate([np.pad(x, (0, -len(x) % 4)) for x in cuts])
        assert len(blob) == 162048
        blob.tofile(out / f'{k}.f32')
    bard = 'LUTE FOLKHARP PSALTERY CELLO FIDDLE SHAWM PIPES ORGAN'.split()
    twang = 'CONCERTHARP GUITAR_SOFT GUITAR_HARD SITAR BANJO KOTO BASS CELLO'.split()
    for row in rows:
        bank = row['bank']
        if bank == 'BASSBOW':  # drone only, no direct preset
            continue
        inst, algo = (12, bard.index(bank)) if bank in bard else (8, twang.index(bank))
        note = round(row['key']) + (12 if bank == 'BASS' else 0)
        sounds = {}
        for k in ('ref', 'mu', 'x5', 'x4'):
            cmd = [exe, str(inst), str(algo), str(note)]
            raw = subprocess.check_output(cmd if k == 'mu' else cmd + [out / f'{k}.f32'])
            sounds[k] = np.frombuffer(raw, dtype='i4').astype(float)
            if k != 'ref':
                row['engine_'+k] = snr(sounds['ref'], sounds[k])
        gain = .88 / max(np.abs(x).max() for x in sounds.values())
        for label, x in sounds.items():
            y = x.reshape(-1, 2) * gain
            y[-1024:] *= np.linspace(1, 0, 1024)[:, None]
            from scipy.io import wavfile
            wavfile.write(out / f'{row["zone"]:02}-engine-{label}.wav', dsp.SR, (y*32767).astype('<i2'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--jobs', type=int, default=5)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with ProcessPoolExecutor(args.jobs) as pool:
        rows = list(pool.map(run, [(args, zone) for zone in zones()]))
    instrument_renders(args.out, rows)
    with (args.out / 'scores.csv').open('w') as f:
        writer = csv.DictWriter(f, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)
    print('µ-law bytes differing from regenerated source:', sum(r['mu_mismatch'] for r in rows))
    for k in ('mu', 'x4', 'x5'):
        print(k, 'bytes', 162048 if k == 'mu' else sum(r[k+'_bytes'] for r in rows),
              'median', np.median([r[k] for r in rows]))
        for r in sorted(rows, key=lambda r: r[k])[:5]:
            print(r['zone'], r['bank'], r['key'], *(round(r[v], 2) for v in ('mu', 'x4', 'x5')))


if __name__ == '__main__':
    main()
