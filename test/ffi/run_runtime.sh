#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"

# This test now exercises the runtime adapter that includes the asynchronous
# task-callback dispatcher.  Build through Make so it links the same real
# FlatL VM/runtime objects (value pools and Runtime Event Broker) as the other
# runtime integration tests instead of compiling an incomplete FFI-only set.
exec make ffi=1 test-ffi-runtime "$@"
