"""Stage an independent fm1-base build, keeping the recovery binary intact."""
import fcntl
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

if {'--web', '--rfm1'}.intersection(sys.argv):
    sys.exit('Use the portable build for web/RFM1; the test port needs Linux ucontext.')

forth = '--forth' in sys.argv
build_args = [arg for arg in sys.argv[1:] if arg != '--forth']
name = 'freertos-forth' if forth else 'freertos'
control_host = os.getenv('G1_APP_HOST') == '1'
if control_host:
    if not forth or '--host' not in sys.argv:
        sys.exit('G1_APP_HOST requires --freertos --forth --host')
    name += '-app'
library = os.getenv('G1_SOUNDS')
dynamic_layout = os.getenv('G1_DYNAMIC') == '1'
tail_test = os.getenv('G1_TEST_TAIL') == '1'
mtp = os.getenv('G1_MTP') == '1'
extents = os.getenv('G1_EXTENTS') == '1'
startup = os.getenv('G1_INIT') == '1'
kernel = os.getenv('G1_KERNEL') == '1'
catalogue = os.getenv('G1_CATALOGUE') == '1'
control = os.getenv('G1_CONTROL') == '1'
if control and not catalogue:
    sys.exit('G1_CONTROL requires G1_CATALOGUE')
if catalogue and not kernel:
    sys.exit('G1_CATALOGUE requires G1_KERNEL')
if kernel and not startup:
    sys.exit('G1_KERNEL requires G1_INIT')
if startup and not extents:
    sys.exit('G1_INIT requires G1_EXTENTS')
if extents and not mtp:
    sys.exit('G1_EXTENTS requires the MTP map 4 build')
if mtp and (not dynamic_layout or tail_test or os.getenv('FM1B_CDC','0') != '0'):
    sys.exit('G1_MTP requires dynamic map 4 without the CDC console')
if tail_test and not dynamic_layout:
    sys.exit('G1_TEST_TAIL requires G1_DYNAMIC')
if dynamic_layout and not library:
    sys.exit('G1_DYNAMIC requires G1_SOUNDS')
if library:
    if not forth or '--host' in sys.argv or os.getenv('G1_XQ', 'assets/xq') != 'assets/xq':
        sys.exit('G1_SOUNDS requires a device --freertos --forth build with the default XQ geometry')
    name += '-sounds'
    if dynamic_layout:
        name += '-dynamic'
        if tail_test:
            name += '-tail-test'
        if mtp:
            name += '-mtp'
        if extents:
            name += '-gfx1'
            if startup:
                name += '-init'
                if kernel:
                    name += '-kernel'
                    if catalogue:
                        name += '-catalogue'
                        if control:
                            name += '-control'
bank = os.environ.get('G1_XQ', 'assets/xq')
if bank == '0':
    name += '-mu'
elif bank != 'assets/xq':
    name += '-xq'
if os.getenv('G1_BENCH_CC'):
    name += '-cc'
if '--host' in sys.argv:
    name += '-host'
if os.environ.get('FM1B_CPU2') == '0':
    name += '-single'
published = Path('build') / name
published.parent.mkdir(exist_ok=True)
lock = published.with_suffix('.lock').open('a')
fcntl.flock(lock, fcntl.LOCK_EX)
target = published.with_suffix('.stage')
target.mkdir(parents=True, exist_ok=True)
(target / 'docs/img').mkdir(parents=True, exist_ok=True)
shutil.copy('docs/img/cozy.png', target / 'docs/img')
for source in ('app', 'core', 'base'):
    dst = target / source
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(source, dst, ignore=shutil.ignore_patterns('build', 'node_modules', '.git', '__pycache__'))

internal = target / 'core/internal.h'
internal.write_text('#define G1_SLICES 1\n' + internal.read_text())
if bank != '0':
    from samples.stage_xq import stage
    stage(target / 'core', Path(bank))
if forth:
    core = target / 'core'
    define = '#define G1_FORTH 1\n'
    internal = core / 'internal.h'
    internal.write_text(define + internal.read_text())
    # Standalone sources and any early #if G1_FORTH need the flag before
    # their first directive, even if they include internal.h later.
    for source in core.glob('*.c'):
        text = source.read_text()
        first = next((line.strip() for line in text.splitlines() if line.lstrip().startswith('#')), '')
        if first != '#include "internal.h"':
            source.write_text(define + text)

# Only the staged FM-1 loop needs these hooks. Keep the patch checked against
# the pinned platform so a platform upgrade cannot quietly bypass a fence.
base = target / 'base'
subprocess.run(['git', 'apply', '--directory=' + str(base), 'tools/rtos-platform.patch'], check=True)

app = target / 'app'
if '--host' in sys.argv and forth:
    # Exact virtual-clock replays must not give Storage an extra worker
    # turn merely because the desktop descheduled us mid-draw. Keep the
    # normal host path and the device budget intact outside these replays.
    render = app / 'rtos/render.h'
    anchor = 'static void render_checkpoint(void)\n{'
    text = render.read_text()
    if text.count(anchor) != 1:
        sys.exit('Review host render checkpoint')
    render.write_text(text.replace(anchor, anchor + '\n    if (getenv("G1_SYNC_REPLAY")) return;'))
if os.getenv('G1_BENCH_CC'):
    # Simulator-only: route two unused CCs to the normal encoders. --bench
    # accepts TRS notes but does not deliver the USB preset-selection SysEx.
    ui = target / 'core/ui.c'
    marker = 'SMALL void h1_midi(uint8_t status, uint8_t d1, uint8_t d2)\n{'
    text = ui.read_text()
    assert text.count(marker) == 1
    ui.write_text(text.replace(marker, marker + '''
    if (status == 0xb0 && (d1 == 116 || d1 == 117)) {
        h1_encoder(d1 == 116 ? H1_ENC_PRESET : H1_ENC_ALGO, (int)d2 - 64);
        return;
    }'''))
header = app / 'app.h'
if mtp:
    subprocess.run([sys.executable, 'tools/mtp_usb.py', base], check=True)
    header.write_text('#define G1_MTP 1\n' + header.read_text())
header.write_text('#define G1_FREERTOS 1\n' + header.read_text())
if forth:
    header.write_text('#define G1_FORTH 1\n' + header.read_text())
if control_host:
    for path in (header, internal):
        path.write_text('#define G1_APP_HOST 1\n' + path.read_text())
    subprocess.run([sys.executable, 'tools/control_forth.py', core/'forth/projects.fs',
                    app/'control_image.h'], check=True)
config = app / 'fm1.toml'
if mtp:
    # Keep the hot UI and drawing primitives at their reference settings.
    # Size-optimize ORBIT in the drawer profile to retain 137 journal sectors.
    config.write_text('unity_opt = "z"\n' + config.read_text())
    driver = base/'tools/build.py'
    marker = 'units.append(("cc", *o2, *o2_more,'
    src = driver.read_text()
    if src.count(marker) != 1:
        sys.exit('Review per-unit optimization in build.py')
    units = ('sound_library.c', 'h1.c')
    if extents:
        units += ('tasks.c', 'list.c', 'scheduler.c', 'artpath.c', 'inst_orbit.c')
    driver.write_text(src.replace(marker, f'''size_units = {units!r}
            level = '-Oz' if f.name in size_units else '-Os' if f.name == 'ui.c' else '-O2'
            opts = [level if x == '-O2' else x for x in o2]
            units.append(("cc", *opts, *o2_more,'''))
text = config.read_text()
if os.environ.get('FM1B_CPU2') == '0':
    # fm1-base hashes sources, not environment overrides, into the crash ID.
    text = text.replace('cpu2 = true', 'cpu2 = false')
original = 'o2 = ["../core/*.c"]'
if text.count(original) != 1:
    sys.exit('Review FreeRTOS build inputs against app/fm1.toml')
config.write_text(text.replace(original, '''o2 = ["../core/*.c", "rtos/kernel/tasks.c", "rtos/kernel/list.c", "rtos/scheduler.c"]
include = ["rtos", "rtos/kernel/include"]
device_include = ["rtos/freestanding"]
asm = ["../base/ble/shim/ctx.S"]'''))
command = [sys.executable, str(base / 'tools/build.py'), str(app), *build_args]
if forth and '--host' not in sys.argv:
    import g1fs_system
    g1fs_system.install_hook(target)
    subprocess.run(command, check=True)
    g1fs_system.stage(target, library=bool(library))
    if control:
        import control_forth
        for path in (header, internal):
            path.write_text('#define G1_CTL_VM 1\n' + path.read_text())
        (app/'control_abi.h').write_text(control_forth.device_header())
    if extents:
        import gfx1
        gfx1.configure(target, Path(library))
        if startup:
            import dynamic
            with (target/'core/system_files.h').open('a') as init_header:
                init_header.write('#define G1_INIT 1\n')
                if kernel:
                    init_header.write('#define G1_KERNEL 1\n')
                if catalogue:
                    define = '#define G1_CATALOGUE 1\n'
                    init_header.write(define)
                    header.write_text(define + header.read_text())
            # The existing BSP safe loop owns USB without starting audio,
            # FreeRTOS or any application. Dispatch snapshots synchronously.
            main = target/'base/device/main_fm1.c'
            dynamic.replace(main, '    if (safe_mode)\n        safe_main();',
                            '''    if (safe_mode || last_start_failed() || !flash_ok || !g1_system_start()) {
        startup_recovery = 1;
        safe_main();
    }''')
            dynamic.replace(main, '"IT CRASHED TWICE"', '"CHECK STARTUP.FS"')
            dynamic.replace(main, '"WHILE STARTING."', '"OR THE BOOT LOG."')
            dynamic.replace(main, '"WEB INSTALLER."', '"G1 COMPANION."')
            dynamic.replace(main, 'if (ota_frame_get(&p, &n) && (log_frame(p, n) || CL_REQUEST(p, n) || DS_REQUEST(p, n)))',
                            '''discard_midi();
            if (usb.ota_req || usb.uboot_req) g1.token = 0;
            if (ota_frame_get(&p, &n) && (g1_request(p, n) || g1_live() ||
                    log_frame(p, n) || CL_REQUEST(p, n) || DS_REQUEST(p, n)))''')
    if library:
        # Both banks share their translation units with resident decoder
        # tables. Remove only the payloads, even on linkers merging rodata.
        for stem in ('plunk_data', 'smp_data'):
            source = core / (stem + '.c')
            before, body = source.read_text().split('const uint8_t ' + stem + '[')
            source.write_text(before + body.split('};', 1)[1])
        for path in (header, core / 'internal.h', core / 'sound_library.c'):
            path.write_text('#define G1_LIBRARY 1\n' + path.read_text())
        if dynamic_layout:
            import dynamic
            dynamic.stage(base, app)
            if tail_test:
                dynamic.tail_test(base, app)
            header.write_text('#define G1_DYNAMIC 1\n#define G1_SDK_BYTES 1102u\n' + header.read_text())
        panel = base / 'device/panel.c'
        old = 'plat_store_save(OBJ_PANEL, &panel, sizeof panel);'
        if panel.read_text().count(old) != 1:
            sys.exit('Review panel persistence hook')
        panel.write_text('static int library_save_panel(void);\n' +
                         panel.read_text().replace(old, 'if (!library_save_panel()) panel = old;'))
        hook = base / 'tools/build.py'
        marker = '    (OUT / (NAME + ".bin")).write_bytes(img)\n    errors, notes = check(img, syms, dis, rt)'
        src = hook.read_text()
        if src.count(marker) != 1:
            sys.exit('Review sound placement')
        hook.write_text(src.replace(marker, f'''    subprocess.run([sys.executable, {str(Path("tools/sounds.py").resolve())!r},
                    "pack", {str(Path(library).resolve())!r}, str(OUT.resolve())], check=True)
    img += (OUT / "sounds.g1fs").read_bytes()
    img += b"\\xff" * (-len(img) % 4)
''' + marker))
        if extents:
            # SYS2 and SND2 are host-side compiler intermediates only.
            suffix = repr(b'G1INIT01' if startup else b'') + ' + (OUT / "extents.g1fs").read_bytes()'
            if kernel:
                suffix = repr(b'G1CAT001' if catalogue else b'G1KERN01')
                if control:
                    suffix = repr(b'G1CTL001G1CAT001')
                # Insert into flash.bin before the SDK computes UFW checks.
                shutil.copy('tools/kernel_seed.py', base/'tools')
                dynamic.replace(hook, '    pkg = fm1pkg_make.ufw(fm1pkg_make.flash_image(img, fm1pkg_make.KEY),',
                                '''    import kernel_seed
    pkg = fm1pkg_make.ufw(kernel_seed.seed(fm1pkg_make, img, OUT),''')
            pack_args = ['--catalogue'] if catalogue else []
            dynamic.replace(hook, marker, f'''    (OUT / "g1.bin").write_bytes(img)
    subprocess.run([sys.executable, {str(Path("tools/gfx1.py").resolve())!r}, str(OUT.resolve()), *{pack_args!r}], check=True)
    img = (OUT / "executable.bin").read_bytes() + {suffix}
''' + marker)
result = subprocess.run(command)
if result.returncode:
    sys.exit(result.returncode)

if '--host' not in sys.argv:
    # fm1pkg_make.ufw: 20 identity markers before the first file at 0x400.
    # Compare the complete four SPL sectors with G1 7047d7a, including JLFS
    # metadata, not just the SDK's input file. Fail before publishing.
    package, = (app / 'build').glob('*.fwsc')
    with package.open('rb') as f:
        f.seek(0x400 + 20)
        boot = f.read(0x4000)
    if hashlib.sha256(boot).hexdigest() != 'f36f2ab8cd6f3ff14e4b4453a15909ff24132fbc9d76f81e70d42e532c0a99be':
        sys.exit('Boot sectors differ from the G1 reference image')
    print('Boot sectors 0..3 identical to G1 7047d7a')
    if dynamic_layout:
        if mtp:
            # Match app_init's aligned end including the SDK trailer. Never
            # quietly surrender a project sector to an optional interface.
            if kernel:
                import kernel_seed
                sys.path.insert(0, str(base/'tools'))
                import fm1pkg_make
                first = kernel_seed.verify(fm1pkg_make, package.read_bytes(), app/'build')
            else:
                size = (app/'build/g1.bin').stat().st_size
                first = (0x4120 + ((size + 3) & ~3) + 1102 + 4095) >> 12
            limit = 0x71 if startup else 0x72 if extents else 0x6d
            journal = 'GFP2' if catalogue else 'GFP1'
            print(f'MTP: first {journal} sector 0x{first:x} (limit 0x{limit:x})')
            if first > limit and os.getenv('G1_MTP_MEASURE') != '1':
                sys.exit('MTP exceeds the reference flash budget; G1_MTP_MEASURE=1 for experiments only')
        if (app/'build/loader/ota.bin').stat().st_size > 0x4d00:
            sys.exit('Migration loader overlaps retry receipt')
        data = package.read_bytes()
        if tail_test:
            # Never publish a Companion template for an unverified SPL layout.
            package.with_suffix('.simulation').write_bytes(b'TEST' + hashlib.sha256(data).digest() + data)
        else:
            # Named roots are not readable by older firmware. Bind this
            # capability into the template digest before offline migration.
            magic = b'G1K4' if kernel else b'G1I4' if startup else b'G1D4' if extents else b'G1N4'
            if catalogue:
                magic = b'G1C4'
            package.with_suffix('.g1update').write_bytes(magic + hashlib.sha256(magic+data).digest() + data)
        package.unlink()
        (app/'build/firmware.json').unlink(missing_ok=True)

# Only replace the previous successful build once the candidate passes.
old = published.with_suffix('.previous')
if old.exists():
    shutil.rmtree(old)
if published.exists():
    published.rename(old)
try:
    target.rename(published)
except OSError:
    if old.exists():
        old.rename(published)
    raise
print('FreeRTOS output:', published / 'app/build')
