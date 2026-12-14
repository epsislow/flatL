#!/bin/sh
# Informational benchmark for DBLM write-path parsing and Key Tags overwrite work.
# Usage: FLAT_DBLM_WRITE_ROWS=10000 sh test/bench/dblm_write_path.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_WRITE_ROWS:-10000}"
MAP_SIZE="${FLAT_DBLM_WRITE_MAP_SIZE:-1073741824}"
for pair in "ROWS:$ROWS" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 100 ] || { echo 'FLAT_DBLM_WRITE_ROWS must be >= 100' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_write_path_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
cat > "$TMP/write.fl" <<FL
use native dblm
use native math
use native list
#main
  db = dblm.open('write.lmdb', {keyTagMode: 1, mapSize: $MAP_SIZE})
  tx = dblm.begin(db, 'write')
  for($ROWS, i, '#insert')
  dblm.commit(tx)
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexDefine(db, 'by_tier', 'profile.tier')
  dblm.indexDefine(db, 'by_score', 'score')
  dblm.indexDefine(db, 'by_label', 'labels')
  dblm.indexBuild(db, 'by_status')
  dblm.indexBuild(db, 'by_tier')
  dblm.indexBuild(db, 'by_score')
  dblm.indexBuild(db, 'by_label')
  dblm.keyTagRebuildStart(db)
  state = dblm.keyTagRebuildStep(db, $((ROWS + 100)))
  state.state == 'READY'
  start = clock.now_us()
  tx = dblm.begin(db, 'write')
  for($ROWS, i, '#overwrite')
  dblm.commit(tx)
  finish = clock.now_us()
  elapsed = math.calc('finish - start')
  average_us = math.calc('elapsed / $ROWS')
  io.outln('DBLM-WRITE rows=$ROWS indexes=4 keytags=ready')
  io.outln('DBLM-WRITE overwrite_total_us:')
  io.outln(str.from_num(elapsed, 0))
  io.outln('DBLM-WRITE overwrite_avg_us:')
  io.outln(str.from_num(average_us, 2))
  dblm.close(db)
  OK
#insert
  index_text = str.from_num(i, 0)
  key = str.concat('item-', index_text, '/active/stock=20')
  dblm.set(tx, key, '{"status":"ready","profile":{"tier":"gold"},"score":42,"labels":["a","b"]}')
  next
#overwrite
  index_text = str.from_num(i, 0)
  key = str.concat('item-', index_text, '/active/stock=20')
  dblm.set(tx, key, '{"status":"updated","profile":{"tier":"silver"},"score":43,"labels":["b","c"]}')
  next
FL
"$ROOT/bin/flc" -o "$TMP/write.fb" "$TMP/write.fl"
sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$TMP/write.fb" "$TMP/write.fl" "$TMP/run_write"
