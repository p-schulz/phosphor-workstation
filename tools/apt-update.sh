#!/bin/sh
# apt-get update with repairs for two faults of some Raspberry Pi / uConsole images (called by
# setup-linux.sh; see docs/linux.md, troubleshooting):
#   1. Leftover bullseye sources on a bookworm/trixie system: commented out (backup *.phosphor.bak).
#   2. Debian's archive keys missing (NO_PUBKEY): the pinned debian-archive-keyring is installed.
#
#   tools/apt-update.sh <codename>          e.g. bookworm (from /etc/os-release)
#   tools/apt-update.sh --download <dir>    fetch and verify the keyring package (tools/pack-offline.sh)
#
# PHOS_APT_DIR and PHOS_SUDO exist for testing on a copy.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
APT_DIR=${PHOS_APT_DIR:-/etc/apt}
SUDO=${PHOS_SUDO-sudo}

# Debian 12 keyring; also carries the trixie keys that sign bookworm's InRelease today.
KEYRING_DEB=debian-archive-keyring_2023.3+deb12u2_all.deb
KEYRING_SHA256=f699e2f88dca05212f2a452b58475f2993cb6993dfbafb1d0205a3291eb8b4b8
KEYRING_URL=http://deb.debian.org/debian/pool/main/d/debian-archive-keyring/$KEYRING_DEB

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1
}

# download <dir>: writes <dir>/$KEYRING_DEB and checks its hash.
download() {
    out=$1/$KEYRING_DEB
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL -o "$out" "$KEYRING_URL"
    else
        wget -q -O "$out" "$KEYRING_URL"
    fi
    if [ "$(sha256 "$out")" != "$KEYRING_SHA256" ]; then
        rm -f "$out"
        echo "   $KEYRING_DEB: checksum mismatch, not used" >&2
        return 1
    fi
}

disable_bullseye() {
    for f in "$APT_DIR/sources.list" "$APT_DIR"/sources.list.d/*.list "$APT_DIR"/sources.list.d/*.sources; do
        [ -f "$f" ] && grep -q bullseye "$f" || continue
        tmp=$(mktemp)
        case $f in
        *.sources) # deb822: comment out every stanza whose Suites line names bullseye
            awk 'BEGIN { RS = ""; ORS = "\n\n" }
                 { n = split($0, l, "\n"); hit = 0
                   for (i = 1; i <= n; i++) if (l[i] ~ /^Suites:.*bullseye/) hit = 1
                   if (hit) { $0 = "# " l[1]; for (i = 2; i <= n; i++) $0 = $0 "\n# " l[i] }
                   print }' "$f" >"$tmp" ;;
        *) # one-line format: deb [options] uri suite components
            awk '/^[ \t]*deb(-src)?[ \t]/ && /[ \t]bullseye(-[a-z]+)?([ \t]|$)/ { print "# " $0; next } { print }' \
                "$f" >"$tmp" ;;
        esac
        if ! cmp -s "$f" "$tmp"; then
            $SUDO cp "$f" "$f.phosphor.bak"
            $SUDO cp "$tmp" "$f"
            echo "   disabled the bullseye sources in $f (backup: $f.phosphor.bak)"
        fi
        rm -f "$tmp"
    done
}

install_keyring() {
    deb=$ROOT/deps/$KEYRING_DEB # bundled by tools/pack-offline.sh
    if [ -f "$deb" ] && [ "$(sha256 "$deb")" = "$KEYRING_SHA256" ]; then
        :
    else
        dir=$(mktemp -d)
        download "$dir"
        deb=$dir/$KEYRING_DEB
    fi
    echo "   installing $KEYRING_DEB (Debian's archive keys)"
    $SUDO dpkg -i "$deb"
}

if [ "${1:-}" = --download ]; then
    download "${2:?usage: apt-update.sh --download <dir>}"
    exit 0
fi

CODENAME=${1:-}
case $CODENAME in
bookworm | trixie | forky) disable_bullseye ;;
esac

LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT
status=0
$SUDO apt-get update >"$LOG" 2>&1 || status=$?
cat "$LOG"
if grep -q NO_PUBKEY "$LOG"; then
    if [ "$CODENAME" != bookworm ]; then
        echo "apt is missing Debian's archive keys. Install the current debian-archive-keyring for $CODENAME" >&2
        echo "by hand (docs/linux.md, troubleshooting)." >&2
        exit 1
    fi
    install_keyring
    $SUDO apt-get update
elif [ "$status" -ne 0 ]; then
    echo "apt-get update failed (see above)." >&2
    exit "$status"
fi
