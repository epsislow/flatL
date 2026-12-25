#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
: "${CC:=cc}"
if ! pkg-config --exists libffi; then
    echo "ffi runtime callback-destroy test: libffi development package not found" >&2
    exit 2
fi
TMP_BASE=${TMPDIR:-${TMP:-/tmp}}
mkdir -p "$TMP_BASE"
FIXTURE=$(mktemp "$TMP_BASE/flatl_ffi_callback_destroy_fixture.XXXXXX.so")
TEST_BIN=$(mktemp "$TMP_BASE/flatl_ffi_callback_destroy_test.XXXXXX")
trap 'rm -f "$FIXTURE" "$TEST_BIN"' EXIT HUP INT TERM
$CC ${CFLAGS:-} -Wall -Wextra -Werror -std=c11 -fPIC -shared \
    -o "$FIXTURE" test/ffi/runtime_destroy_fixture.c
$CC ${CFLAGS:-} -Wall -Wextra -Werror -std=c11 -Iinclude $(pkg-config --cflags libffi) \
    -pthread -o "$TEST_BIN" test/ffi/runtime_destroy_callbacks.c \
    test/ffi/runtime_activity_stub.c src/ffi/flat_ffi_library.c \
    src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c \
    src/ffi/flat_ffi_callback.c src/ffi/flat_ffi_runtime.c \
    $(pkg-config --libs libffi) -ldl -lm
"$TEST_BIN" "$FIXTURE"
