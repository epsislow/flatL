#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=${TMPDIR:-/tmp}/flat-ffi-signature-$$
trap 'rm -f "$TMP"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -Wall -Wextra -std=c11}
$CC $CFLAGS -I"$ROOT/include" "$ROOT/test/ffi/signature.c" \
    "$ROOT/src/ffi/flat_ffi_signature.c" -o "$TMP"
"$TMP"
