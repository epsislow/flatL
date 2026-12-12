#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
MODE=${1:-wasm}
LMDB_ROOT=${LMDB_ROOT:-"$ROOT/external/lmdb/liblmdb"}
OUT=${TMPDIR:-/tmp}/flatl-lmdb-stage874-phases
BASE=${TMPDIR:-/tmp}/flatl-lmdb-stage874
for f in lmdb.h mdb.c midl.h midl.c; do
    [ -f "$LMDB_ROOT/$f" ] || { echo "LMDB source missing: $LMDB_ROOT/$f" >&2; exit 2; }
done
cd "$ROOT"
case "$MODE" in
 native)
  CC=${CC:-cc}
  "$CC" -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" "$ROOT/test/lmdb/crash_phase_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" -o "$OUT"
  ;;
 wasm)
  EMCC=${EMCC:-emcc}; NODE=${NODE:-node}
  command -v "$EMCC" >/dev/null 2>&1 || { echo "Emscripten compiler not found: $EMCC" >&2; exit 2; }
  command -v "$NODE" >/dev/null 2>&1 || { echo "Node.js not found: $NODE" >&2; exit 2; }
  "$EMCC" -DMDB_DIAGNOSTIC -std=c11 -O2 -Wall -Wextra -I"$LMDB_ROOT" "$ROOT/test/lmdb/crash_phase_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" -sEXIT_RUNTIME=1 -sFORCE_FILESYSTEM=1 -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 -o "$OUT.js"
  ;;
 *) echo "Usage: $0 [native|wasm]" >&2; exit 2 ;;
esac
run_probe() { if [ "$MODE" = wasm ]; then "$NODE" "$OUT.js" "$@"; else "$OUT" "$@"; fi; }
run_one() {
 mode=$1; phase=$2; db="$BASE-$mode-$phase"; marker="$BASE-$mode-$phase.ready"; log="$BASE-$mode-$phase.log"
 rm -f "$marker" "$log" "$db/data.mdb" "$db/lock.mdb"; rmdir "$db" 2>/dev/null || true; mkdir -p "$db"
 echo "--- Stage 874 $mode / $phase ---"
 if [ "$MODE" = wasm ]; then "$NODE" "$OUT.js" child "$mode" "$db" "$marker" "$phase" >"$log" 2>&1 & else "$OUT" child "$mode" "$db" "$marker" "$phase" >"$log" 2>&1 & fi
 pid=$!; tries=0
 while [ ! -f "$marker" ] && [ "$tries" -lt 150 ]; do
  if ! kill -0 "$pid" 2>/dev/null; then cat "$log" >&2; wait "$pid" || true; echo "FAIL: child exited before phase marker" >&2; exit 1; fi
  sleep 0.1; tries=$((tries+1))
 done
 if [ ! -f "$marker" ]; then kill -KILL "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; cat "$log" >&2; echo "FAIL: timeout waiting for $phase" >&2; exit 1; fi
 cat "$log"
 kill -KILL "$pid"; wait "$pid" 2>/dev/null || true
 echo "PROBE: child killed at $phase"
 run_probe verify "$mode" "$db" "$marker" "$phase"
 rm -f "$marker" "$log" "$db/data.mdb" "$db/lock.mdb"; rmdir "$db"
 echo "PASS: Stage 874 $mode / $phase"
}
for mode in standard writemap; do
 for phase in before_first_write after_multiple_puts immediately_after_commit after_commit_before_sync; do run_one "$mode" "$phase"; done
done
echo "PASS: Stage 874 transaction-phase crash recovery matrix"
