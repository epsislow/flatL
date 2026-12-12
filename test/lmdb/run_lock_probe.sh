#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
MODE=${1:-native}
OUT=${TMPDIR:-/tmp}/flatl-lmdb-lock-probe

case "$MODE" in
    native)
        CC=${CC:-cc}
        "$CC" -std=c11 -O2 -Wall -Wextra \
            "$ROOT/test/lmdb/lock_probe.c" -o "$OUT"
        "$OUT"
        ;;
    wasm)
        EMCC=${EMCC:-emcc}
        NODE=${NODE:-node}
        command -v "$EMCC" >/dev/null 2>&1 || { echo "Emscripten compiler not found: $EMCC" >&2; exit 2; }
        command -v "$NODE" >/dev/null 2>&1 || { echo "Node.js not found: $NODE" >&2; exit 2; }
        "$EMCC" -std=c11 -O2 -Wall -Wextra \
            "$ROOT/test/lmdb/lock_probe.c" \
            -sEXIT_RUNTIME=1 -sFORCE_FILESYSTEM=1 -sALLOW_MEMORY_GROWTH=1 \
            -o "$OUT.js"
        "$NODE" "$OUT.js"
        ;;
    *)
        echo "Usage: $0 [native|wasm]" >&2
        exit 2
        ;;
esac
