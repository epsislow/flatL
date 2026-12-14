#!/bin/sh
# Compare DBLM cost-based indexed planning with an equivalent primary scan.
# Usage: FLAT_DBLM_COMPARE_ROWS=4096 FLAT_DBLM_COMPARE_ROUNDS=5 FLAT_DBLM_COMPARE_MAP_SIZE=67108864 sh test/bench/dblm_planner_vs_scan.sh REPO_ROOT
set -eu
ROOT="${1:?repo root}"
ROOT=$(cd "$ROOT" && pwd)
ROWS="${FLAT_DBLM_COMPARE_ROWS:-4096}"
ROUNDS="${FLAT_DBLM_COMPARE_ROUNDS:-5}"
MAP_SIZE="${FLAT_DBLM_COMPARE_MAP_SIZE:-67108864}"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "MAP_SIZE:$MAP_SIZE"; do
    name=${pair%%:*}; value=${pair#*:}
    case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1024 ] || { echo 'FLAT_DBLM_COMPARE_ROWS must be >= 1024' >&2; exit 2; }
[ "$ROUNDS" -ge 1 ] && [ "$ROUNDS" -le 25 ] || { echo 'FLAT_DBLM_COMPARE_ROUNDS must be 1..25' >&2; exit 2; }
[ "$MAP_SIZE" -ge 1048576 ] || { echo 'FLAT_DBLM_COMPARE_MAP_SIZE must be >= 1048576 bytes' >&2; exit 2; }
FLC="$ROOT/bin/flc"
FLVM="$ROOT/bin/flvm"
[ -x "$FLC" ] || { echo "missing compiler: $FLC" >&2; exit 1; }
[ -x "$FLVM" ] || { echo "missing VM: $FLVM" >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_planner_scan_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

run_selectivity() {
    permille=$1
    hits=$((ROWS * permille / 1000))
    [ "$hits" -gt 0 ] || hits=1
    case "$permille" in 1) pct=0.1 ;; 10) pct=1 ;; 100) pct=10 ;; 490) pct=49 ;; 500) pct=50 ;; 510) pct=51 ;; 900) pct=90 ;; *) echo "unsupported selectivity: $permille" >&2; exit 2 ;; esac
    misses=$((ROWS - hits))
    src="$TMP/selectivity_${pct}.fl"
    fb="$TMP/selectivity_${pct}.fb"
    db="planner_scan_${pct}.lmdb"
    cat > "$src" <<FL
use native dblm
use native math
#main
  db = dblm.open('$db', {mapSize: $MAP_SIZE})
  for($hits, i, '#insert_hit')
  for($misses, i, '#insert_miss')
  jump #measure
#insert_hit
  idx = str.from_num(i, 0)
  key = str.concat('hit-', idx)
  dblm.set(db, key, '{"status":"hit","zone":"hit","mirror":"hit","mirror_zone":"hit"}')
  next
#insert_miss
  idx = str.from_num(i, 0)
  key = str.concat('miss-', idx)
  dblm.set(db, key, '{"status":"miss","zone":"miss","mirror":"miss","mirror_zone":"miss"}')
  next
#measure
  build_start = clock.now_us()
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexBuild(db, 'by_status')
  dblm.indexDefine(db, 'by_zone', 'zone')
  dblm.indexBuild(db, 'by_zone')
  build_finish = clock.now_us()
  build_us = math.calc('build_finish - build_start')
  build_text = str.from_num(build_us, 0)
  io.outln(str.concat('DBLM-BUILD|json_indexes_us=', build_text))
  for($ROUNDS, r, '#warm_indexed')
  for($ROUNDS, r, '#warm_scan')
  for($ROUNDS, r, '#measure_indexed')
  for($ROUNDS, r, '#measure_scan')
  indexed = dblm.explainAnalyze(db, '*', '\$.status = "hit" and \$.zone = "hit"')
  scanned = dblm.explainAnalyze(db, '*', '\$.mirror = "hit" and \$.mirror_zone = "hit"')
  indexed_count = dblm.count(db, '*', '\$.status = "hit" and \$.zone = "hit"')
  primary_count = dblm.count(db, '*', '\$.mirror = "hit" and \$.mirror_zone = "hit"')
  io.outln('DBLM-COMPARE rows=$ROWS selectivity=${pct}% expected=$hits')
  io.outln('indexed EXPLAIN ANALYZE')
  io.outln(indexed)
  io.outln('primary EXPLAIN ANALYZE')
  io.outln(scanned)
  io.outln('indexed_explain_matched')
  io.outln(indexed.actualCount)
  io.outln('primary_explain_matched')
  io.outln(scanned.actualCount)
  io.outln('indexed_count_matched')
  io.outln(indexed_count)
  io.outln('primary_count_matched')
  io.outln(primary_count)
  indexed.actualCount == $hits
  scanned.actualCount == $hits
  indexed.execution.recordsMatched == $hits
  scanned.execution.recordsMatched == $hits
  indexed_count == $hits
  primary_count == $hits
  indexed.actualCount == scanned.actualCount
  indexed.plan == 'cursor_streaming_intersection'
  scanned.plan == 'primary_scan'
  dblm.close(db)
  OK
#warm_indexed
  dblm.explainAnalyze(db, '*', '\$.status = "hit" and \$.zone = "hit"')
  next
#warm_scan
  dblm.explainAnalyze(db, '*', '\$.mirror = "hit" and \$.mirror_zone = "hit"')
  next
#measure_indexed
  start = clock.now_us()
  measured = dblm.count(db, '*', '\$.status = "hit" and \$.zone = "hit"')
  finish = clock.now_us()
  measured == $hits
  elapsed = math.calc('finish - start')
  round_text = str.from_num(r, 0)
  elapsed_text = str.from_num(elapsed, 0)
  sample_line = str.concat('DBLM-SAMPLE|json_indexed_sel_${pct}|', round_text, '|')
  sample_line = str.concat(sample_line, elapsed_text)
  io.outln(sample_line)
  next
#measure_scan
  start = clock.now_us()
  measured = dblm.count(db, '*', '\$.mirror = "hit" and \$.mirror_zone = "hit"')
  finish = clock.now_us()
  measured == $hits
  elapsed = math.calc('finish - start')
  round_text = str.from_num(r, 0)
  elapsed_text = str.from_num(elapsed, 0)
  sample_line = str.concat('DBLM-SAMPLE|primary_scan_sel_${pct}|', round_text, '|')
  sample_line = str.concat(sample_line, elapsed_text)
  io.outln(sample_line)
  next
FL
    "$FLC" -o "$fb" "$src"
    sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$fb" "$src" "$TMP/run_${pct}"
}

printf 'DBLM planner vs primary scan: rows=%s rounds=%s mapSize=%s\n' "$ROWS" "$ROUNDS" "$MAP_SIZE"
for permille in 1 10 100 490 500 510 900; do run_selectivity "$permille"; done
