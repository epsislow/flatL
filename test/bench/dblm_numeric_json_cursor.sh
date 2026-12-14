#!/bin/sh
# Cross-platform numeric Key Tags B-tree + JSON equality-cursor benchmark.
# Usage: FLAT_DBLM_NUMERIC_JSON_ROWS=10000 FLAT_DBLM_NUMERIC_JSON_ROUNDS=7 sh ... REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_NUMERIC_JSON_ROWS:-10000}"
ROUNDS="${FLAT_DBLM_NUMERIC_JSON_ROUNDS:-7}"
MAP_SIZE="${FLAT_DBLM_NUMERIC_JSON_MAP_SIZE:-1073741824}"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1000 ] || { echo 'FLAT_DBLM_NUMERIC_JSON_ROWS must be >= 1000' >&2; exit 2; }
[ "$ROWS" -le 1000000 ] || { echo 'FLAT_DBLM_NUMERIC_JSON_ROWS must be <= 1000000' >&2; exit 2; }
[ "$ROUNDS" -ge 1 ] && [ "$ROUNDS" -le 50 ] || { echo 'FLAT_DBLM_NUMERIC_JSON_ROUNDS must be 1..50' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'FLAT_DBLM_NUMERIC_JSON_MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
[ -f "$ROOT/bin/libflat_math.so" ] || make -C "$ROOT" bin/libflat_math.so
TMP="${TMPDIR:-/tmp}/flatl_dblm_numeric_json_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
RARE=1
COMMON=$((ROWS - RARE))
cat > "$TMP/numeric_json.fl" <<FL
use native dblm
use native math
#main
  db = dblm.open('numeric_json.lmdb', {mapSize: $MAP_SIZE, keyTagMode: 1, numericKeyIndex: 1, queryMaxCandidates: 64})
  tx = dblm.begin(db, 'write')
  for($RARE, i, '#insert_rare')
  for($COMMON, i, '#insert_common')
  dblm.commit(tx)
  keytag_build_start = clock.now_us()
  dblm.keyTagRebuildStart(db)
  key_status = dblm.keyTagRebuildStep(db, 1000000)
  key_status.state == 'READY'
  keytag_build_finish = clock.now_us()
  keytag_build_us = math.calc('keytag_build_finish - keytag_build_start')
  json_build_start = clock.now_us()
  dblm.indexDefine(db, 'by_group_numeric_json', 'group')
  dblm.indexBuild(db, 'by_group_numeric_json')
  json_build_finish = clock.now_us()
  json_build_us = math.calc('json_build_finish - json_build_start')
  json_query = '\$.group = "rare"'
  small_key_query = 'stock between 0 and $((RARE - 1)) and status = 1'

  dictionary = dblm.explainAnalyze(db, '*', json_query, small_key_query)
  dictionary.keyTags.numericIndexUsed == false
  dictionary.keyTags.numericIndexState == 'NOT_FOUND'
  dictionary.keyTags.fallbackReason == 'numeric_index_not_built'
  dictionary.actualCount == $RARE

  numeric_build_start = clock.now_us()
  dblm.numericIndexBuild(db)
  numeric_status = dblm.numericIndexBuildStep(db, 1000000)
  numeric_status.state == 'READY'
  numeric_build_finish = clock.now_us()
  numeric_build_us = math.calc('numeric_build_finish - numeric_build_start')
  ready = dblm.explainAnalyze(db, '*', json_query, small_key_query)
  ready.keyTags.strategy == 'numeric_btree_range'
  ready.keyTags.numericIndexUsed == true
  ready.keyTags.numericIndexState == 'READY'
  ready.keyTags.fallbackReason == 'none'

  for($ROUNDS, r, '#warm')
  for($ROUNDS, r, '#measure')


  io.outln('DBLM-NUMERIC-JSON rows=$ROWS rare=$RARE rounds=$ROUNDS')
  metric_text = str.from_num(keytag_build_us, 0)
  io.outln(str.concat('DBLM-BUILD|keytags_us=', metric_text))
  metric_text = str.from_num(json_build_us, 0)
  io.outln(str.concat('DBLM-BUILD|json_index_us=', metric_text))
  metric_text = str.from_num(numeric_build_us, 0)
  io.outln(str.concat('DBLM-BUILD|numeric_index_us=', metric_text))
  count_text = str.from_num(dictionary.actualCount, 0)
  line = str.concat('DBLM-RESULT|dictionary_fallback|', dictionary.keyTags.strategy, '|')
  line = str.concat(line, dictionary.keyTags.fallbackReason, '|')
  line = str.concat(line, count_text)
  io.outln(line)
  count_text = str.from_num(ready.actualCount, 0)
  line = str.concat('DBLM-RESULT|numeric_json_cursor|', ready.keyTags.strategy, '|')
  line = str.concat(line, ready.keyTags.fallbackReason, '|')
  line = str.concat(line, count_text)
  io.outln(line)
  metric_text = str.from_num(ready.keyTags.postingsRead, 0)
  io.outln(str.concat('DBLM-METRICS|postings=', metric_text))
  metric_text = str.from_num(ready.keyTags.candidatesBefore, 0)
  io.outln(str.concat('DBLM-METRICS|before=', metric_text))
  metric_text = str.from_num(ready.keyTags.candidatesAfter, 0)
  io.outln(str.concat('DBLM-METRICS|after=', metric_text))
  metric_text = str.from_num(ready.execution.recordsEvaluated, 0)
  io.outln(str.concat('DBLM-METRICS|evaluated=', metric_text))
  metric_text = str.from_num(ready.keyTags.temporaryBytes, 0)
  io.outln(str.concat('DBLM-METRICS|temporary_bytes=', metric_text))
  dblm.close(db)

  budget_db = dblm.open('budget_numeric_json.lmdb', {mapSize: $MAP_SIZE, keyTagMode: 1, numericKeyIndex: 1, queryMaxCandidates: 6})
  budget_tx = dblm.begin(budget_db, 'write')
  dblm.set(budget_tx, 'a/stock=10/status=1', '{"group":"yes"}')
  dblm.set(budget_tx, 'b/stock=20/status=1', '{"group":"yes"}')
  dblm.set(budget_tx, 'c/stock=30/status=1', '{"group":"no"}')
  dblm.set(budget_tx, 'd/stock=40/status=1', '{"group":"no"}')
  dblm.commit(budget_tx)
  dblm.keyTagRebuildStart(budget_db)
  budget_key_status = dblm.keyTagRebuildStep(budget_db, 100)
  budget_key_status.state == 'READY'
  dblm.indexDefine(budget_db, 'by_group_budget', 'group')
  dblm.indexBuild(budget_db, 'by_group_budget')
  dblm.numericIndexBuild(budget_db)
  budget_numeric_status = dblm.numericIndexBuildStep(budget_db, 100)
  budget_numeric_status.state == 'READY'
  budget_json_query = '\$.group = "yes"'
  budget_key_query = 'stock between 10 and 40 and status = 1'
  budget = dblm.explainAnalyze(budget_db, '*', budget_json_query, budget_key_query)
  budget.keyTags.strategy == 'keytag_posting_stream'
  budget.keyTags.numericIndexUsed == false
  budget.keyTags.numericIndexState == 'READY'
  budget.keyTags.fallbackReason == 'numeric_range_candidate_budget'
  budget_count = dblm.count(budget_db, budget_key_query, budget_json_query)
  budget_count == 2
  for(2, r, '#warm_budget')
  for($ROUNDS, r, '#measure_budget')
  io.outln('DBLM-RESULT|candidate_budget_fallback|keytag_posting_stream|numeric_range_candidate_budget|2')
  dblm.close(budget_db)
  io.outln('dblm-numeric-json-cursor-perf-ok')
  OK
#insert_rare
  idx = str.from_num(i, 0)
  key = str.concat('record:entry-', idx, '/stock=', idx, '/status=1')
  dblm.set(tx, key, '{"group":"rare"}')
  next
#insert_common
  number = math.calc('i + $RARE')
  idx = str.from_num(number, 0)
  key = str.concat('record:entry-', idx, '/stock=', idx, '/status=1')
  dblm.set(tx, key, '{"group":"common"}')
  next
#warm
  warmed = dblm.count(db, small_key_query, json_query)
  warmed == $RARE
  next
#measure
  start = clock.now_us()
  measured = dblm.count(db, small_key_query, json_query)
  finish = clock.now_us()
  measured == $RARE
  elapsed = math.calc('finish - start')
  round_text = str.from_num(r, 0)
  elapsed_text = str.from_num(elapsed, 0)
  sample_line = str.concat('DBLM-SAMPLE|numeric_json_cursor|', round_text, '|')
  sample_line = str.concat(sample_line, elapsed_text)
  io.outln(sample_line)
  next
#warm_budget
  warmed_budget = dblm.count(budget_db, budget_key_query, budget_json_query)
  warmed_budget == 2
  next
#measure_budget
  start = clock.now_us()
  measured_budget = dblm.count(budget_db, budget_key_query, budget_json_query)
  finish = clock.now_us()
  measured_budget == 2
  elapsed = math.calc('finish - start')
  round_text = str.from_num(r, 0)
  elapsed_text = str.from_num(elapsed, 0)
  sample_line = str.concat('DBLM-SAMPLE|numeric_json_budget_fallback|', round_text, '|')
  sample_line = str.concat(sample_line, elapsed_text)
  io.outln(sample_line)
  next
FL
"$ROOT/bin/flc" -o "$TMP/numeric_json.fb" "$TMP/numeric_json.fl"
mkdir -p "$TMP/run_numeric_json"
sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$TMP/numeric_json.fb" "$TMP/numeric_json.fl" "$TMP/run_numeric_json"
