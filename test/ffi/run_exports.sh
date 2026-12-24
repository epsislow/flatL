#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
CC=${CC:-cc}
if [ "$(uname -s 2>/dev/null || true)" != "Linux" ]; then
  echo "ffi.exports ELF enumeration: SKIP (Linux-only test harness)"
  exit 0
fi
if [ "$#" -ne 1 ]; then
  echo "usage: $0 path/to/libflat_ffi_test.so" >&2
  exit 2
fi
TMP=${TMPDIR:-/tmp}/flat-ffi-exports-$$
trap 'rm -f "$TMP"' EXIT HUP INT TERM
"$CC" ${CPPFLAGS:-} ${CFLAGS:-} -I"$ROOT/include" \
  "$ROOT/test/ffi/exports.c" "$ROOT/src/ffi/flat_ffi_library.c" \
  -o "$TMP" -ldl -pthread
"$TMP" "$1"
