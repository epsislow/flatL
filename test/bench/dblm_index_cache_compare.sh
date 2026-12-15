#!/bin/sh
# Stage1002: scale DBLM index-cache benchmark across catalog sizes.
# Usage: FLAT_DBLM_INDEX_CACHE_ROWS=500000 FLAT_DBLM_INDEX_CACHE_UPDATES=25000 \
#        FLAT_DBLM_INDEX_CACHE_INDEXES=8 FLAT_DBLM_INDEX_CACHE_ROUNDS=5 \
#        FLAT_DBLM_INDEX_CACHE_WARMUPS=1 FLAT_DBLM_INDEX_CACHE_HEARTBEAT_SECS=30 \
#        sh test/bench/dblm_index_cache_compare.sh REPO_ROOT
set -eu

ROOT=$(cd "${1:?repo root}" && pwd)
ROWS="${FLAT_DBLM_INDEX_CACHE_ROWS:-500000}"
UPDATES="${FLAT_DBLM_INDEX_CACHE_UPDATES:-25000}"
ROUNDS="${FLAT_DBLM_INDEX_CACHE_ROUNDS:-5}"
WARMUPS="${FLAT_DBLM_INDEX_CACHE_WARMUPS:-1}"
MAP_SIZE="${FLAT_DBLM_INDEX_CACHE_MAP_SIZE:-2147483648}"
HEARTBEAT_SECS="${FLAT_DBLM_INDEX_CACHE_HEARTBEAT_SECS:-30}"
INDEXES="${FLAT_DBLM_INDEX_CACHE_INDEXES:-1}"
READY_ROWS=$((ROWS - UPDATES))
BASE_TMP="${TMPDIR:-${TMP:-.}}"
BASE_TMP=$(cd "$BASE_TMP" && pwd)
TMP="$BASE_TMP/flatl_dblm_index_cache_$$"

for pair in "ROWS:$ROWS" "UPDATES:$UPDATES" "ROUNDS:$ROUNDS" "WARMUPS:$WARMUPS" "MAP_SIZE:$MAP_SIZE" "HEARTBEAT_SECS:$HEARTBEAT_SECS" "INDEXES:$INDEXES"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 100 ] || { echo 'ROWS must be >= 100' >&2; exit 2; }
[ "$UPDATES" -ge 1 ] && [ "$UPDATES" -le "$ROWS" ] || { echo 'UPDATES must be in [1, ROWS]' >&2; exit 2; }
[ "$ROUNDS" -ge 3 ] || { echo 'ROUNDS must be >= 3 to report median/P95' >&2; exit 2; }
[ "$WARMUPS" -ge 0 ] || { echo 'WARMUPS must be >= 0' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ "$HEARTBEAT_SECS" -ge 1 ] || { echo 'HEARTBEAT_SECS must be >= 1' >&2; exit 2; }
[ "$INDEXES" -ge 1 ] && [ "$INDEXES" -le 32 ] || { echo 'INDEXES must be in [1, 32]' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

make_source() {
  mode=$1
  src=$2
  payloads="$src.payloads"
  defs="$src.defs"
  builds="$src.builds"
  checks="$src.checks"
  : > "$defs"
  : > "$builds"
  : > "$checks"
  cat > "$payloads" <<'PAYLOADS'
  insert_json = '{"kind":"record","state":"ready","payload":"fixed-payload"'
  update_json = '{"kind":"record","state":"updated","payload":"fixed-payload"'
PAYLOADS
  printf "  dblm.indexDefine(db, 'by_state', 'state')\n" >> "$defs"
  printf "  dblm.indexBuild(db, 'by_state')\n" >> "$builds"
  printf "  check = dblm.indexCheck(db, 'by_state')\n  check.valid == true\n  check.checkedRecords == $ROWS\n  check.missingEntries == 0\n  check.orphanEntries == 0\n" >> "$checks"
  index_i=2
  while [ "$index_i" -le "$INDEXES" ]; do
    field=$(printf 'f%02d' "$index_i")
    value=$(printf 'fixed-%02d' "$index_i")
    printf "  insert_json = str.concat(insert_json, ',\"%s\":\"%s\"')\n" "$field" "$value" >> "$payloads"
    printf "  update_json = str.concat(update_json, ',\"%s\":\"%s\"')\n" "$field" "$value" >> "$payloads"
    printf "  dblm.indexDefine(db, 'by_%s', '%s')\n" "$field" "$field" >> "$defs"
    printf "  dblm.indexBuild(db, 'by_%s')\n" "$field" >> "$builds"
    printf "  check = dblm.indexCheck(db, 'by_%s')\n  check.valid == true\n  check.checkedRecords == $ROWS\n  check.missingEntries == 0\n  check.orphanEntries == 0\n" "$field" >> "$checks"
    index_i=$((index_i + 1))
  done
  cat >> "$payloads" <<'PAYLOADS'
  insert_json = str.concat(insert_json, '}')
  update_json = str.concat(update_json, '}')
PAYLOADS
  cat > "$src" <<FL
use native dblm
use native math
use native list
#main
$(cat "$payloads")
  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=db_open|status=started')
  phase_t0 = clock.now_us()
  db = dblm.open('cache-bench.lmdb', {mapSize: $MAP_SIZE, indexCache: $mode})
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=db_open|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=fixture_insert|status=started')
  phase_t0 = clock.now_us()
  tx = dblm.begin(db, 'write')
  for($ROWS, i, '#insert')
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=fixture_insert|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=fixture_commit|status=started')
  phase_t0 = clock.now_us()
  dblm.commit(tx)
  dblm.count(db) == $ROWS
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=fixture_commit|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=index_define|status=started')
  phase_t0 = clock.now_us()
$(cat "$defs")
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=index_define|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=index_build|status=started')
  phase_t0 = clock.now_us()
$(cat "$builds")
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=index_build|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=pre_update_index_check|status=started')
  phase_t0 = clock.now_us()
$(cat "$checks")
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=pre_update_index_check|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=updates|status=started')
  t0 = clock.now_us()
  for($UPDATES, i, '#update')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE|mode=$mode|rows=$ROWS|updates=$UPDATES|elapsed_us=', n))
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=updates|status=finished|elapsed_us=', n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=lookup_ready|status=started')
  phase_t0 = clock.now_us()
  ready_keys = dblm.indexLookup(db, 'by_state', 'ready')
  list.len(ready_keys) == $READY_ROWS
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=lookup_ready|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=lookup_updated|status=started')
  phase_t0 = clock.now_us()
  updated_keys = dblm.indexLookup(db, 'by_state', 'updated')
  list.len(updated_keys) == $UPDATES
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=lookup_updated|status=finished|elapsed_us=', phase_n))

  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=post_update_index_check|status=started')
  phase_t0 = clock.now_us()
$(cat "$checks")
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=post_update_index_check|status=finished|elapsed_us=', phase_n))

  ready_n = str.from_num($READY_ROWS, 0)
  updated_n = str.from_num($UPDATES, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-VERIFY|mode=$mode|ready=', ready_n, '|updated=', updated_n, '|index_valid=1|missing=0|orphan=0'))
  io.outln('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=db_close|status=started')
  phase_t0 = clock.now_us()
  dblm.close(db)
  phase_t1 = clock.now_us()
  phase_elapsed = math.calc('phase_t1 - phase_t0')
  phase_n = str.from_num(phase_elapsed, 0)
  io.outln(str.concat('DBLM-INDEX-CACHE-PHASE|mode=$mode|name=db_close|status=finished|elapsed_us=', phase_n))
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(tx, key, insert_json)
  next
#update
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, update_json)
  next
FL
}

# Compile both variants once. Only the literal per-handle option differs.
echo "DBLM-INDEX-CACHE-PHASE|name=compile|status=started"
for mode in 0 1; do
  echo "DBLM-INDEX-CACHE-PHASE|name=compile|mode=$mode|status=started"
  make_source "$mode" "$TMP/cache-$mode.fl"
  "$ROOT/bin/flc" -o "$TMP/cache-$mode.fb" "$TMP/cache-$mode.fl"
  echo "DBLM-INDEX-CACHE-PHASE|name=compile|mode=$mode|status=finished"
done
echo "DBLM-INDEX-CACHE-PHASE|name=compile|status=finished"

run_one() {
  mode=$1
  label=$2
  work="$TMP/run-${mode}-${label}"
  mkdir -p "$work"
  echo "DBLM-INDEX-CACHE-PHASE|name=run|mode=$mode|sample=$label|status=started|heartbeat_secs=$HEARTBEAT_SECS"
  (
    cd "$work"
    FLAT_NATIVE_PATH="$ROOT/bin" "$ROOT/bin/flvm" "$TMP/cache-$mode.fb"
  ) 2> "$work/err" | tee "$work/out" &
  runner_pid=$!
  elapsed_wait=0
  while kill -0 "$runner_pid" 2>/dev/null; do
    sleep "$HEARTBEAT_SECS"
    if kill -0 "$runner_pid" 2>/dev/null; then
      elapsed_wait=$((elapsed_wait + HEARTBEAT_SECS))
      echo "DBLM-INDEX-CACHE-HEARTBEAT|mode=$mode|sample=$label|elapsed_wait_secs=$elapsed_wait|status=running"
    fi
  done
  if wait "$runner_pid"; then
    run_status=0
  else
    run_status=$?
  fi
  echo "DBLM-INDEX-CACHE-PHASE|name=run|mode=$mode|sample=$label|status=finished|exit=$run_status"
  if [ "$run_status" -ne 0 ]; then
    cat "$work/out"
    cat "$work/err" >&2
    exit "$run_status"
  fi
  # out already streamed via tee; keep the file for parsing below
  if [ -s "$work/err" ]; then
    if [ "${FLAT_DBLM_PERF_DIAG:-0}" = "1" ]; then
      if grep -v '^DBLM-PERF-DIAG|' "$work/err" >/dev/null; then cat "$work/err" >&2; exit 1; fi
      cat "$work/err"
      grep '^DBLM-PERF-DIAG|' "$work/err" >/dev/null || { echo "missing DBLM diagnostics for mode=$mode sample=$label" >&2; exit 1; }
    else
      cat "$work/err" >&2
      exit 1
    fi
  fi
  elapsed=$(sed -n 's/^DBLM-INDEX-CACHE|.*|elapsed_us=//p' "$work/out" | tail -n 1)
  verify=$(grep '^DBLM-INDEX-CACHE-VERIFY|' "$work/out" || true)
  case "$elapsed" in ''|*[!0-9]*) echo "missing/invalid elapsed time for indexCache=$mode" >&2; exit 1;; esac
  expected="DBLM-INDEX-CACHE-VERIFY|mode=$mode|ready=$((ROWS-UPDATES))|updated=$UPDATES|index_valid=1|missing=0|orphan=0"
  [ "$verify" = "$expected" ] || {
    echo "verification mismatch for indexCache=$mode" >&2
    echo "expected: $expected" >&2
    echo "actual:   $verify" >&2
    exit 1
  }
  case "$label" in
    warmup-*)
      echo "DBLM-INDEX-CACHE-SAMPLE|mode=$mode|sample=$label|elapsed_us=$elapsed|included=0"
      ;;
    *)
      printf '%s\n' "$elapsed" >> "$TMP/samples-$mode"
      echo "DBLM-INDEX-CACHE-SAMPLE|mode=$mode|sample=$label|elapsed_us=$elapsed|included=1"
      ;;
  esac
}

: > "$TMP/samples-0"
: > "$TMP/samples-1"
echo "DBLM-INDEX-CACHE-CONFIG|rows=$ROWS|updates=$UPDATES|indexes=$INDEXES|rounds=$ROUNDS|warmups=$WARMUPS|map_size=$MAP_SIZE|heartbeat_secs=$HEARTBEAT_SECS|durability=lmdb-default|update_mode=individual-autocommit"
# Warm each mode once (or requested count), not included in the statistics.
i=1
while [ "$i" -le "$WARMUPS" ]; do
  run_one 0 "warmup-$i"
  run_one 1 "warmup-$i"
  i=$((i + 1))
done

# Alternate execution order to reduce systematic first/second-mode bias.
i=1
while [ "$i" -le "$ROUNDS" ]; do
  if [ $((i % 2)) -eq 1 ]; then
    run_one 0 "$i"
    run_one 1 "$i"
  else
    run_one 1 "$i"
    run_one 0 "$i"
  fi
  i=$((i + 1))
done

summarize() {
  mode=$1
  sorted="$TMP/sorted-$mode"
  sort -n "$TMP/samples-$mode" > "$sorted"
  count=$(wc -l < "$sorted" | tr -d ' ')
  median=$(awk -v n="$count" 'NR==int((n+1)/2) {a=$1} NR==int(n/2)+1 {b=$1} END {if (n%2) print a; else printf "%.0f\n", (a+b)/2}' "$sorted")
  p95=$(awk -v n="$count" 'NR==int((95*n+99)/100) {print $1; found=1} END {if (!found) exit 1}' "$sorted")
  min=$(head -n 1 "$sorted")
  max=$(tail -n 1 "$sorted")
  echo "DBLM-INDEX-CACHE-SUMMARY|mode=$mode|samples=$count|median_us=$median|p95_us=$p95|min_us=$min|max_us=$max"
}
summarize 0
summarize 1
echo "DBLM-INDEX-CACHE-DONE|correctness=PASS|timing_thresholds=none"
