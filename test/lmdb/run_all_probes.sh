#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
MODE=${1:-wasm}
LMDB_ROOT=${LMDB_ROOT:-"$ROOT/external/lmdb/liblmdb"}
OUT=${TMPDIR:-/tmp}/flatl-lmdb-stage871-advanced
BASELINE_DIR="$ROOT/lmdb-stage868-writemap-probe"

for file in lmdb.h mdb.c midl.h midl.c; do
    if [ ! -f "$LMDB_ROOT/$file" ]; then
        echo "LMDB source missing: $LMDB_ROOT/$file" >&2
        echo "Set LMDB_ROOT to a directory containing lmdb.h, mdb.c, midl.h and midl.c." >&2
        exit 2
    fi
done

cleanup() {
    rm -rf "$BASELINE_DIR"
}
trap cleanup EXIT HUP INT TERM
cleanup
cd "$ROOT"

case "$MODE" in
    native)
        CC=${CC:-cc}
        "$CC" -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" \
            "$ROOT/test/lmdb/advanced_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -o "$OUT"
        ;;
    wasm)
        EMCC=${EMCC:-emcc}
        NODE=${NODE:-node}
        command -v "$EMCC" >/dev/null 2>&1 || { echo "Emscripten compiler not found: $EMCC" >&2; exit 2; }
        command -v "$NODE" >/dev/null 2>&1 || { echo "Node.js not found: $NODE" >&2; exit 2; }
        "$EMCC" -DMDB_DIAGNOSTIC -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" \
            "$ROOT/test/lmdb/advanced_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -sEXIT_RUNTIME=1 -sFORCE_FILESYSTEM=1 -sALLOW_MEMORY_GROWTH=1 \
            -o "$OUT.js"
        ;;
    *)
        echo "Usage: $0 [native|wasm]" >&2
        exit 2
        ;;
esac

run_advanced() {
    if [ "$MODE" = wasm ]; then
        NODE=${NODE:-node}
        "$NODE" "$OUT.js"
    else
        "$OUT"
    fi
}

echo "=== Stage 870 baseline: consecutive WRITEMAP commits ==="
sh "$ROOT/test/lmdb/run_probe.sh" "$MODE"

echo "=== Stage 871 advanced: standard + WRITEMAP transactions ==="
run_advanced

echo "=== Stage 872 clean-close recovery and durability ==="
sh "$ROOT/test/lmdb/run_recovery_probe.sh" "$MODE"

echo "=== Stage 873 forced-process crash recovery ==="
sh "$ROOT/test/lmdb/run_crash_probe.sh" "$MODE"

echo "=== Stage 874 transaction-phase crash recovery ==="
sh "$ROOT/test/lmdb/run_crash_phase_probe.sh" "$MODE"

echo "=== mmap shared mapping ==="
sh "$ROOT/test/lmdb/run_mmap_probe.sh" "$MODE"

echo "=== file locking ==="
sh "$ROOT/test/lmdb/run_lock_probe.sh" "$MODE"

if [ "$MODE" = native ]; then
    echo "=== DBI lifecycle and concurrent drop ==="
    sh "$ROOT/test/lmdb/run_dbi_lifecycle_probe.sh"
fi

echo "PASS: all LMDB $MODE probes completed"
