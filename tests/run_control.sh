#!/bin/sh
# Opt-in prototype: all commands are host-only, including injected faults.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
python3 app/control_spec.py
python3 tests/control_compile.py
set -- -std=c99 -O2 -ffp-contract=off -DG1_APP_HOST=1 -ffunction-sections \
    -fdata-sections -Wl,--gc-sections
"${CC:-cc}" "$@" -DG1_FORTH=1 tests/control_vm.c core/artforth.c -lm -o build/control-vm
build/control-vm
"${CC:-cc}" "$@" -DG1_FREERTOS tests/control_storage.c -o build/control-storage
build/control-storage
"${CC:-cc}" "$@" -DG1_FORTH=1 tests/control_fault.c core/*.c -lm -o build/control-fault
build/control-fault
G1_APP_HOST=1 ./build.sh --freertos --forth --host
stage=build/freertos-forth-app-host
python3 tests/browser.py "$stage/app/build/host/g1_host"
python3 tests/trace/run.py all --stage "$stage"
python3 tests/control_host.py
