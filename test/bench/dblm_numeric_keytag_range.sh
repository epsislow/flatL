#!/bin/sh
# Compare integer Key Tags range planning with and without the ordered numeric DBI.
# Usage: FLAT_DBLM_NUMERIC_ROWS=20000 FLAT_DBLM_NUMERIC_ROUNDS=7 sh ... REPO_ROOT
set -eu
ROOT="$(cd "${1:?repo root}" && pwd)"
ROWS="${FLAT_DBLM_NUMERIC_ROWS:-20000}"
ROUNDS="${FLAT_DBLM_NUMERIC_ROUNDS:-7}"
MAP_SIZE="${FLAT_DBLM_NUMERIC_MAP_SIZE:-268435456}"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1024 ] || { echo 'FLAT_DBLM_NUMERIC_ROWS must be >= 1024' >&2; exit 2; }
[ "$ROUNDS" -ge 1 ] && [ "$ROUNDS" -le 100 ] || { echo 'FLAT_DBLM_NUMERIC_ROUNDS must be 1..100' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'FLAT_DBLM_NUMERIC_MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_numeric_range_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

run_mode() {
  numeric=$1
  permille=$2
  hits=$((ROWS * permille / 1000))
  [ "$hits" -gt 0 ] || hits=1
  case "$permille" in 1) pct=0.1 ;; 10) pct=1 ;; 100) pct=10 ;; 500) pct=50 ;; 900) pct=90 ;; *) echo "unsupported selectivity: $permille" >&2; exit 2 ;; esac
  upper=$((hits - 1))
  src="$TMP/numeric_${numeric}_${pct}.fl"
  fb="$TMP/numeric_${numeric}_${pct}.fb"
  {
    echo 'use native dblm'
    echo 'use native math'
    echo '#main'
    printf "  db = dblm.open('store', {mapSize: %s, keyTagMode: 1, numericKeyIndex: %s})\n" "$MAP_SIZE" "$numeric"
    echo '  tx = dblm.begin(db, '\''write'\'')'
    echo "  for($ROWS, i, '#insert')"
    echo '  dblm.commit(tx)'
    echo '  build_start = clock.now_us()'
    echo '  dblm.keyTagRebuildStart(db)'
    echo '  key_status = dblm.keyTagRebuildStep(db, 1000000)'
    echo "  key_status.state == 'READY'"
    if [ "$numeric" = 1 ]; then
      echo '  dblm.numericIndexBuild(db)'
      echo '  numeric_status = dblm.numericIndexBuildStep(db, 1000000)'
      echo "  numeric_status.state == 'READY'"
    fi
    echo '  build_finish = clock.now_us()'
    echo "  build_us = math.calc('build_finish - build_start')"
    echo '  build_text = str.from_num(build_us, 0)'
    echo "  io.outln(str.concat('DBLM-BUILD|mode=$numeric|keytags_numeric_us=', build_text))"
    printf "  query = 'stock between 0 and %s'\n" "$upper"
    echo "  analysis = dblm.explainAnalyze(db, '*', '$.kind = \"record\"', query)"
    echo "  analysis.actualCount == $hits"
    if [ "$numeric" = 1 ]; then
      echo "  analysis.keyTags.numericIndexUsed == true"
      echo "  analysis.keyTags.numericIndexState == 'READY'"
      echo "  analysis.keyTags.strategy == 'numeric_btree_range'"
    else
      echo "  analysis.keyTags.numericIndexUsed == false"
      echo "  analysis.keyTags.numericIndexState == 'DISABLED'"
    fi
    echo '  io.outln(analysis.keyTags.strategy)'
    echo '  io.outln(analysis.execution.recordsFetched)'
    echo '  io.outln(analysis.execution.recordsEvaluated)'
    echo "  for(2, r, '#warm')"
    echo '  total_us = 0'
    echo "  for($ROUNDS, r, '#measure')"
    echo "  average_us = math.calc('total_us / $ROUNDS')"
    echo "  io.outln('DBLM-NUMERIC-RANGE mode=$numeric rows=$ROWS selectivity=${pct}% hits=$hits rounds=$ROUNDS')"
    echo '  io.outln(average_us)'
    echo '  dblm.close(db)'
    echo '  OK'
    echo '#insert'
    echo '  idx = str.from_num(i, 0)'
    echo "  key = str.concat('record=', idx, '/stock=', idx)"
    echo "  dblm.set(tx, key, '{\"kind\":\"record\"}')"
    echo '  next'
    echo '#warm'
    echo "  warm_count = dblm.count(db, query, '*')"
    echo "  warm_count == $hits"
    echo '  next'
    echo '#measure'
    echo '  start = clock.now_us()'
    echo "  measured = dblm.count(db, query, '*')"
    echo '  finish = clock.now_us()'
    echo "  measured == $hits"
    echo "  elapsed = math.calc('finish - start')"
    echo "  total_us = math.calc('total_us + elapsed')"
    echo '  round_text = str.from_num(r, 0)'
    echo '  elapsed_text = str.from_num(elapsed, 0)'
    echo "  sample_line = str.concat('DBLM-SAMPLE|numeric_${numeric}_sel_${pct}|', round_text, '|')"
    echo '  sample_line = str.concat(sample_line, elapsed_text)'
    echo '  io.outln(sample_line)' 
    echo '  next'
  } > "$src"
  "$ROOT/bin/flc" -o "$fb" "$src"
  mkdir -p "$TMP/run_${numeric}_${pct}"
  sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$fb" "$src" "$TMP/run_${numeric}_${pct}"
}

printf 'DBLM numeric Key Tags range benchmark: rows=%s rounds=%s mapSize=%s\n' "$ROWS" "$ROUNDS" "$MAP_SIZE"
for permille in 1 10 100 500 900; do
  run_mode 0 "$permille"
  run_mode 1 "$permille"
done
