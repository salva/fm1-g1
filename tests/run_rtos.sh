#!/bin/sh
# Linux: actual FreeRTOS scheduler, ucontext instead of PI32v2 machine code.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
kernel=app/rtos/kernel
art="-DG1_FORTH=${G1_FORTH:-0}"
set -- -std=c99 -O2 -ffp-contract=off -Ibase/include -Iapp/rtos -I"$kernel/include" \
    "$kernel/tasks.c" "$kernel/list.c"
"${CC:-cc}" "$@" -DPLAT_HOST app/rtos/scheduler.c tests/rtos.c -o build/rtos-test
build/rtos-test
# Only the context switch runs on the host. Exercise the device LCD path.
"${CC:-cc}" -std=c99 -O2 -DPLAT_HOST -Ibase/include -Iapp/rtos -I"$kernel/include" \
    -c app/rtos/scheduler.c -o build/rtos-switch.o
"${CC:-cc}" "$@" "$art" -DG1_FREERTOS=1 -DG1_SLICES=1 build/rtos-switch.o core/*.c tests/display.c -lm -o build/rtos-display
timeout 30 build/rtos-display
"${CC:-cc}" "$@" -DPLAT_HOST app/rtos/scheduler.c tests/comms.c -o build/rtos-comms
timeout 30 build/rtos-comms
"${CC:-cc}" -std=c99 -O2 tests/usb_retry.c -o build/rtos-usb-retry
build/rtos-usb-retry
"${CC:-cc}" -std=c99 -O2 -DG1_FREERTOS "$art" -ffunction-sections -fdata-sections \
    -Wl,--gc-sections tests/g1fs.c core/artforth.c core/ui.c -o build/rtos-storage
build/rtos-storage
for test in control panic snapshots; do
    "${CC:-cc}" -std=c99 -O2 -ffp-contract=off "$art" core/*.c "tests/$test.c" -lm -o "build/rtos-$test"
    "build/rtos-$test"
done
variant=freertos
if [ "${G1_FORTH:-0}" = 1 ]; then
    variant=freertos-forth
    # panel_forth includes ui.c privately to compare the same UI snapshot.
    set -- tests/panel_forth.c
    for unit in core/*.c; do
        if [ "$unit" != core/ui.c ]; then set -- "$@" "$unit"; fi
    done
    "${CC:-cc}" -std=c99 -O2 -ffp-contract=off "$art" -DG1_SLICES=1 "$@" -lm -o build/rtos-panel
    build/rtos-panel
    ./build.sh --freertos --forth --host
else
    ./build.sh --freertos --host
fi
out=build/$variant-host/app/build/host
if [ "${FM1B_CPU2:-1}" = 0 ]; then
    out=build/$variant-host-single/app/build/host
fi
if [ "${G1_FORTH:-0}" = 1 ]; then
    "${CC:-cc}" -std=c99 -O2 -Wall -Wextra -Werror tests/arena.c -o build/arena-test
    build/arena-test
    python3 tests/browser.py "$out/g1_host"
fi
python3 tests/migrate.py "$out/g1_host"
python3 tests/g1.py "$out/g1_host"
for script in projects basic usbhost looppower export stems; do
    "$out/g1_host" "tests/$script.txt" "$out"
done
python3 tools/h1_loop_mid.py "$out/export.syx" "$out/export.mid" | grep 'h1 loop: 51 notes, 3 tracks'
python3 tools/h1_stems.py "$out/stems.wav" --check
./build.sh --host
mkdir -p "$out/bare/panel" "$out/scheduled"
python3 tests/panel.py app/build/host/g1_host "$out/bare/panel"
python3 tests/panel.py "$out/g1_host" "$out/scheduled"
if [ "${G1_FORTH:-0}" = 1 ]; then
    curved="bard lava tide twang orbit plunk turbo turbo-tape HOME"
    set --
    for inst in $curved; do set -- "$@" -x "$inst.png"; done
    diff -qr "$@" "$out/bare/panel" "$out/scheduled"
    for inst in $curved; do
        python3 tests/artdiff.py "$out/bare/panel/$inst.png" "$out/scheduled/$inst.png"
    done
else
    diff -qr "$out/bare/panel" "$out/scheduled"
fi
app/build/host/g1_host tests/stems.txt "$out/bare"
app/build/host/g1_host tests/export.txt "$out/bare"
cmp "$out/bare/export.syx" "$out/export.syx"
cmp "$out/bare/stems.wav" "$out/stems.wav"
cmp "$out/bare/stems_mute.wav" "$out/stems_mute.wav"
