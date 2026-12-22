#!/bin/sh
# Build h1 with fm1-base (the submodule in base/, with felucca-bsp in base/bsp):
#   ./build.sh                    app/build/g1.fwsc, a development build (identity FM-1_47100)
#   ./build.sh --release 0.1.0    app/build/g1-0.1.0.fwsc (identity FM-1_471000100)
#   ./build.sh --host             the device app in fm1-base's host simulator (plain cc, no toolchain)
#   ./build.sh --freertos --forth [--host | --release 0.2.0]
#                                 build/freertos-forth[-host][-single]/app/build (FM1B_CPU2=0 for -single)
# The firmware needs JieLi's toolchain (JIELI_TOOLCHAIN) and the AC79 SDK (AC79_SDK): base/README.md.
set -eu
cd "$(dirname "$0")"
[ -f base/tools/build.py ] || git submodule update --init --recursive
if [ "${1:-}" = --freertos ]; then
    shift
    exec python3 tools/build_freertos.py "$@"
fi
if [ "${G1_MTP:-0}" = 1 ]; then
    echo "G1_MTP requires --freertos --forth and dynamic map 4" >&2
    exit 1
fi
exec python3 base/tools/build.py app "$@"
