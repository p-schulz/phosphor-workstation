#!/bin/sh
# Builds PHOSPHOR on Debian / Raspberry Pi OS (64-bit, with desktop): installs the packages, sets the
# real-time limits for the audio group, configures, builds and runs the tests.
#
#   tools/setup-linux.sh [release|debug]     (default: release)
#
# Needs internet access for the packages (apt) and sudo. The pinned dependencies come from GitHub, or from
# deps/ when the tree was unpacked from tools/pack-offline.sh (USB stick); then GitHub is not needed.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
CONFIG=${1:-release}
cd "$ROOT"

# Debian 11 (bullseye) and older lack CMake >= 3.25 and a recent enough GCC, and bullseye's security
# updates ended on 2026-08-31 (packages there now fail to download).
if [ -r /etc/os-release ]; then
    . /etc/os-release
    case "${ID:-} ${ID_LIKE:-}" in
    *debian*)
        if [ "${VERSION_ID:-99}" -lt 12 ] 2>/dev/null; then
            echo "This is ${PRETTY_NAME:-Debian $VERSION_ID}. PHOSPHOR needs Debian 12 (bookworm) or newer:" >&2
            echo "flash a bookworm or trixie image (docs/linux.md, step 1)." >&2
            exit 1
        fi
        ;;
    esac
fi

echo "== Packages"
"$ROOT/tools/apt-update.sh" "${VERSION_CODENAME:-}" # also repairs stale sources and keys
sudo apt-get install -y build-essential cmake ninja-build git pkg-config \
    libasound2-dev \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
    libwayland-dev libxkbcommon-dev wayland-protocols libgl-dev libegl-dev \
    mesa-utils

echo "== Real-time limits (audio and MIDI threads; active after the next login)"
LIMITS=/etc/security/limits.d/95-phosphor.conf
if [ ! -f "$LIMITS" ]; then
    printf '@audio - rtprio 95\n@audio - memlock unlimited\n' | sudo tee "$LIMITS" >/dev/null
fi
if ! id -nG "$USER" | grep -qw audio; then
    sudo usermod -aG audio "$USER"
    echo "   added $USER to the audio group: log out and in once before running PHOSPHOR"
fi

echo "== Build ($CONFIG)"
MEM_MB=$(awk '/MemTotal/ {print int($2 / 1024)}' /proc/meminfo)
JOBS=$(nproc)
if [ "$MEM_MB" -lt 3000 ]; then
    JOBS=2 # the heavier files need ~700 MB each while compiling
fi
OFFLINE=""
if [ -d "$ROOT/deps" ]; then
    echo "   using the bundled dependency sources in deps/ (no GitHub access)"
    OFFLINE="-DFETCHCONTENT_FULLY_DISCONNECTED=ON"
    for d in "$ROOT"/deps/*/; do
        d=${d%/}
        n=$(basename "$d" | tr '[:lower:]' '[:upper:]')
        OFFLINE="$OFFLINE -DFETCHCONTENT_SOURCE_DIR_$n=$d"
    done
fi
# shellcheck disable=SC2086 # OFFLINE is a list of options
cmake --preset "linux-$CONFIG" -DPHOS_NATIVE=ON $OFFLINE # tuned for this board's CPU
cmake --build --preset "linux-$CONFIG" -j "$JOBS"

echo "== Tests"
if ctest --preset "linux-$CONFIG" -j "$JOBS"; then
    echo "== All tests passed."
else
    echo "== SOME TESTS FAILED: please send the output above."
fi
echo "Start PHOSPHOR with: tools/run-linux.sh"
