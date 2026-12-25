#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
: "${CC:=cc}"
if ! pkg-config --exists libffi; then
    echo "ffi runtime test: libffi development package not found (pkg-config libffi)" >&2
    exit 2
fi

# Android/Termux does not guarantee that /tmp is writable.  Respect the
# platform-provided temporary directory and remove the executable on exit.
TMP_BASE=${TMPDIR:-${TMP:-/tmp}}
mkdir -p "$TMP_BASE"
TEST_BIN=$(mktemp "$TMP_BASE/flatl_ffi_runtime_test.XXXXXX")
trap 'rm -f "$TEST_BIN"' EXIT HUP INT TERM

$CC ${CFLAGS:-} -Wall -Wextra -Werror -std=c11 -Iinclude $(pkg-config --cflags libffi) \
    -pthread -o "$TEST_BIN" test/ffi/runtime.c test/ffi/runtime_activity_stub.c \
    src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c \
    src/ffi/flat_ffi_call.c src/ffi/flat_ffi_callback.c src/ffi/flat_ffi_runtime.c \
    $(pkg-config --libs libffi) -ldl -lm
"$TEST_BIN"
