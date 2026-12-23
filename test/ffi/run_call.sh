#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
: "${CC:=cc}"
if ! pkg-config --exists libffi; then
    echo "ffi call test: libffi development package not found (pkg-config libffi)" >&2
    exit 2
fi
$CC ${CFLAGS:-} -Wall -Wextra -std=c11 -D_GNU_SOURCE -Iinclude $(pkg-config --cflags libffi) \
    -pthread -o /tmp/flatl_ffi_call_test test/ffi/call.c \
    src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c \
    $(pkg-config --libs libffi) -ldl -lm
/tmp/flatl_ffi_call_test
