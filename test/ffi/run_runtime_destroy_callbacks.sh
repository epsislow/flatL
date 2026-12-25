#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
# Use the canonical Make target so this integration test links the cached,
# real FlatL VM/runtime objects required by the FFI task-callback dispatcher.
exec make ffi=1 test-ffi-runtime-destroy-callbacks "$@"
