#!/bin/sh
# Compare text KV get/set vs getPath/setPath and (format 1 only) *Val APIs on the
# same indexed JSON documents. Fixture matches dblm_json_path_compare.sh.
# Usage: FLAT_DBLM_KV_PATH_ROWS=2000 FLAT_DBLM_KV_PATH_ROUNDS=3 \
#        FLAT_DBLM_KV_PATH_WARMUPS=1 sh test/bench/dblm_json_kv_vs_path_indexed.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_KV_PATH_ROWS:-2000}"
ROUNDS="${FLAT_DBLM_KV_PATH_ROUNDS:-3}"
WARMUPS="${FLAT_DBLM_KV_PATH_WARMUPS:-1}"
MAP_SIZE="${FLAT_DBLM_KV_PATH_MAP_SIZE:-268435456}"
HEARTBEAT_SECS="${FLAT_DBLM_KV_PATH_HEARTBEAT_SECS:-30}"
TMP="${TMPDIR:-/tmp}/flatl_dblm_kv_path_$$"
for pair in "ROWS:$ROWS" "ROUNDS:$ROUNDS" "WARMUPS:$WARMUPS" "MAP_SIZE:$MAP_SIZE" "HEARTBEAT_SECS:$HEARTBEAT_SECS"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 100 ] || { echo 'ROWS must be >= 100' >&2; exit 2; }
[ "$ROUNDS" -ge 3 ] || { echo 'ROUNDS must be >= 3' >&2; exit 2; }
[ "$HEARTBEAT_SECS" -ge 1 ] || { echo 'HEARTBEAT_SECS must be >= 1' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

emit_timed_loop() {
  _op=$1
  _label=$2
  cat >> "$src" <<FL
  t0 = clock.now_us()
  for($ROWS, i, '#$_label')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-KV-PATH-SAMPLE|format=$format|op=$_op|elapsed_us=', n))

FL
}

make_source() {
  format=$1
  src="$TMP/kv-path-$format.fl"
  fb="$TMP/kv-path-$format.fb"
  if [ "$format" -eq 0 ]; then
    doc_london='{"profile":{"city":"London","temporary":true},"tags":["blue","green"],"score":42}'
  else
    doc_london='{"profile":{"city":"London","temporary":true},"score":42,"tags":["blue","green"]}'
  fi
  cat > "$src" <<FL
use native dblm
use native math
#main
  db = dblm.open('kv-path-bench.lmdb', {jsonFormat: $format, mapSize: $MAP_SIZE})
  doc_london = '$doc_london'
  for($ROWS, i, '#insert')
  t0 = clock.now_us()
  dblm.indexDefine(db, 'by_city', 'profile.city')
  dblm.indexBuild(db, 'by_city')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-KV-PATH-SAMPLE|format=$format|op=index_build|elapsed_us=', n))

FL
  emit_timed_loop get_path get_path
  if [ "$format" -eq 1 ]; then
    emit_timed_loop get_path_val get_path_val
  fi
  emit_timed_loop get_full get_full
  if [ "$format" -eq 1 ]; then
    emit_timed_loop get_val get_val
  fi
  emit_timed_loop set_path set_path
  if [ "$format" -eq 1 ]; then
    emit_timed_loop set_path_val set_path_val
  fi
  emit_timed_loop set_full set_full
  if [ "$format" -eq 1 ]; then
    emit_timed_loop set_val set_val
  fi
  cat >> "$src" <<FL
  t0 = clock.now_us()
  check = dblm.indexCheck(db, 'by_city')
  t1 = clock.now_us()
  check.valid == true
  check.checkedRecords == $ROWS
  check.missingEntries == 0
  check.orphanEntries == 0
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-KV-PATH-SAMPLE|format=$format|op=index_check|elapsed_us=', n))
  dblm.close(db)
  io.outln(str.concat('DBLM-KV-PATH-VERIFY|format=$format|rows=$ROWS|status=PASS'))
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, doc_london)
  next
#index_build_stub
  next
#get_path
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.getPath(db, key, '$.profile.city') == '"London"'
  next
#get_full
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.get(db, key) == doc_london
  next
#set_path
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.setPath(db, key, '$.profile.city', '"Paris"')
  next
#set_full
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, doc_london)
  next
FL
  if [ "$format" -eq 1 ]; then
    cat >> "$src" <<'FL'
#get_path_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.getPathVal(db, key, '$.profile.city') == 'London'
  next
#get_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  doc = dblm.getVal(db, key)
  doc.profile.city == 'London'
  doc.score == 42
  next
#set_path_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.setPathVal(db, key, '$.profile.city', 'Paris')
  next
#set_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.setVal(db, key, {profile: {city: 'London', temporary: true}, score: 42, tags: ['blue', 'green']})
  next
FL
  fi
  "$ROOT/bin/flc" -o "$fb" "$src"
}

run_one() {
  format=$1; label=$2
  work="$TMP/run-$format-$label"
  mkdir -p "$work"
  echo "DBLM-KV-PATH-PHASE|format=$format|sample=$label|status=started"
  (cd "$work" && FLAT_NATIVE_PATH="$ROOT/bin" "$ROOT/bin/flvm" "$TMP/kv-path-$format.fb") > "$work/out" 2> "$work/err" &
  pid=$!
  while kill -0 "$pid" 2>/dev/null; do
    if [ -r "/proc/$pid/stat" ]; then
      state=$(sed 's/.*) //' "/proc/$pid/stat" | cut -d' ' -f1)
      case "$state" in Z|X) break ;; esac
    fi
    sleep "$HEARTBEAT_SECS"
  done
  if wait "$pid"; then :; else status=$?; cat "$work/out"; cat "$work/err" >&2; return "$status"; fi
  cat "$work/out"
  if [ -s "$work/err" ]; then
    cat "$work/err" >&2
    return 1
  fi
  grep -q "^DBLM-KV-PATH-VERIFY|format=$format|rows=$ROWS|status=PASS$" "$work/out" || { echo "verification failed format=$format sample=$label" >&2; return 1; }
  ops="index_build get_path get_full set_path set_full index_check"
  if [ "$format" -eq 1 ]; then
    ops="index_build get_path get_path_val get_full get_val set_path set_path_val set_full set_val index_check"
  fi
  for op in $ops; do
    elapsed=$(sed -n "s/^DBLM-KV-PATH-SAMPLE|format=$format|op=$op|elapsed_us=//p" "$work/out" | tail -n 1)
    case "$elapsed" in ''|*[!0-9]*) echo "missing/invalid $op timing format=$format sample=$label" >&2; return 1;; esac
    case "$label" in
      warmup-*) echo "DBLM-KV-PATH-SAMPLE-RESULT|format=$format|op=$op|sample=$label|elapsed_us=$elapsed|included=0" ;;
      *) printf '%s\n' "$elapsed" >> "$TMP/samples-$format-$op"; echo "DBLM-KV-PATH-SAMPLE-RESULT|format=$format|op=$op|sample=$label|elapsed_us=$elapsed|included=1" ;;
    esac
  done
  echo "DBLM-KV-PATH-PHASE|format=$format|sample=$label|status=finished"
}

echo "DBLM-KV-PATH-CONFIG|rows=$ROWS|rounds=$ROUNDS|warmups=$WARMUPS|map_size=$MAP_SIZE|index=profile.city|fixture=path_compare_record|val_apis=format1_only"
for format in 0 1; do make_source "$format"; done
for format in 0 1; do
  ops="index_build get_path get_full set_path set_full index_check"
  if [ "$format" -eq 1 ]; then
    ops="index_build get_path get_path_val get_full get_val set_path set_path_val set_full set_val index_check"
  fi
  for op in $ops; do : > "$TMP/samples-$format-$op"; done
done
i=1
while [ "$i" -le "$WARMUPS" ]; do run_one 0 "warmup-$i"; run_one 1 "warmup-$i"; i=$((i + 1)); done
i=1
while [ "$i" -le "$ROUNDS" ]; do
  if [ $((i % 2)) -eq 1 ]; then run_one 0 "$i"; run_one 1 "$i"; else run_one 1 "$i"; run_one 0 "$i"; fi
  i=$((i + 1))
done
summarize() {
  format=$1; op=$2; sorted="$TMP/sorted-$format-$op"
  sort -n "$TMP/samples-$format-$op" > "$sorted"
  count=$(wc -l < "$sorted" | tr -d ' ')
  [ "$count" -eq "$ROUNDS" ] || { echo "wrong sample count format=$format op=$op count=$count" >&2; exit 1; }
  median=$(awk -v n="$count" 'NR==int((n+1)/2) {a=$1} NR==int(n/2)+1 {b=$1} END {if (n%2) print a; else printf "%.0f\n", (a+b)/2}' "$sorted")
  p95=$(awk -v n="$count" 'NR==int((95*n+99)/100) {print $1; found=1} END {if (!found) exit 1}' "$sorted")
  min=$(head -n 1 "$sorted"); max=$(tail -n 1 "$sorted")
  echo "DBLM-KV-PATH-SUMMARY|format=$format|op=$op|samples=$count|median_us=$median|p95_us=$p95|min_us=$min|max_us=$max"
}
for format in 0 1; do
  ops="index_build get_path get_full set_path set_full index_check"
  if [ "$format" -eq 1 ]; then
    ops="index_build get_path get_path_val get_full get_val set_path set_path_val set_full set_val index_check"
  fi
  for op in $ops; do summarize "$format" "$op"; done
done
echo 'DBLM-KV-PATH-DONE|correctness=PASS|timing_thresholds=none'