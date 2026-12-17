#!/bin/sh
# jsonFormat 1 only: compare application-style *Val vs text JSON + json.parse/stringify.
# Indexed fixture (profile.city) matches dblm_json_kv_vs_path_indexed.sh.
# Usage: FLAT_DBLM_VAL_STR_ROWS=2000 FLAT_DBLM_VAL_STR_ROUNDS=3 \
#        FLAT_DBLM_VAL_STR_WARMUPS=1 sh test/bench/dblm_json_val_vs_stringify_indexed.sh REPO_ROOT
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_VAL_STR_ROWS:-2000}"
ROUNDS="${FLAT_DBLM_VAL_STR_ROUNDS:-3}"
WARMUPS="${FLAT_DBLM_VAL_STR_WARMUPS:-1}"
MAP_SIZE="${FLAT_DBLM_VAL_STR_MAP_SIZE:-268435456}"
HEARTBEAT_SECS="${FLAT_DBLM_VAL_STR_HEARTBEAT_SECS:-30}"
TMP="${TMPDIR:-/tmp}/flatl_dblm_val_str_$$"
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

SRC="$TMP/val-str.fl"
FB="$TMP/val-str.fb"
cat > "$SRC" <<FL
use native dblm
use native math
#main
  db = dblm.open('val-str-bench.lmdb', {jsonFormat: 1, mapSize: $MAP_SIZE})
  doc_london = {profile: {city: 'London', temporary: true}, score: 42, tags: ['blue', 'green']}
  doc_paris = {profile: {city: 'Paris', temporary: true}, score: 42, tags: ['blue', 'green']}
  for($ROWS, i, '#insert')
  t0 = clock.now_us()
  dblm.indexDefine(db, 'by_city', 'profile.city')
  dblm.indexBuild(db, 'by_city')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=index_build|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#get_val')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=get_val|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#get_text')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=get_text|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#set_val')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=set_val|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#set_text')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=set_text|elapsed_us=', n))

  t0 = clock.now_us()
  check = dblm.indexCheck(db, 'by_city')
  t1 = clock.now_us()
  check.valid == true
  check.checkedRecords == $ROWS
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-VAL-STR-SAMPLE|op=index_check|elapsed_us=', n))
  dblm.close(db)
  io.outln('DBLM-VAL-STR-VERIFY|rows=$ROWS|status=PASS')
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  json.stringify(doc_london) -> text
  dblm.set(db, key, text)
  next
#get_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  doc = dblm.getVal(db, key)
  doc.profile.city == 'London'
  doc.score == 42
  next
#get_text
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  text = dblm.get(db, key)
  doc = json.parse(text)
  doc.profile.city == 'London'
  doc.score == 42
  next
#set_val
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.setVal(db, key, doc_paris)
  next
#set_text
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  json.stringify(doc_london) -> text
  dblm.set(db, key, text)
  next
FL
"$ROOT/bin/flc" -o "$FB" "$SRC"

run_one() {
  label=$1
  work="$TMP/run-$label"
  mkdir -p "$work"
  echo "DBLM-VAL-STR-PHASE|sample=$label|status=started"
  (cd "$work" && FLAT_NATIVE_PATH="$ROOT/bin" "$ROOT/bin/flvm" "$FB") > "$work/out" 2> "$work/err" &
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
  grep -q "^DBLM-VAL-STR-VERIFY|rows=$ROWS|status=PASS$" "$work/out" || { echo "verification failed sample=$label" >&2; return 1; }
  for op in index_build get_val get_text set_val set_text index_check; do
    elapsed=$(sed -n "s/^DBLM-VAL-STR-SAMPLE|op=$op|elapsed_us=//p" "$work/out" | tail -n 1)
    case "$elapsed" in ''|*[!0-9]*) echo "missing/invalid $op sample=$label" >&2; return 1;; esac
    case "$label" in
      warmup-*) echo "DBLM-VAL-STR-SAMPLE-RESULT|op=$op|sample=$label|elapsed_us=$elapsed|included=0" ;;
      *) printf '%s\n' "$elapsed" >> "$TMP/samples-$op"; echo "DBLM-VAL-STR-SAMPLE-RESULT|op=$op|sample=$label|elapsed_us=$elapsed|included=1" ;;
    esac
  done
  echo "DBLM-VAL-STR-PHASE|sample=$label|status=finished"
}

echo "DBLM-VAL-STR-CONFIG|rows=$ROWS|rounds=$ROUNDS|warmups=$WARMUPS|jsonFormat=1|index=profile.city|get_text_includes=json.parse|set_text_includes=json.stringify"
for op in index_build get_val get_text set_val set_text index_check; do : > "$TMP/samples-$op"; done
i=1
while [ "$i" -le "$WARMUPS" ]; do run_one "warmup-$i"; i=$((i + 1)); done
i=1
while [ "$i" -le "$ROUNDS" ]; do run_one "$i"; i=$((i + 1)); done
summarize() {
  op=$1; sorted="$TMP/sorted-$op"
  sort -n "$TMP/samples-$op" > "$sorted"
  count=$(wc -l < "$sorted" | tr -d ' ')
  [ "$count" -eq "$ROUNDS" ] || { echo "wrong sample count op=$op count=$count" >&2; exit 1; }
  median=$(awk -v n="$count" 'NR==int((n+1)/2) {a=$1} NR==int(n/2)+1 {b=$1} END {if (n%2) print a; else printf "%.0f\n", (a+b)/2}' "$sorted")
  p95=$(awk -v n="$count" 'NR==int((95*n+99)/100) {print $1; found=1} END {if (!found) exit 1}' "$sorted")
  min=$(head -n 1 "$sorted"); max=$(tail -n 1 "$sorted")
  echo "DBLM-VAL-STR-SUMMARY|op=$op|samples=$count|rows=$ROWS|median_us=$median|p95_us=$p95|min_us=$min|max_us=$max"
}
for op in index_build get_val get_text set_val set_text index_check; do summarize "$op"; done
echo 'DBLM-VAL-STR-DONE|correctness=PASS|timing_thresholds=none'