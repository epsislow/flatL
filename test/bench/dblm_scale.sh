#!/bin/sh
# Informational DBLM scale benchmark: insert, index build/rebuild, indexed updates,
# count/find and storage footprint. Usage: FLAT_DBLM_SCALE_ROWS=100000 sh ... REPO_ROOT
set -eu
ROOT="$(cd "${1:?repo root}" && pwd)"
ROWS="${FLAT_DBLM_SCALE_ROWS:-100000}"
UPDATE_ROWS="${FLAT_DBLM_SCALE_UPDATE_ROWS:-10000}"
MAP_SIZE="${FLAT_DBLM_SCALE_MAP_SIZE:-1073741824}"
INDEXED="${FLAT_DBLM_SCALE_INDEXED:-1}"
for pair in "ROWS:$ROWS" "UPDATE_ROWS:$UPDATE_ROWS" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1000 ] || { echo 'FLAT_DBLM_SCALE_ROWS must be >= 1000' >&2; exit 2; }
[ "$UPDATE_ROWS" -le "$ROWS" ] || UPDATE_ROWS=$ROWS
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'FLAT_DBLM_SCALE_MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_scale_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
if [ "$INDEXED" = 0 ]; then
cat > "$TMP/scale.fl" <<FL
use native dblm
use native math
#main
  db = dblm.open('scale.lmdb', {mapSize: $MAP_SIZE})
  tx = dblm.begin(db, 'write')
  t0 = clock.now_us()
  for($ROWS, i, '#insert')
  t1 = clock.now_us()
  dblm.commit(tx)
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE insert_us=', n))
  dblm.count(db) == $ROWS
  stats = dblm.storageStats(db)
  n = str.from_num(stats.mapSize, 0)
  io.outln(str.concat('DBLM-SCALE rows=$ROWS map_bytes=', n))
  n = str.from_num(stats.dataFileBytes, 0)
  io.outln(str.concat('DBLM-SCALE data_file_bytes=', n))
  dblm.close(db)
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(tx, key, '{"kind":"record","state":"ready","payload":"fixed-payload"}')
  next
FL
"$ROOT/bin/flc" -o "$TMP/scale.fb" "$TMP/scale.fl"
sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$TMP/scale.fb" "$TMP/scale.fl" "$TMP/run_scale"
exit 0
fi
cat > "$TMP/scale.fl" <<FL
use native dblm
use native math
#main
  db = dblm.open('scale.lmdb', {mapSize: $MAP_SIZE})
  tx = dblm.begin(db, 'write')
  t0 = clock.now_us()
  for($ROWS, i, '#insert')
  t1 = clock.now_us()
  dblm.commit(tx)
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE insert_us=', n))
  dblm.count(db) == $ROWS

  dblm.indexDefine(db, 'by_state', 'state')
  t0 = clock.now_us()
  dblm.indexBuild(db, 'by_state')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE index_build_us=', n))

  t0 = clock.now_us()
  dblm.indexRebuild(db, 'by_state')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE index_rebuild_us=', n))

  t0 = clock.now_us()
  for($UPDATE_ROWS, i, '#update')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE indexed_update_us=', n))

  t0 = clock.now_us()
  counted = dblm.count(db, '*', '\$.state = "updated"')
  t1 = clock.now_us()
  counted == $UPDATE_ROWS
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE indexed_count_us=', n))
  t0 = clock.now_us()
  dblm.find(db, '*', '\$.state = "updated"', 10, 0)
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-SCALE indexed_find_page10_us=', n))
  stats = dblm.storageStats(db)
  n = str.from_num(stats.mapSize, 0)
  io.outln(str.concat('DBLM-SCALE rows=$ROWS updates=$UPDATE_ROWS map_bytes=', n))
  n = str.from_num(stats.dataFileBytes, 0)
  io.outln(str.concat('DBLM-SCALE data_file_bytes=', n))
  dblm.close(db)
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(tx, key, '{"kind":"record","state":"ready","payload":"fixed-payload"}')
  next
#update
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, '{"kind":"record","state":"updated","payload":"fixed-payload"}')
  next
FL
"$ROOT/bin/flc" -o "$TMP/scale.fb" "$TMP/scale.fl"
(cd "$TMP" && "$ROOT/bin/flvm" scale.fb)
