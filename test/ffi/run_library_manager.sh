#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=${TMPDIR:-/tmp}/flat-ffi-library-manager-$$
trap 'rm -f "$TMP"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O2 -Wall -Wextra -std=c11 -pthread}
LDFLAGS=${LDFLAGS:-}
LIBS="-pthread"
case "$(uname -s 2>/dev/null || echo Windows)" in Linux|*BSD|SunOS) LIBS="$LIBS -ldl" ;; esac
$CC $CFLAGS -I"$ROOT/include" "$ROOT/test/ffi/library_manager.c" \
    "$ROOT/src/ffi/flat_ffi_library.c" -o "$TMP" $LDFLAGS $LIBS
"$TMP"
