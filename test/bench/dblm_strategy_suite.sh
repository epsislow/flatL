#!/bin/sh
# Cross-platform DBLM query-strategy benchmark suite. All benchmark sources are
# generated once per scenario and executed against isolated Native/WASM stores.
# Usage: FLAT_DBLM_PERF_ROWS=10000 FLAT_DBLM_PERF_ROUNDS=5 sh ... REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_PERF_ROWS:-2000}"
ROUNDS="${FLAT_DBLM_PERF_ROUNDS:-3}"
case "$ROWS" in ''|*[!0-9]*) echo "invalid FLAT_DBLM_PERF_ROWS: $ROWS" >&2; exit 2;; esac
case "$ROUNDS" in ''|*[!0-9]*) echo "invalid FLAT_DBLM_PERF_ROUNDS: $ROUNDS" >&2; exit 2;; esac
[ "$ROWS" -ge 2000 ] && [ "$ROWS" -le 1000000 ] || {
  echo 'FLAT_DBLM_PERF_ROWS must be 2000..1000000' >&2; exit 2;
}
[ "$ROUNDS" -ge 3 ] && [ "$ROUNDS" -le 50 ] || {
  echo 'FLAT_DBLM_PERF_ROUNDS must be 3..50' >&2; exit 2;
}
# Keep map capacity proportional to the requested scale while respecting the
# 256 MiB minimum used by the existing numeric-index benchmark. Increase
# FLAT_DBLM_PERF_ROWS to 10000, 100000 or 1000000 for larger profiles.
MAP_SIZE=$((ROWS * 2048))
[ "$MAP_SIZE" -ge 268435456 ] || MAP_SIZE=268435456
export FLAT_DBLM_NUMERIC_ROWS="$ROWS"
export FLAT_DBLM_NUMERIC_ROUNDS="$ROUNDS"
export FLAT_DBLM_NUMERIC_MAP_SIZE="$MAP_SIZE"
export FLAT_DBLM_COMPARE_ROWS="$ROWS"
export FLAT_DBLM_COMPARE_ROUNDS="$ROUNDS"
export FLAT_DBLM_COMPARE_MAP_SIZE="$MAP_SIZE"
export FLAT_DBLM_BENCH_ROWS="$ROWS"
export FLAT_DBLM_BENCH_ROUNDS="$ROUNDS"
export FLAT_DBLM_MATRIX_ROWS=2048
export FLAT_DBLM_MATRIX_ROUNDS="$ROUNDS"
export FLAT_DBLM_KEYTAG_SEEK_ROWS="$ROWS"
export FLAT_DBLM_KEYTAG_SEEK_ROUNDS="$ROUNDS"
export FLAT_DBLM_KEYTAG_SEEK_MAP_SIZE="$MAP_SIZE"
export FLAT_DBLM_NUMERIC_JSON_ROWS="$ROWS"
export FLAT_DBLM_NUMERIC_JSON_ROUNDS="$ROUNDS"
export FLAT_DBLM_NUMERIC_JSON_MAP_SIZE="$MAP_SIZE"
export FLAT_DBLM_ARRAY_VALUES=128
export FLAT_DBLM_ARRAY_WRITES=1000

printf 'DBLM-PERF-SUITE rows=%s rounds=%s wasm=%s mapSize=%s\n' \
  "$ROWS" "$ROUNDS" "${FLAT_DBLM_PERF_WASM:-0}" "$MAP_SIZE"
# Primary scan vs JSON secondary index, 0.1/1/10/49/50/51/90% selectivities.
sh "$ROOT/test/bench/dblm_planner_vs_scan.sh" "$ROOT"
# Key Tags dictionary fallback vs READY numeric B-tree, 0.1/1/10/50/90%.
sh "$ROOT/test/bench/dblm_numeric_keytag_range.sh" "$ROOT"
# Uniform, dense, and skewed JSON intersection distributions.
sh "$ROOT/test/bench/dblm_adaptive_intersection.sh" "$ROOT"
# Multi-index JSON intersection cost matrix (2/4/8 indexes; short/long keys).
sh "$ROOT/test/bench/dblm_intersection_matrix.sh" "$ROOT"
# Key Tags posting-stream + JSON equality-cursor intersection under skew.
sh "$ROOT/test/bench/dblm_keytag_posting_seek.sh" "$ROOT"
# Numeric B-tree + JSON equality cursor, dictionary fallback, and query metrics.
sh "$ROOT/test/bench/dblm_numeric_json_cursor.sh" "$ROOT"
# Optional storage-scale workload; set FLAT_DBLM_PERF_SCALE=1 to include it.
if [ "${FLAT_DBLM_PERF_SCALE:-0}" = 1 ]; then
  FLAT_DBLM_SCALE_ROWS="$ROWS" FLAT_DBLM_SCALE_MAP_SIZE="$MAP_SIZE" \
    sh "$ROOT/test/bench/dblm_scale.sh" "$ROOT"
fi
printf 'DBLM-PERF-SUITE-DONE rows=%s rounds=%s\n' "$ROWS" "$ROUNDS"
