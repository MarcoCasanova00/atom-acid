#!/bin/sh
# Headless regression test for the built-in VNC server.
# Needs: python3 + Pillow. Runs the server on a free-ish port, drives it with a
# strict RFB client, then shuts it down.
set -eu

cd "$(dirname "$0")/.."

port="${1:-$((5900 + ($$ % 90)))}"
out="${2:-/tmp/atom-acid-vnc}"
bin=build/atom-acid-vnc

if [ ! -x "$bin" ]; then
    make vnc
fi

"$bin" "$port" >/tmp/atom-acid-vnc-test.log 2>&1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT INT TERM

sleep 0.5
python3 tests/vnc_test.py "$port" "$out"
echo "vnc test passed"
