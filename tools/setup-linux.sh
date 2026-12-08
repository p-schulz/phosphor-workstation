#!/bin/sh
# Builds PHOSPHOR on Debian / Raspberry Pi OS (64-bit, with desktop) or on Arch Linux and its derivatives
# (Manjaro, EndeavourOS, CachyOS, ...): installs the packages, allows real-time priority for the audio and
# MIDI threads, configures, builds and runs the tests.
#
#   tools/setup-linux.sh [release|debug] [--lv2-plugins]     (default: release)
#
# --lv2-plugins also installs a few light LV2 plugins from the distribution for testing plugin hosting
# (M10): x42-plugins, Dragonfly Reverb, MDA, setBfree and LSP. Each is tried on its own; one that the
# distribution does not have is skipped. LV2 hosting itself needs no package: lilv and the LV2 headers
# are built from source (from deps/ in the USB-stick archive).
#
# Needs internet access for the packages (apt / pacman) and sudo. The pinned dependencies come from GitHub,
# or from deps/ when the tree was unpacked from tools/pack-offline.sh (USB stick); then GitHub is not needed.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
CONFIG=release
LV2_PLUGINS=0
for arg in "$@"; do
    case $arg in
    release | debug) CONFIG=$arg ;;
    --lv2-plugins) LV2_PLUGINS=1 ;;
    *)
        echo "usage: tools/setup-linux.sh [release|debug] [--lv2-plugins]" >&2
        exit 2
        ;;
    esac
done
cd "$ROOT"

# Which package manager: from /etc/os-release, else from what is installed.
FAMILY=""
if [ -r /etc/os-release ]; then
    . /etc/os-release
    case " ${ID:-} ${ID_LIKE:-} " in
    *" arch "* | *" archarm "*) FAMILY=arch ;;
    *" debian "* | *" ubuntu "* | *" raspbian "*) FAMILY=debian ;;
    esac
fi
if [ -z "$FAMILY" ]; then
    if command -v pacman >/dev/null 2>&1; then
        FAMILY=arch
    elif command -v apt-get >/dev/null 2>&1; then
        FAMILY=debian
    else
        echo "This is ${PRETTY_NAME:-an unknown Linux}. setup-linux.sh knows Debian (apt) and Arch (pacman)." >&2
        echo "Install a C++20 compiler, CMake >= 3.25, Ninja, pkg-config and the ALSA, X11, Wayland and" >&2
        echo "GL development files, then build by hand (docs/linux.md, section 4: Debug build)." >&2
        exit 1
    fi
fi

# Debian 11 (bullseye) and older lack CMake >= 3.25 and a recent enough GCC, and bullseye's security
# updates ended on 2026-08-31 (packages there now fail to download).
if [ "$FAMILY" = debian ]; then
    if [ "${VERSION_ID:-99}" -lt 12 ] 2>/dev/null; then
        echo "This is ${PRETTY_NAME:-Debian $VERSION_ID}. PHOSPHOR needs Debian 12 (bookworm) or newer:" >&2
        echo "flash a bookworm or trixie image (docs/linux.md, step 1)." >&2
        exit 1
    fi
fi

echo "== Packages ($FAMILY)"
case "$FAMILY" in
debian)
    "$ROOT/tools/apt-update.sh" "${VERSION_CODENAME:-}" # also repairs stale sources and keys
    sudo apt-get install -y build-essential cmake ninja-build git pkg-config \
        libasound2-dev \
        libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
        libwayland-dev libxkbcommon-dev wayland-protocols libgl-dev libegl-dev \
        mesa-utils
    ;;
arch)
    # No -y: refreshing the package lists without upgrading (-Sy) leaves a partially upgraded system,
    # which Arch does not support. --needed leaves installed packages alone.
    # realtime-privileges: the "realtime" group with rtprio and memlock limits (Arch's usual way).
    if ! sudo pacman -S --needed --noconfirm base-devel cmake ninja git pkgconf \
        alsa-lib \
        libx11 libxrandr libxinerama libxcursor libxi \
        wayland libxkbcommon wayland-protocols libglvnd mesa \
        mesa-utils realtime-privileges; then
        echo "pacman failed. If it could not download (404) or reported conflicts, update the system" >&2
        echo "first with 'sudo pacman -Syu', then run this script again." >&2
        exit 1
    fi
    ;;
esac

if [ "$LV2_PLUGINS" = 1 ]; then
    echo "== LV2 test plugins ($FAMILY)"
    case "$FAMILY" in
    debian) PKGS="x42-plugins dragonfly-reverb-lv2 mda-lv2 setbfree lsp-plugins-lv2" ;;
    arch) PKGS="x42-plugins dragonfly-reverb mda.lv2 setbfree lsp-plugins-lv2" ;;
    esac
    for p in $PKGS; do
        case "$FAMILY" in
        debian) sudo apt-get install -y "$p" >/dev/null 2>&1 && ok=1 || ok=0 ;;
        arch) sudo pacman -S --needed --noconfirm "$p" >/dev/null 2>&1 && ok=1 || ok=0 ;;
        esac
        if [ "$ok" = 1 ]; then
            echo "   $p"
        else
            echo "   $p: not available here, skipped"
        fi
    done
fi

echo "== Real-time limits (audio and MIDI threads; active after the next login)"
case "$FAMILY" in
debian)
    RT_GROUP=audio
    LIMITS=/etc/security/limits.d/95-phosphor.conf
    if [ ! -f "$LIMITS" ]; then
        printf '@audio - rtprio 95\n@audio - memlock unlimited\n' | sudo tee "$LIMITS" >/dev/null
    fi
    ;;
arch)
    RT_GROUP=realtime # limits come with realtime-privileges (/etc/security/limits.d/99-realtime-privileges.conf)
    ;;
esac
if ! id -nG "$USER" | grep -qw "$RT_GROUP"; then
    sudo usermod -aG "$RT_GROUP" "$USER"
    echo "   added $USER to the $RT_GROUP group: log out and in once before running PHOSPHOR"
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
if grep -q "PHOS_HAVE_LV2" "build/linux-$CONFIG/build.ninja" 2>/dev/null; then
    echo "LV2 hosting: on. Scan plugins with: build/linux-$CONFIG/phosphor --scan-plugins"
else
    echo "LV2 hosting: OFF in this build (send the cmake output above)"
fi
echo "Start PHOSPHOR with: tools/run-linux.sh"
echo "Device setup (audio fixes, start with the desktop): tools/setup-device.sh"
