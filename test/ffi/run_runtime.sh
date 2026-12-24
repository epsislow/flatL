#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
: "${CC:=cc}"
if ! pkg-config --exists libffi; then
    echo "ffi runtime test: libffi development package not found (pkg-config libffi)" >&2
    exit 2
fi
$CC ${CFLAGS:-} -Wall -Wextra -Werror -std=c11 -Iinclude $(pkg-config --cflags libffi) \
    -pthread -o /tmp/flatl_ffi_runtime_test test/ffi/runtime.c \
    src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c \
    src/ffi/flat_ffi_call.c src/ffi/flat_ffi_runtime.c \
    $(pkg-config --libs libffi) -ldl -lm
/tmp/flatl_ffi_runtime_test
