#!/bin/sh
# Informational benchmark for DBLM multi-value extraction allocation growth.
# Usage: FLAT_DBLM_ARRAY_VALUES=128 FLAT_DBLM_ARRAY_WRITES=2000 sh test/bench/dblm_multivalue_extraction.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
VALUES="${FLAT_DBLM_ARRAY_VALUES:-128}"
WRITES="${FLAT_DBLM_ARRAY_WRITES:-2000}"
for pair in "VALUES:$VALUES" "WRITES:$WRITES"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$VALUES" -ge 8 ] && [ "$VALUES" -le 512 ] || { echo 'FLAT_DBLM_ARRAY_VALUES must be 8..512' >&2; exit 2; }
[ "$WRITES" -ge 1 ] || { echo 'FLAT_DBLM_ARRAY_WRITES must be >= 1' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
TMP="${TMPDIR:-/tmp}/flatl_dblm_multivalue_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
{
  cat <<FL
use native dblm
use native math
#main
  db = dblm.open('multi.lmdb')
  json = '{"tags":['
FL
  i=0
  while [ "$i" -lt "$VALUES" ]; do
    piece=""
    j=0
    while [ "$j" -lt 8 ] && [ $((i + j)) -lt "$VALUES" ]; do
      if [ -n "$piece" ] || [ "$i" -gt 0 ]; then piece="$piece,"; fi
      tag=$(printf '%03d' $((i + j)))
      piece="$piece\"tag$tag\""
      j=$((j + 1))
    done
    printf "  json = str.concat(json, '%s')\n" "$piece"
    i=$((i + j))
  done
  cat <<FL
  json = str.concat(json, ']}')
  dblm.set(db, 'item/1', json)
  dblm.indexDefine(db, 'by_tag', 'tags')
  dblm.indexBuild(db, 'by_tag')
  start = clock.now_us()
  tx = dblm.begin(db, 'write')
  for($WRITES, i, '#overwrite')
  dblm.commit(tx)
  finish = clock.now_us()
  elapsed = math.calc('finish - start')
  average_us = math.calc('elapsed / $WRITES')
  io.outln('DBLM-MULTIVALUE values=$VALUES writes=$WRITES')
  io.outln('DBLM-MULTIVALUE overwrite_avg_us:')
  io.outln(str.from_num(average_us, 2))
  dblm.close(db)
  OK
#overwrite
  dblm.set(tx, 'item/1', json)
  next
FL
} > "$TMP/multi.fl"
"$ROOT/bin/flc" -o "$TMP/multi.fb" "$TMP/multi.fl"
sh "$ROOT/test/bench/run_flatl_benchmark.sh" "$ROOT" "$TMP/multi.fb" "$TMP/multi.fl" "$TMP/run_multi"
