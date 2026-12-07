#!/bin/sh
# Sets up the device after tools/setup-linux.sh has built PHOSPHOR: fixes for the Pi's built-in
# headphone output, PHOSPHOR's audio settings and the start with the desktop (docs/linux.md,
# sections 5 and Troubleshooting). Runs as the desktop user, no sudo. Safe to run again.
#
#   tools/setup-device.sh [--no-autostart]
#
# Built-in output (bcm2835 Headphones: Pi 4, CM4 / uConsole; a Pi 5 has no headphone jack):
#   - masks the fluidsynth login service: its silent stream holds PipeWire's quantum at ~128 frames,
#     below the 512 this output needs (undo: systemctl --user unmask fluidsynth)
#   - keeps the output from suspending when idle: closing / reopening it pops (undo: delete the
#     WirePlumber file named below, then systemctl --user restart wireplumber)
#   - PHOSPHOR audio: 48000 Hz (PipeWire's rate) and a buffer of at least 512 frames
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
AUTOSTART=1
for arg in "$@"; do
    case "$arg" in
    --no-autostart) AUTOSTART=0 ;;
    *)
        echo "usage: tools/setup-device.sh [--no-autostart]" >&2
        exit 2
        ;;
    esac
done
if [ "$(id -u)" -eq 0 ]; then
    echo "Run this as the desktop user, not root (it configures that user's session)." >&2
    exit 1
fi

CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}
SETTINGS=$CONFIG_HOME/phosphor/settings.json
CARD="bcm2835 Headphones"

# Writes $2 to file $1 if the content differs; returns 0 when the file changed.
write_if_changed() {
    if [ -f "$1" ] && [ "$(cat "$1")" = "$2" ]; then
        return 1
    fi
    mkdir -p "$(dirname "$1")"
    printf '%s\n' "$2" >"$1"
    return 0
}

if grep -q "\[Headphones *\]: bcm2835" /proc/asound/cards 2>/dev/null; then
    echo "== Built-in headphone output"

    if systemctl --user cat fluidsynth.service >/dev/null 2>&1; then
        if [ "$(systemctl --user is-enabled fluidsynth.service 2>/dev/null || true)" = masked ]; then
            echo "   fluidsynth login service: already masked"
        else
            # The package enables it for all users (/etc/systemd/user), so a user `disable` does not stick.
            systemctl --user stop fluidsynth.service || true
            systemctl --user mask fluidsynth.service
            echo "   fluidsynth login service: stopped and masked (it held the quantum at ~128 frames)"
        fi
    fi

    WP_VERSION=$(wireplumber --version 2>/dev/null | sed -n 's/.*libwireplumber \([0-9][0-9.]*\).*/\1/p' | head -1)
    case "$WP_VERSION" in
    0.4.*)
        WP_FILE=$CONFIG_HOME/wireplumber/main.lua.d/51-headphones-no-suspend.lua
        WP_RULE='-- Keep the Pi'"'"'s built-in PWM headphone output open: closing it after idle and reopening it
-- on the next stream pops in the headphones. Delete this file to restore the 5 s suspend.
-- Written by phosphor-workstation/tools/setup-device.sh.
table.insert(alsa_monitor.rules, {
  matches = {
    {
      { "node.name", "matches", "alsa_output.*" },
      { "alsa.card_name", "equals", "'"$CARD"'" },
    },
  },
  apply_properties = {
    ["session.suspend-timeout-seconds"] = 0,
  },
})'
        ;;
    "")
        WP_FILE=""
        echo "   WirePlumber not found: idle suspend left as it is (clicks possible)"
        ;;
    *)
        WP_FILE=$CONFIG_HOME/wireplumber/wireplumber.conf.d/51-headphones-no-suspend.conf
        WP_RULE='# Keep the Pi'"'"'s built-in PWM headphone output open: closing it after idle and reopening it
# on the next stream pops in the headphones. Delete this file to restore the 5 s suspend.
# Written by phosphor-workstation/tools/setup-device.sh.
monitor.alsa.rules = [
  {
    matches = [ { node.name = "~alsa_output.*", alsa.card_name = "'"$CARD"'" } ]
    actions = { update-props = { session.suspend-timeout-seconds = 0 } }
  }
]'
        ;;
    esac
    if [ -n "$WP_FILE" ]; then
        if write_if_changed "$WP_FILE" "$WP_RULE"; then
            systemctl --user restart wireplumber.service
            echo "   idle suspend off (WirePlumber $WP_VERSION): $WP_FILE"
        else
            echo "   idle suspend: already off ($WP_FILE)"
        fi
    fi

    if pgrep -x phosphor >/dev/null 2>&1; then
        echo "   PHOSPHOR is running and saves its settings on quit: quit it, then run this again" \
            "for the audio settings (or set AUDIO RATE 48000, AUDIO BUFFER 512 on Page S)"
    elif [ -f "$SETTINGS" ]; then
        # settings.json is written by PHOSPHOR (one key per line); both keys exist only under "audio".
        sed -i -e 's/"sampleRate": [0-9]*/"sampleRate": 48000/' \
            -e 's/"bufferFrames": \(32\|64\|128\|256\)\b/"bufferFrames": 512/' "$SETTINGS"
        echo "   PHOSPHOR audio: $(grep -oE '"(sampleRate|bufferFrames)": [0-9]+' "$SETTINGS" | tr '\n' ' ')"
    else
        mkdir -p "$(dirname "$SETTINGS")"
        printf '{\n  "schemaVersion": 1,\n  "audio": {\n    "sampleRate": 48000,\n    "bufferFrames": 512\n  }\n}\n' \
            >"$SETTINGS"
        echo "   PHOSPHOR audio: 48000 Hz, 512 frames (new $SETTINGS)"
    fi
else
    echo "== No built-in headphone output (bcm2835): audio fixes skipped"
fi

if [ "$AUTOSTART" -eq 1 ]; then
    echo "== Start with the desktop"
    LAUNCHER=$HOME/.local/bin/phosphor-autostart
    ENTRY=$CONFIG_HOME/autostart/phosphor.desktop
    if [ -e "$LAUNCHER" ] || [ -e "$ENTRY" ]; then
        echo "   already set up, left as it is ($LAUNCHER, $ENTRY)"
    else
        mkdir -p "$(dirname "$LAUNCHER")" "$(dirname "$ENTRY")"
        cat >"$LAUNCHER" <<EOF
#!/bin/sh
# Launched from $ENTRY after desktop login (tools/setup-device.sh).
sleep 3 # PipeWire / WirePlumber come up with the session
cd "$ROOT" || exit 1
exec tools/run-linux.sh >"\$HOME/.cache/phosphor-autostart.log" 2>&1
EOF
        chmod +x "$LAUNCHER"
        cat >"$ENTRY" <<EOF
[Desktop Entry]
Type=Application
Name=PHOSPHOR
Comment=Start the PHOSPHOR workstation after login
Exec=$LAUNCHER
Path=$ROOT
Terminal=false
X-GNOME-Autostart-enabled=true
EOF
        echo "   PHOSPHOR starts after the next login (switch off: delete $ENTRY)"
    fi
    if [ ! -x "$ROOT/build/linux-release/phosphor" ]; then
        echo "   note: build/linux-release/phosphor is missing; run tools/setup-linux.sh first"
    fi
fi
echo "== Done."
