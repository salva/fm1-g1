#!/bin/sh
# Linux: link the real libmtp, interpose its synchronous libusb calls.
set -eu
cd "$(dirname "$0")/.."
deps=build/mtp-a0e946e
mkdir -p build
tmp=$(mktemp -d build/mtp-client.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
export TMPDIR="$PWD/$tmp"
# Prefer installed headers; fall back to locally extracted development packages.
"${CC:-cc}" -std=c99 -O2 -Wall -Wextra -Werror -Wno-unused-function \
    -idirafter "$deps/mtp/usr/include" -idirafter "$deps/usb/usr/include" -Iapp \
    tests/mtp_client.c -Wl,--export-dynamic -l:libmtp.so.9 -o "$tmp/client"
timeout 20 "$tmp/client"
