#!/bin/sh
# Informational DBLM bulk-delete benchmark for indexed delWhere and prefix scans.
# Usage: FLAT_DBLM_BULK_ROWS=100000 sh ... REPO_ROOT
set -eu
ROOT="$(cd "${1:?repo root}" && pwd)"
ROWS="${FLAT_DBLM_BULK_ROWS:-100000}"
MATCHES="${FLAT_DBLM_BULK_MATCHES:-10000}"
MAP_SIZE="${FLAT_DBLM_BULK_MAP_SIZE:-1073741824}"
for pair in "ROWS:$ROWS" "MATCHES:$MATCHES" "MAP_SIZE:$MAP_SIZE"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 1000 ] || { echo 'FLAT_DBLM_BULK_ROWS must be >= 1000' >&2; exit 2; }
[ "$MATCHES" -le "$ROWS" ] || { echo 'FLAT_DBLM_BULK_MATCHES must be <= ROWS' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'FLAT_DBLM_BULK_MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_bulk_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
KEEP=$((ROWS - MATCHES))
cat > "$TMP/bulk.fl" <<FL
use native dblm
use native math
#main
  db = dblm.open('where.lmdb', {mapSize: $MAP_SIZE})
  tx = dblm.begin(db, 'write')
  for($MATCHES, i, '#insert_match')
  for($KEEP, i, '#insert_keep')
  dblm.commit(tx)
  dblm.indexDefine(db, 'by_remove', 'remove')
  dblm.indexBuild(db, 'by_remove')
  delete_start = clock.now_us()
  removed = dblm.delWhere(db, '*', '\$.remove = true')
  delete_end = clock.now_us()
  delete_us = math.calc('delete_end - delete_start')
  removed == $MATCHES
  remaining = dblm.count(db)
  remaining == $KEEP
  io.outln('DBLM-BULK rows=$ROWS matched=$MATCHES remaining=$KEEP')
  delete_text = str.from_num(delete_us, 0)
  io.outln(str.concat('DBLM-BULK delWhere_us=', delete_text))
  dblm.close(db)

  prefix_db = dblm.open('prefix.lmdb', {mapSize: $MAP_SIZE})
  prefix_tx = dblm.begin(prefix_db, 'write')
  for($ROWS, i, '#insert_prefix')
  dblm.commit(prefix_tx)
  prefix_start = clock.now_us()
  prefix_removed = dblm.delPrefixKeys(prefix_db, 'prefix/')
  prefix_end = clock.now_us()
  prefix_us = math.calc('prefix_end - prefix_start')
  prefix_removed == $ROWS
  dblm.count(prefix_db) == 0
  prefix_text = str.from_num(prefix_us, 0)
  io.outln(str.concat('DBLM-BULK delPrefixKeys_us=', prefix_text))
  dblm.close(prefix_db)
  OK
#insert_match
  index_text = str.from_num(i, 0)
  key = str.concat('where/match/', index_text)
  dblm.set(tx, key, '{"remove":true,"group":"bulk"}')
  next
#insert_keep
  index_text = str.from_num(i, 0)
  key = str.concat('where/keep/', index_text)
  dblm.set(tx, key, '{"remove":false,"group":"bulk"}')
  next
#insert_prefix
  index_text = str.from_num(i, 0)
  key = str.concat('prefix/', index_text)
  dblm.set(prefix_tx, key, '{"kind":"prefix","payload":"fixed"}')
  next
FL
"$ROOT/bin/flc" -o "$TMP/bulk.fb" "$TMP/bulk.fl"
sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$TMP/bulk.fb" "$TMP/bulk.fl" "$TMP/run_bulk"
