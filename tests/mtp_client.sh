#!/bin/sh
# Linux: link the real libmtp, interpose its synchronous libusb calls.
set -eu
cd "$(dirname "$0")/.."
deps=build/mtp-a0e946e
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c99 -O2 -Wall -Wextra -Werror -Wno-unused-function \
    -I"$deps/mtp/usr/include" -I"$deps/usb/usr/include" -Iapp \
    tests/mtp_client.c -Wl,--export-dynamic -l:libmtp.so.9 -o "$tmp/client"
timeout 20 "$tmp/client"
