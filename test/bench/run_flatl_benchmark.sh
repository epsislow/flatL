#!/bin/sh
# Run one generated FlatL benchmark source on isolated Native and optional FLEditor WASM stores.
# Usage: run_flatl_benchmark.sh REPO_ROOT SOURCE.fb SOURCE.fl WORK_DIR
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
FB=$(cd "$(dirname "${2:?bytecode file}")" && pwd)/$(basename "$2")
SRC=$(cd "$(dirname "${3:?source file}")" && pwd)/$(basename "$3")
WORK_ARG="${4:?working directory}"
mkdir -p "$WORK_ARG"
WORK=$(cd "$WORK_ARG" && pwd)
NODE_BIN="${FLAT_DBLM_PERF_NODE:-node}"
[ -x "$ROOT/bin/flvm" ] || { echo "missing Native VM: $ROOT/bin/flvm" >&2; exit 1; }
mkdir -p "$WORK/native"
printf 'DBLM-CROSS-PLATFORM|platform=native|source=%s\n' "$(basename "$SRC")"
(cd "$WORK/native" && "$ROOT/bin/flvm" "$FB") > "$WORK/native.out" 2> "$WORK/native.err" || {
  cat "$WORK/native.out"; cat "$WORK/native.err" >&2; exit 1;
}
cat "$WORK/native.out"
[ ! -s "$WORK/native.err" ] || cat "$WORK/native.err" >&2
"$NODE_BIN" "$ROOT/test/bench/dblm_perf_summary.mjs" native "$WORK/native.out"
if [ "${FLAT_DBLM_PERF_WASM:-0}" = 1 ]; then
  [ -f "$ROOT/docs/fleditor_site/wasm/flatl.js" ] || {
    echo 'FLAT_DBLM_PERF_WASM=1 but docs/fleditor_site/wasm/flatl.js is missing; build fleditor-wasm first' >&2
    exit 1
  }
  command -v "$NODE_BIN" >/dev/null 2>&1 || { echo "Node.js is required for FLEditor WASM benchmarks: $NODE_BIN" >&2; exit 1; }
  mkdir -p "$WORK/wasm"
  printf 'DBLM-CROSS-PLATFORM|platform=fleditor-wasm|source=%s\n' "$(basename "$SRC")"
  (cd "$WORK/wasm" && "$NODE_BIN" "$ROOT/test/fleditor/wasm_dblm_perf.mjs" "$SRC") > "$WORK/wasm.out" 2> "$WORK/wasm.err" || {
    cat "$WORK/wasm.out"; cat "$WORK/wasm.err" >&2; exit 1;
  }
  cat "$WORK/wasm.out"
  [ ! -s "$WORK/wasm.err" ] || cat "$WORK/wasm.err" >&2
  "$NODE_BIN" "$ROOT/test/bench/dblm_perf_summary.mjs" fleditor-wasm "$WORK/wasm.out"
  grep -E '^DBLM-(RESULT|METRICS)\|' "$WORK/native.out" > "$WORK/native.results" || true
  grep -E '^DBLM-(RESULT|METRICS)\|' "$WORK/wasm.out" > "$WORK/wasm.results" || true
  if [ -s "$WORK/native.results" ] || [ -s "$WORK/wasm.results" ]; then
    if ! cmp -s "$WORK/native.results" "$WORK/wasm.results"; then
      echo 'Native/WASM DBLM result or chosen-strategy mismatch:' >&2
      diff -u "$WORK/native.results" "$WORK/wasm.results" >&2 || true
      exit 1
    fi
    echo 'DBLM-CROSS-PLATFORM-VERIFY|result-and-planner-metrics=identical'
  fi
fi
