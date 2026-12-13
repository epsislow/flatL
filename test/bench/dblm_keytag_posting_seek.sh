#!/bin/sh
# Informational benchmark for skewed Key Tags posting intersections.
# A common atom has ROWS postings while a selective atom has one posting at
# the final primary key. The indexed planner should use MDB_GET_BOTH_RANGE
# to seek the common stream directly to that final key.
# Usage: FLAT_DBLM_KEYTAG_SEEK_ROWS=50000 sh test/bench/dblm_keytag_posting_seek.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_KEYTAG_SEEK_ROWS:-50000}"
ROUNDS="${FLAT_DBLM_KEYTAG_SEEK_ROUNDS:-7}"
MAP_SIZE="${FLAT_DBLM_KEYTAG_SEEK_MAP_SIZE:-1073741824}"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1000 ] || { echo 'FLAT_DBLM_KEYTAG_SEEK_ROWS must be >= 1000' >&2; exit 2; }
[ "$ROUNDS" -ge 1 ] && [ "$ROUNDS" -le 50 ] || { echo 'FLAT_DBLM_KEYTAG_SEEK_ROUNDS must be 1..50' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_keytag_seek_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
cat > "$TMP/seek.fl" <<FL
use native dblm
use native math
use native list
#main
  db = dblm.open('seek.lmdb', {keyTagMode: 1, mapSize: $MAP_SIZE})
  tx = dblm.begin(db, 'write')
  for($ROWS, i, '#insert')
  dblm.commit(tx)
  dblm.set(db, 'z/group:common/marker:target', '{"status":"ready"}')
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexBuild(db, 'by_status')
  dblm.keyTagRebuildStart(db)
  state = dblm.keyTagRebuildStep(db, $((ROWS + 100)))
  state.state == 'READY'
  tags = 'group = "common" AND marker = "target"'
  total_us = 0
  for($ROUNDS, r, '#measure_query')
  average_us = math.calc('total_us / $ROUNDS')
  average_text = str.from_num(average_us, 0)
  io.outln('DBLM-KEYTAG-SEEK rows=$ROWS hits=1 rounds=$ROUNDS')
  io.outln(str.concat('DBLM-KEYTAG-SEEK avg_find_us=', average_text))
  analysis = dblm.explainAnalyze(db, '*', '\$.status = "ready"', tags)
  analysis.plan == 'mixed_index_cursor_intersection'
  analysis.actualCount == 1
  analysis.execution.fallback == false
  operation = list.get(analysis.operations, 0)
  reads_text = str.from_num(operation.postingKeysRead, 0)
  io.outln('DBLM-KEYTAG-SEEK fallback=false')
  io.outln(str.concat('DBLM-KEYTAG-SEEK posting_keys_read=', reads_text))
  dblm.close(db)
  OK
#measure_query
  start = clock.now_us()
  found = dblm.find(db, tags, '\$.status = "ready"', 10, 0)
  finish = clock.now_us()
  list.len(found) == 1
  elapsed = math.calc('finish - start')
  total_us = math.calc('total_us + elapsed')
  next
#insert
  index_text = str.from_num(i, 0)
  key = str.concat('k-', index_text, '/group:common')
  dblm.set(tx, key, '{"status":"ready"}')
  next
FL
"$ROOT/bin/flc" -o "$TMP/seek.fb" "$TMP/seek.fl"
(cd "$TMP" && "$ROOT/bin/flvm" seek.fb)
