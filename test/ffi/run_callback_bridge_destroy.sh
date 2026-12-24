#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=${TMPDIR:-/tmp}/flat-ffi-callback-bridge-destroy-$$
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -Wall -Wextra -std=c11}
$CC $CFLAGS -pthread -I"$ROOT/include" \
  "$ROOT/test/ffi/callback_bridge_destroy.c" "$ROOT/src/ffi/flat_ffi_callback_bridge.c" \
  -o "$TMP"
"$TMP"
rm -f "$TMP"
