#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
MODE=${1:-wasm}
LMDB_ROOT=${LMDB_ROOT:-"$ROOT/external/lmdb/liblmdb"}
OUT=${TMPDIR:-/tmp}/flatl-lmdb-stage872-recovery

for file in lmdb.h mdb.c midl.h midl.c; do
    if [ ! -f "$LMDB_ROOT/$file" ]; then
        echo "LMDB source missing: $LMDB_ROOT/$file" >&2
        echo "Set LMDB_ROOT to a directory containing lmdb.h, mdb.c, midl.h and midl.c." >&2
        exit 2
    fi
done

cd "$ROOT"
case "$MODE" in
    native)
        CC=${CC:-cc}
        "$CC" -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" \
            "$ROOT/test/lmdb/recovery_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -o "$OUT"
        "$OUT"
        ;;
    wasm)
        EMCC=${EMCC:-emcc}
        NODE=${NODE:-node}
        command -v "$EMCC" >/dev/null 2>&1 || { echo "Emscripten compiler not found: $EMCC" >&2; exit 2; }
        command -v "$NODE" >/dev/null 2>&1 || { echo "Node.js not found: $NODE" >&2; exit 2; }
        "$EMCC" -DMDB_DIAGNOSTIC -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" \
            "$ROOT/test/lmdb/recovery_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -sEXIT_RUNTIME=1 -sFORCE_FILESYSTEM=1 -sALLOW_MEMORY_GROWTH=1 \
            -o "$OUT.js"
        "$NODE" "$OUT.js"
        ;;
    *)
        echo "Usage: $0 [native|wasm]" >&2
        exit 2
        ;;
esac
