#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
MODE=${1:-wasm}
LMDB_ROOT=${LMDB_ROOT:-"$ROOT/external/lmdb/liblmdb"}
OUT=${TMPDIR:-/tmp}/flatl-lmdb-stage873-crash
BASE=${TMPDIR:-/tmp}/flatl-lmdb-stage873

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
            "$ROOT/test/lmdb/crash_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -o "$OUT"
        RUNNER="$OUT"
        ;;
    wasm)
        EMCC=${EMCC:-emcc}
        NODE=${NODE:-node}
        command -v "$EMCC" >/dev/null 2>&1 || { echo "Emscripten compiler not found: $EMCC" >&2; exit 2; }
        command -v "$NODE" >/dev/null 2>&1 || { echo "Node.js not found: $NODE" >&2; exit 2; }
        # NODERAWFS is required so separate Node processes access the same host files.
        "$EMCC" -DMDB_DIAGNOSTIC -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" \
            "$ROOT/test/lmdb/crash_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
            -sEXIT_RUNTIME=1 -sFORCE_FILESYSTEM=1 -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 \
            -o "$OUT.js"
        RUNNER="$NODE $OUT.js"
        ;;
    *)
        echo "Usage: $0 [native|wasm]" >&2
        exit 2
        ;;
esac

run_probe() {
    if [ "$MODE" = wasm ]; then
        "$NODE" "$OUT.js" "$@"
    else
        "$OUT" "$@"
    fi
}

run_one() {
    kind=$1
    db="$BASE-$kind"
    ready="$BASE-$kind.ready"
    log="$BASE-$kind.child.log"
    rm -f "$ready" "$log" "$db/data.mdb" "$db/lock.mdb"
    rmdir "$db" 2>/dev/null || true
    mkdir -p "$db"

    echo "=== Stage 873 forced termination: $kind ==="
    if [ "$MODE" = wasm ]; then
        "$NODE" "$OUT.js" child "$kind" "$db" "$ready" >"$log" 2>&1 &
    else
        "$OUT" child "$kind" "$db" "$ready" >"$log" 2>&1 &
    fi
    child_pid=$!
    tries=0
    while [ ! -f "$ready" ] && [ "$tries" -lt 100 ]; do
        if ! kill -0 "$child_pid" 2>/dev/null; then
            cat "$log" >&2
            wait "$child_pid" || true
            echo "FAIL: crash child exited before ready marker" >&2
            exit 1
        fi
        sleep 0.1
        tries=$((tries + 1))
    done
    if [ ! -f "$ready" ]; then
        kill -KILL "$child_pid" 2>/dev/null || true
        wait "$child_pid" 2>/dev/null || true
        cat "$log" >&2
        echo "FAIL: timed out waiting for crash child" >&2
        exit 1
    fi
    cat "$log"
    kill -KILL "$child_pid"
    wait "$child_pid" 2>/dev/null || true
    echo "PROBE: child process forcibly terminated with active write transaction"

    run_probe verify "$kind" "$db" "$ready"
    rm -f "$ready" "$log" "$db/data.mdb" "$db/lock.mdb"
    rmdir "$db"
    echo "PASS: Stage 873 $kind forced-process recovery"
}

run_one standard
run_one writemap
echo "PASS: Stage 873 forced-process crash recovery probes"
