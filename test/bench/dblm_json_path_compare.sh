#!/bin/sh
# Stage1031: compare DBLM JSON text (format 0) and FLJ1 (format 1).
# Usage: FLAT_DBLM_JSON_PATH_ROWS=2000 FLAT_DBLM_JSON_PATH_ROUNDS=3 \
#        FLAT_DBLM_JSON_PATH_WARMUPS=1 sh test/bench/dblm_json_path_compare.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_JSON_PATH_ROWS:-2000}"
ROUNDS="${FLAT_DBLM_JSON_PATH_ROUNDS:-3}"
WARMUPS="${FLAT_DBLM_JSON_PATH_WARMUPS:-1}"
MAP_SIZE="${FLAT_DBLM_JSON_PATH_MAP_SIZE:-268435456}"
HEARTBEAT_SECS="${FLAT_DBLM_JSON_PATH_HEARTBEAT_SECS:-30}"
TMP_BASE="${TMPDIR:-${TMP:-.}}"
TMP_BASE=$(cd "$TMP_BASE" && pwd)
TMP="$TMP_BASE/flatl_dblm_json_path_$$"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "WARMUPS:$WARMUPS" "MAP_SIZE:$MAP_SIZE" "HEARTBEAT_SECS:$HEARTBEAT_SECS"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 100 ] || { echo 'ROWS must be >= 100' >&2; exit 2; }
[ "$ROUNDS" -ge 3 ] || { echo 'ROUNDS must be >= 3' >&2; exit 2; }
[ "$WARMUPS" -ge 0 ] || { echo 'WARMUPS must be >= 0' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ "$HEARTBEAT_SECS" -ge 1 ] || { echo 'HEARTBEAT_SECS must be >= 1' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

make_source() {
  format=$1
  src="$TMP/json-path-$format.fl"
  fb="$TMP/json-path-$format.fb"
  cat > "$src" <<FL
use native dblm
use native math
#main
  db = dblm.open('json-path-bench.lmdb', {jsonFormat: $format, mapSize: $MAP_SIZE})
  for($ROWS, i, '#insert')
  stats = dblm.storageStats(db)
  map_n = str.from_num(stats.mapSize, 0)
  used_n = str.from_num(stats.usedBytes, 0)
  data_n = str.from_num(stats.dataFileBytes, 0)
  free_n = str.from_num(stats.freeMapBytes, 0)
  io.outln(str.concat('DBLM-JSON-PATH-STORAGE|format=$format|phase=fixture|map_size=', map_n, '|used_bytes=', used_n, '|data_file_bytes=', data_n, '|free_map_bytes=', free_n))

  t0 = clock.now_us()
  dblm.indexDefine(db, 'by_city', 'profile.city')
  dblm.indexBuild(db, 'by_city')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=index_build|elapsed_us=', n))
  stats = dblm.storageStats(db)
  map_n = str.from_num(stats.mapSize, 0)
  used_n = str.from_num(stats.usedBytes, 0)
  data_n = str.from_num(stats.dataFileBytes, 0)
  free_n = str.from_num(stats.freeMapBytes, 0)
  io.outln(str.concat('DBLM-JSON-PATH-STORAGE|format=$format|phase=index_built|map_size=', map_n, '|used_bytes=', used_n, '|data_file_bytes=', data_n, '|free_map_bytes=', free_n))

  t0 = clock.now_us()
  check = dblm.indexCheck(db, 'by_city')
  t1 = clock.now_us()
  check.valid == true
  check.checkedRecords == $ROWS
  check.missingEntries == 0
  check.orphanEntries == 0
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=index_check_before|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#get_path')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=get_path|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#set_path')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=set_path|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#del_path')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=del_path|elapsed_us=', n))
  dblm.getPath(db, 'record/0', '$.profile.city') == '"Paris"'
  dblm.getPath(db, 'record/0', '$.profile.temporary') == null

  t0 = clock.now_us()
  dblm.indexRebuild(db, 'by_city')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=index_rebuild|elapsed_us=', n))

  t0 = clock.now_us()
  check = dblm.indexCheck(db, 'by_city')
  t1 = clock.now_us()
  check.valid == true
  check.checkedRecords == $ROWS
  check.missingEntries == 0
  check.orphanEntries == 0
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=index_check_after_rebuild|elapsed_us=', n))
  stats = dblm.storageStats(db)
  map_n = str.from_num(stats.mapSize, 0)
  used_n = str.from_num(stats.usedBytes, 0)
  data_n = str.from_num(stats.dataFileBytes, 0)
  free_n = str.from_num(stats.freeMapBytes, 0)
  io.outln(str.concat('DBLM-JSON-PATH-STORAGE|format=$format|phase=after_rebuild|map_size=', map_n, '|used_bytes=', used_n, '|data_file_bytes=', data_n, '|free_map_bytes=', free_n))

  t0 = clock.now_us()
  dblm.mapGrow(db, $((MAP_SIZE * 2)), 0)
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-PATH-SAMPLE|format=$format|op=map_grow|elapsed_us=', n))
  stats = dblm.storageStats(db)
  stats.mapSize >= $((MAP_SIZE * 2))
  map_n = str.from_num(stats.mapSize, 0)
  used_n = str.from_num(stats.usedBytes, 0)
  data_n = str.from_num(stats.dataFileBytes, 0)
  free_n = str.from_num(stats.freeMapBytes, 0)
  io.outln(str.concat('DBLM-JSON-PATH-STORAGE|format=$format|phase=after_map_grow|map_size=', map_n, '|used_bytes=', used_n, '|data_file_bytes=', data_n, '|free_map_bytes=', free_n))
  dblm.close(db)
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, '{"profile":{"city":"London","temporary":true},"tags":["blue","green"],"score":42}')
  next
#get_path
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.getPath(db, key, '$.profile.city') == '"London"'
  next
#set_path
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.setPath(db, key, '$.profile.city', '"Paris"')
  next
#del_path
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.delPath(db, key, '$.profile.temporary')
  next
FL
  "$ROOT/bin/flc" -o "$fb" "$src"
  printf '%s\n' "$fb"
}

run_one() {
  format=$1; label=$2
  fb="$TMP/json-path-$format.fb"
  work="$TMP/run-$format-$label"
  mkdir -p "$work"
  echo "DBLM-JSON-PATH-PHASE|format=$format|run=$label|status=started|heartbeat_secs=$HEARTBEAT_SECS"
  (cd "$work" && FLAT_NATIVE_PATH="$ROOT/bin" "$ROOT/bin/flvm" "$fb") > "$work/out" 2> "$work/err" &
  pid=$!
  waited=0
  while kill -0 "$pid" 2>/dev/null; do
    # On Linux/Termux, kill -0 also succeeds for an exited child that is
    # waiting to be reaped. Break on zombie state so wait below can collect it.
    if [ -r "/proc/$pid/stat" ]; then
      state=$(sed 's/.*) //' "/proc/$pid/stat" | cut -d' ' -f1)
      case "$state" in Z|X) break ;; esac
    fi
    sleep "$HEARTBEAT_SECS"
    if kill -0 "$pid" 2>/dev/null; then
      waited=$((waited + HEARTBEAT_SECS))
      echo "DBLM-JSON-PATH-HEARTBEAT|format=$format|run=$label|elapsed_wait_secs=$waited"
    fi
  done
  if wait "$pid"; then :; else status=$?; cat "$work/out"; cat "$work/err" >&2; return "$status"; fi
  cat "$work/out"
  if [ -s "$work/err" ]; then
    if [ "${FLAT_DBLM_JSON_PATH_PROFILE:-0}" != 0 ] &&
       grep -q '^DBLM-JSON-PATH-PROFILE|' "$work/err" &&
       [ "$(grep -vc '^DBLM-JSON-PATH-PROFILE|' "$work/err")" -eq 0 ]; then
      cat "$work/err"
    else
      cat "$work/err" >&2
      return 1
    fi
  fi
  grep -q "^DBLM-JSON-PATH-SAMPLE|format=$format|op=index_check_after_rebuild|" "$work/out" || { echo 'missing benchmark samples' >&2; return 1; }
  grep -q "^DBLM-JSON-PATH-SAMPLE|format=$format|op=map_grow|" "$work/out" || { echo 'missing mapGrow sample' >&2; return 1; }
  # POSIX test's != operator performs a literal string comparison here;
  # the unquoted warmup-* token is not a portable pattern match. Use case
  # so warm-up runs never enter the measured sample/statistics files.
  case "$label" in
    warmup-*) ;;
    *)
      grep '^DBLM-JSON-PATH-SAMPLE|' "$work/out" >> "$TMP/samples"
      grep '^DBLM-JSON-PATH-STORAGE|' "$work/out" >> "$TMP/storage"
      ;;
  esac
  echo "DBLM-JSON-PATH-PHASE|format=$format|run=$label|status=finished"
}

: > "$TMP/samples"
: > "$TMP/storage"
for format in 0 1; do make_source "$format" >/dev/null; done
echo "DBLM-JSON-PATH-CONFIG|rows=$ROWS|rounds=$ROUNDS|warmups=$WARMUPS|map_size=$MAP_SIZE|map_grow=2x|durability=lmdb-default|writes=individual-autocommit|formats=0,1"
i=1
while [ "$i" -le "$WARMUPS" ]; do
  run_one 0 "warmup-$i"
  run_one 1 "warmup-$i"
  i=$((i + 1))
done
i=1
while [ "$i" -le "$ROUNDS" ]; do
  if [ $((i % 2)) -eq 1 ]; then run_one 0 "$i"; run_one 1 "$i"; else run_one 1 "$i"; run_one 0 "$i"; fi
  i=$((i + 1))
done
for format in 0 1; do
  for op in index_build index_check_before get_path set_path del_path index_rebuild index_check_after_rebuild map_grow; do
    values="$TMP/values-$format-$op"
    awk -F'|' -v f="$format" -v o="$op" '$1=="DBLM-JSON-PATH-SAMPLE" && $2=="format="f && $3=="op="o {sub("elapsed_us=", "", $4); print $4}' "$TMP/samples" | sort -n > "$values"
    count=$(wc -l < "$values" | tr -d ' ')
    [ "$count" -eq "$ROUNDS" ] || { echo "wrong sample count format=$format op=$op count=$count" >&2; exit 1; }
    median=$(awk -v n="$count" 'NR==int((n+1)/2) {a=$1} NR==int(n/2)+1 {b=$1} END {if(n%2) print a; else printf "%.0f\n",(a+b)/2}' "$values")
    p95=$(tail -n 1 "$values")
    echo "DBLM-JSON-PATH-SUMMARY|format=$format|op=$op|samples=$count|median_us=$median|p95_us=$p95"
  done
done
cat "$TMP/storage"
echo 'DBLM-JSON-PATH-DONE|correctness=PASS|timing_thresholds=none'
