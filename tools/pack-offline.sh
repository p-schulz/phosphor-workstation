#!/bin/sh
# Packs the committed source tree and the fetched dependency sources into one .tar.gz, for copying to a
# device by USB stick. tools/setup-linux.sh then builds from deps/ without GitHub access.
#
#   tools/pack-offline.sh [out.tar.gz]     (default: build/phosphor-<commit>.tar.gz)
#
# The dependency sources come from an existing build (build/mac-debug/_deps, else build/linux-debug/_deps;
# set PHOS_DEPS to use another). They include the LV2 stack (lv2, zix, serd, sord, sratom, lilv), so the
# device builds with LV2 hosting offline; that build must have had PHOS_PLUGINS on (the default) on macOS
# or Linux. Uncommitted changes and untracked files are not included.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEPS=${PHOS_DEPS:-}
if [ -z "$DEPS" ]; then
    DEPS=$ROOT/build/mac-debug/_deps
    [ -d "$DEPS" ] || DEPS=$ROOT/build/linux-debug/_deps
fi
REV=$(git -C "$ROOT" rev-parse --short HEAD)
OUT=${1:-$ROOT/build/phosphor-$REV.tar.gz}

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
TREE=$STAGE/phosphor-workstation

git -C "$ROOT" archive --prefix=phosphor-workstation/ HEAD | tar -x -C "$STAGE"

mkdir "$TREE/deps"
for name in nlohmann_json stb miniaudio r8brain signalsmith-linear signalsmith-stretch glfw libremidi catch2 vst3sdk \
    lv2 zix serd sord sratom lilv; do
    if [ ! -d "$DEPS/$name-src" ]; then
        echo "missing $DEPS/$name-src: configure a build first (cmake --preset mac-debug or linux-debug)" >&2
        exit 1
    fi
    # The VST3 SDK's example plugins (19 MB) are not needed for hosting.
    # Nor are the LV2 libraries' own tests and docs (built here without meson, from src/ and include/).
    case $name in
    lv2 | zix | serd | sord | sratom | lilv) skip="--exclude /test/ --exclude /doc/" ;;
    *) skip="" ;;
    esac
    # shellcheck disable=SC2086 # skip is a list of options
    rsync -a --exclude .git --exclude public.sdk/samples $skip "$DEPS/$name-src/" "$TREE/deps/$name/"
done
# Debian's archive keyring, for images that lack it (tools/apt-update.sh); verified by its pinned hash.
"$ROOT/tools/apt-update.sh" --download "$TREE/deps" ||
    echo "warning: keyring package not bundled; the device downloads it when needed" >&2
echo "$REV" >"$TREE/deps/COMMIT"

# No macOS metadata (._ files, xattrs): GNU tar on the device would warn about them.
COPYFILE_DISABLE=1 tar --no-xattrs --no-mac-metadata -czf "$OUT" -C "$STAGE" phosphor-workstation 2>/dev/null ||
    COPYFILE_DISABLE=1 tar -czf "$OUT" -C "$STAGE" phosphor-workstation
echo "$OUT ($(du -h "$OUT" | cut -f1), commit $REV)"
