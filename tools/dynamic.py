"""Adapt only the staged BSP. The SDK checkout and normal loader stay pinned."""
import shutil


def replace(path, old, new):
    text = path.read_text()
    if text.count(old) != 1:
        raise ValueError(f'review dynamic layout hook: {path} {old}')
    path.write_text(text.replace(old, new))


def stage(base, app):
    loader = base/'bsp/loader/loader.c'
    replace(loader, '#define FELUCCA_ID "ota-FM-1_900"', '#define FELUCCA_ID "ota-FM-1_904"')
    shutil.copy(app/'migrate_loader.h', loader.parent)
    replace(loader, '#include "ldr_core.c"', '#include "ldr_core.c"\n#include "migrate_loader.h"')
    replace(loader, 'if (ldr_session() == 0)', 'if (mig_session() == 0)')
    replace(loader, 'ldr_fast_hello();', '(void)0; /* full checked migration only */')
    replace(loader, 'FL_IN(off, n, 0x4000u, 0x97000u) || FL_IN(off, n, 0xE0000u, 0xFC000u)',
            'FL_IN(off, n, 0x4000u, 0xe0000u) || FL_IN(off, n, 0xe5000u, 0xff000u) || '
            'FL_IN(off, n, 0xe4000u, 0xe5000u)')
    # One runtime lower bound in SRAM for read/write checks and the plain
    # window. Initially disabled; established after SND1 validation.
    unity = base/'device/unity.c'
    replace(unity, '#include "fm1_flash.h"', '''static uint32_t g1_floor;
#define G1_DATA_OK(o,n) (g1_floor && (FL_IN(o,n,g1_floor,0xe0000u) || FL_IN(o,n,0xe5000u,0xff000u)))
#define FL_RANGE_OK(o,n) (G1_DATA_OK(o,n) || FL_IN(o,n,0xe0000u,0xe5000u))
#include "fm1_flash.h"
static int g1_plain_start(uint32_t first)
{
    g1_floor = first;
    if (!fl_plain_window_init()) return 0;
    g1_floor = 0;
    return -1;
}''')
    flash = base/'bsp/chip/fm1_flash.h'
    start = flash.read_text().index('static int fl_plain_window_init(void)')
    text = flash.read_text()
    body = text[start:].replace('FM1_FLASH_PLAIN_LO', 'plain_start')
    flash.write_text(text[:start] + body.replace('    uint32_t f = irq_save();', '''
    uint32_t plain_start = FM1_FLASH_PLAIN_LO;
#ifdef G1_DYNAMIC
    if (g1_floor) plain_start = g1_floor;
#endif
    uint32_t f = irq_save();''', 1))
    plat = base/'device/plat_fm1.c'
    for n in ('1u', '0x1000u', 'n'):
        replace(plat, f'PLAT_DATA_OK(off, {n})', f'G1_DATA_OK(off, {n})')
    # Compact JLFS using the SDK's actual trailer lengths. Keep the original
    # UFW transfer envelope as a non-installable base template.
    maker = base/'tools/fm1pkg_make.py'
    replace(maker, '    app = app + b"\\xFF" * (APP_SLOT - len(app))',
            '    slot = len(app)\n    assert len(cfg_tool) + 64 + len(eq) == 1102')
    text = maker.read_text()
    start, end = text.index('    blk = 0x120'), text.index('    area[32:')
    maker.write_text(text[:start] + text[start:end].replace('APP_SLOT', 'slot') + text[end:])
