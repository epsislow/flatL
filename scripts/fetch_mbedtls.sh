#!/bin/sh
# Fetch the exact upstream Mbed TLS release selected for FlatL JWT RSA.
# The official archive checksum is pinned below and is verified before extract.
set -eu

VERSION='4.1.2'
ARCHIVE="mbedtls-${VERSION}.tar.bz2"
SHA256='392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126'
URL="https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-${VERSION}/${ARCHIVE}"

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEST="$ROOT/external/mbedtls/mbedtls-${VERSION}"

if [ -d "$DEST" ]; then
    if [ -f "$DEST/FLATL_UPSTREAM_SOURCE.txt" ] && grep -q "^sha256=${SHA256}$" "$DEST/FLATL_UPSTREAM_SOURCE.txt"; then
        echo "Mbed TLS ${VERSION} is already present and pinned."
        exit 0
    fi
    echo "error: $DEST already exists but is not the expected verified source tree" >&2
    exit 2
fi

WORK_BASE=${TMPDIR:-/tmp}
WORK=$(mktemp -d "$WORK_BASE/flatl-mbedtls-${VERSION}.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

if [ -n "${MBEDTLS_ARCHIVE:-}" ]; then
    [ -f "$MBEDTLS_ARCHIVE" ] || { echo "error: MBEDTLS_ARCHIVE not found: $MBEDTLS_ARCHIVE" >&2; exit 2; }
    cp "$MBEDTLS_ARCHIVE" "$WORK/$ARCHIVE"
else
    if command -v curl >/dev/null 2>&1; then
        curl --fail --location --retry 3 --output "$WORK/$ARCHIVE" "$URL"
    elif command -v wget >/dev/null 2>&1; then
        wget --tries=3 --output-document="$WORK/$ARCHIVE" "$URL"
    else
        echo "error: install curl or wget to fetch Mbed TLS ${VERSION}" >&2
        exit 2
    fi
fi

if command -v sha256sum >/dev/null 2>&1; then
    ACTUAL=$(sha256sum "$WORK/$ARCHIVE" | awk '{print $1}')
elif command -v shasum >/dev/null 2>&1; then
    ACTUAL=$(shasum -a 256 "$WORK/$ARCHIVE" | awk '{print $1}')
else
    echo "error: sha256sum or shasum is required to verify the upstream archive" >&2
    exit 2
fi

if [ "$ACTUAL" != "$SHA256" ]; then
    echo "error: Mbed TLS archive checksum mismatch" >&2
    echo "expected: $SHA256" >&2
    echo "actual:   $ACTUAL" >&2
    exit 3
fi

mkdir -p "$WORK/extract" "$(dirname -- "$DEST")"
tar -xjf "$WORK/$ARCHIVE" -C "$WORK/extract"
SOURCE="$WORK/extract/mbedtls-${VERSION}"
if [ ! -f "$SOURCE/CMakeLists.txt" ] || [ ! -f "$SOURCE/include/mbedtls/pk.h" ] || [ ! -f "$SOURCE/library/pk.c" ]; then
    echo "error: verified archive does not contain the expected Mbed TLS source layout" >&2
    exit 4
fi

cat > "$SOURCE/FLATL_UPSTREAM_SOURCE.txt" <<META
project=Mbed TLS
version=${VERSION}
url=${URL}
sha256=${SHA256}
META
mv "$SOURCE" "$DEST"
echo "Fetched and verified Mbed TLS ${VERSION} at external/mbedtls/mbedtls-${VERSION}."
