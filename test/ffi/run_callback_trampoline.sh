#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=${TMPDIR:-/tmp}/flat-ffi-callback-$$
trap 'rm -f "$TMP"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -Wall -Wextra -std=c11}
FFI_CFLAGS=${FFI_CFLAGS:-$(pkg-config --cflags libffi 2>/dev/null || true)}
FFI_LIBS=${FFI_LIBS:-$(pkg-config --libs libffi 2>/dev/null || echo -lffi)}
$CC $CFLAGS -I"$ROOT/include" \
  "$ROOT/test/ffi/callback_trampoline.c" "$ROOT/test/ffi/callback_fixture.c" \
  "$ROOT/src/ffi/flat_ffi_callback.c" "$ROOT/src/ffi/flat_ffi_signature.c" \
  $FFI_CFLAGS $FFI_LIBS -lm -o "$TMP"
"$TMP"
