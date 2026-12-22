"""Replay stock musical workloads during continuous MTP reads on the RTOS host.

Run after ./build.sh --freertos --forth --host. Only the packet endpoints
are fake; the same protocol and Storage worker as the target serve requests.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tests/trace'))
from run import replace, run

STAGE = ROOT/'build/freertos-forth-host'
PEER = r'''
static unsigned op = 0x1002, tid, handle, downloads, wire_n, start_at, last_at, truncated;
static uint8_t wire[FS_MAX + 64];
static unsigned mtp_usb_epoch(void) { return 1; }
static unsigned mtp_usb_session(void) { return 1; }
static void mtp_usb_pause(int on) { (void)on; }
static int mtp_usb_rx(unsigned e, uint8_t *dst)
{
    unsigned size = op == 0x1007 ? 24 : 16;
    if (e != 1 || plat_ms() < 500) return -1;
    memset(dst, 0, size);
    wr32(dst, size);
    wr32(dst+4, op*65536 + 1);
    wr32(dst+8, tid++);
    wr32(dst+12, op == 0x1007 ? ~0u : op == 0x1002 ? 1 : handle);
    return (int)size;
}
static int mtp_usb_tx(unsigned e, const uint8_t *src, unsigned n)
{
    if (e != 1 || n > 64 || n > sizeof wire - wire_n) abort();
    if (!(plat_ms() % 7)) return 0;
    if (n) memcpy(wire + wire_n, src, n);
    wire_n += n;
    if (wire_n < 12) return 1;
    unsigned data = wire[4] == 2 ? rd32(wire) : 0;
    if (!n && wire_n < data) truncated = wire_n; /* changed root, early ZLP */
    if (truncated) data = truncated;
    if (wire_n < data + 12) return 1;
    if (wire_n != data + 12 || rd32(wire+data+8) != tid-1) abort();
    unsigned status = rd32(wire+data+4) >> 16;
    if (status == 0x2001 && op == 0x1007 && data >= 20) {
        handle = rd32(wire+16);
        op = 0x1009;
    } else {
        if (status == 0x2001 && op == 0x1009) {
            if (data < 24 || rd32(wire+12) != WORK_MAGIC) abort();
            if (!downloads++) start_at = plat_ms();
            last_at = plat_ms();
        }
        op = 0x1007; /* enumerate again, including after a changed root */
    }
    if (truncated && status != 0x2007) abort();
    truncated = wire_n = 0;
    return 1;
}
static int mtp_usb_event(unsigned e, const uint8_t *src, unsigned n)
{
    (void)src;
    return e == 1 && n == 16;
}
static void check_reads(void)
{
    FILE *f = fopen("reads", "w");
    if (!f || downloads < 5 || last_at - start_at < 3000) abort();
    fprintf(f, "%u downloads between %u and %u ms", downloads, start_at, last_at);
    fclose(f);
}
'''

with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='mtp-music-') as tmp:
    root = Path(tmp)
    for folder in ('app', 'base', 'core'):
        shutil.copytree(STAGE/folder, root/folder, ignore=shutil.ignore_patterns('build', '.git'))
    (root/'docs/img').mkdir(parents=True)
    shutil.copyfile(ROOT/'docs/img/cozy.png', root/'docs/img/cozy.png')
    header = root/'app/app.h'
    header.write_text('#define G1_MTP 1\n' + header.read_text())
    app = root/'app/app.c'
    replace(app, '#include "mtp_protocol.h"', PEER + '\n#include "mtp_protocol.h"')
    replace(app, '    work_boot(safe);', '''    work_boot(safe);
    mtp_reset();
    if (atexit(check_reads)) abort();''')
    env = dict(os.environ, G1_SYNC_REPLAY='1')
    subprocess.run([sys.executable, 'base/tools/build.py', 'app', '--host'], cwd=root,
                   check=True, stdout=subprocess.DEVNULL, timeout=120)
    for case, files in [('stems', ['stems.wav', 'stems_mute.wav']), ('export', ['export.syx'])]:
        for folder, name in ((STAGE, 'ref'), (root, 'busy')):
            try:
                run(folder/'app/build/host/g1_host', ROOT/f'tests/{case}.txt', root/(case+name), env)
            except subprocess.CalledProcessError:
                print((root/(case+name)/'log').read_text()[-800:], file=sys.stderr)
                raise
        busy = root/(case+'busy')
        for name in files + ['midi_out.txt']:
            data = (root/(case+'ref')/name).read_bytes()
            assert data and data == (busy/name).read_bytes(), name
        print(case, (busy/'reads').read_text(), 'identical', *files, 'and MIDI')
