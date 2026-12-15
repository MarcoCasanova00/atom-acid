#!/bin/sh
# Install atom-acid on the target box and make it start at boot.
# Void Linux (runit) by default; detects systemd if that is what runs PID 1.
set -eu

cd "$(dirname "$0")/.."

if [ ! -e /dev/fb0 ]; then
    echo "warning: /dev/fb0 not present; install on the Atom, not on this host" >&2
fi

echo "== building (ALSA target)"
make USE_ALSA=1

echo "== installing binary"
install -d /usr/local/bin
install -m 0755 build/atom-acid /usr/local/bin/atom-acid

echo "== installing MC-303 drum kit (groovebox)"
install -d /usr/share/atom-acid
if [ -f data/drumkit.bin ]; then
    install -m 0644 data/drumkit.bin /usr/share/atom-acid/drumkit.bin
    echo "   drumkit.bin -> /usr/share/atom-acid/"
else
    echo "   warning: data/drumkit.bin missing; groovebox uses the synthesized kit" >&2
fi
if [ -f data/wavetables.bin ]; then
    install -m 0644 data/wavetables.bin /usr/share/atom-acid/wavetables.bin
    echo "   wavetables.bin -> /usr/share/atom-acid/"
else
    echo "   warning: data/wavetables.bin missing; WAVE programs use the built-in tables" >&2
fi

echo "== seeding MIDI patterns (only if folder is empty)"
LIVE_MIDI=""
if [ -n "${HOME:-}" ]; then
    LIVE_MIDI="$HOME/.atom-acid/midi"
else
    LIVE_MIDI="/var/lib/atom-acid/midi"
fi
mkdir -p "$LIVE_MIDI"
if [ -n "${HOME:-}" ]; then
    BANK_DIR="$HOME/.atom-acid"
else
    BANK_DIR="/var/lib/atom-acid"
fi
mkdir -p "$BANK_DIR"
if [ -f data/td3-patterns.dat ] && [ ! -f "$BANK_DIR/patterns.dat" ]; then
    cp data/td3-patterns.dat "$BANK_DIR/patterns.dat"
    echo "   seeded TD-3 pattern bank -> $BANK_DIR/patterns.dat"
fi
if ls "$LIVE_MIDI"/*.mid >/dev/null 2>&1; then
    echo "   live folder already has patterns; leaving them untouched"
else
    if ls midi/*.mid >/dev/null 2>&1; then
        cp midi/*.mid "$LIVE_MIDI"/
        echo "   copied shipped patterns to $LIVE_MIDI"
    fi
fi

if [ -d /etc/sv ] && [ -d /var/service ]; then
    echo "== installing runit service"
    install -d /etc/sv/atom-acid
    install -m 0755 deploy/atom-acid-run /etc/sv/atom-acid/run
    # The instrument owns VT1, so retire the getty there (tty2..tty6 stay).
    sv down agetty-tty1 2>/dev/null || true
    rm -f /var/service/agetty-tty1
    ln -sfn /etc/sv/atom-acid /var/service/atom-acid
    sv up atom-acid 2>/dev/null || true
    echo "installed. Reboot, or run: sv restart atom-acid"
elif [ -d /etc/systemd/system ]; then
    echo "== installing systemd unit"
    install -m 0644 deploy/atom-acid.service /etc/systemd/system/atom-acid.service
    systemctl disable --now getty@tty1.service 2>/dev/null || true
    systemctl daemon-reload
    systemctl enable --now atom-acid.service
    echo "installed. Reboot, or run: systemctl restart atom-acid"
else
    echo "no runit or systemd found; binary installed, start it yourself" >&2
fi
