#!/bin/sh
# Run from a checkout with the pinned BSP. No USB device is opened.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
python3 tests/mtp_usb.py
for fixture in store protocol roundtrip; do
    "${CC:-cc}" -std=c99 -O2 -Wall -Wextra -Werror -Wno-unused-function \
        "tests/mtp_$fixture.c" -o "build/mtp-$fixture"
    "build/mtp-$fixture"
done
sh tests/mtp_client.sh
