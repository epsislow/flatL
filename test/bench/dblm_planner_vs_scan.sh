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
    pct=$1
    hits=$((ROWS * pct / 100))
    [ "$hits" -gt 0 ] || hits=1
    src="$TMP/selectivity_${pct}.fl"
    fb="$TMP/selectivity_${pct}.fb"
    db="planner_scan_${pct}.lmdb"
    {
        echo 'use native dblm'
        echo 'use native math'
        echo '#main'
        printf "  db = dblm.open('%s', {mapSize: %s})\n  jump #load_000\n" "$db" "$MAP_SIZE"
        blocks=$(((ROWS + 49) / 50))
        block=0
        while [ "$block" -lt "$blocks" ]; do
            printf '#load_%03d\n' "$block"
            first=$((block * 50))
            last=$((first + 50))
            [ "$last" -gt "$ROWS" ] && last=$ROWS
            i=$first
            while [ "$i" -lt "$last" ]; do
                if [ "$i" -lt "$hits" ]; then v=hit; else v=miss; fi
                printf "  dblm.set(db, 'k%07d', '{\"status\":\"%s\",\"zone\":\"%s\",\"mirror\":\"%s\",\"mirror_zone\":\"%s\"}')\n" \
                    "$i" "$v" "$v" "$v" "$v"
                i=$((i + 1))
            done
            if [ "$last" -lt "$ROWS" ]; then printf '  jump #load_%03d\n' "$((block + 1))"; else echo '  jump #measure'; fi
            block=$((block + 1))
        done
        cat <<FL
#measure
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexBuild(db, 'by_status')
  dblm.indexDefine(db, 'by_zone', 'zone')
  dblm.indexBuild(db, 'by_zone')
  for($ROUNDS, round, '#warm_indexed')
  for($ROUNDS, round, '#warm_scan')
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
  # Equality between two wrong results is not a valid benchmark. Verify each
  # execution path independently against the known generated hit count.
  indexed.actualCount == $hits
  scanned.actualCount == $hits
  indexed.execution.recordsMatched == $hits
  scanned.execution.recordsMatched == $hits
  indexed_count == $hits
  primary_count == $hits
  indexed.actualCount == scanned.actualCount
  indexed.plan == 'linear_index_plan'
  scanned.plan == 'primary_scan'
  dblm.close(db)
  OK
#warm_indexed
  dblm.explainAnalyze(db, '*', '\$.status = "hit" and \$.zone = "hit"')
  next
#warm_scan
  dblm.explainAnalyze(db, '*', '\$.mirror = "hit" and \$.mirror_zone = "hit"')
  next
FL
    } > "$src"
    "$FLC" -o "$fb" "$src"
    (cd "$TMP" && "$FLVM" "$fb")
}

printf 'DBLM planner vs primary scan: rows=%s rounds=%s mapSize=%s\n' "$ROWS" "$ROUNDS" "$MAP_SIZE"
for pct in 1 10 49 50 51 90; do run_selectivity "$pct"; done
