#!/bin/sh
# Stage1034: compare ordinary DBLM set/get for JSON text (0) and FLJ1 (1).
# Writes are individual autocommit operations with default LMDB durability.
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
ROWS=${FLAT_DBLM_JSON_SET_GET_ROWS:-2000}
UPDATES=${FLAT_DBLM_JSON_SET_GET_UPDATES:-$ROWS}
ROUNDS=${FLAT_DBLM_JSON_SET_GET_ROUNDS:-3}
WARMUPS=${FLAT_DBLM_JSON_SET_GET_WARMUPS:-1}
MAP_SIZE=${FLAT_DBLM_JSON_SET_GET_MAP_SIZE:-268435456}
HEARTBEAT_SECS=${FLAT_DBLM_JSON_SET_GET_HEARTBEAT_SECS:-30}
BASE_TMP=${TMPDIR:-${TMP:-.}}
BASE_TMP=$(cd "$BASE_TMP" && pwd)
TMP="$BASE_TMP/flatl_dblm_json_set_get_$$"
for pair in "ROWS:$ROWS" "UPDATES:$UPDATES" "ROUNDS:$ROUNDS" "WARMUPS:$WARMUPS" "MAP_SIZE:$MAP_SIZE" "HEARTBEAT_SECS:$HEARTBEAT_SECS"; do
  name=${pair%%:*}; value=${pair#*:}
  case "$value" in ''|*[!0-9]*) echo "invalid $name: $value" >&2; exit 2;; esac
done
[ "$ROWS" -ge 100 ] || { echo 'ROWS must be >= 100' >&2; exit 2; }
[ "$UPDATES" -ge 1 ] && [ "$UPDATES" -le "$ROWS" ] || { echo 'UPDATES must be in [1, ROWS]' >&2; exit 2; }
[ "$ROUNDS" -ge 3 ] || { echo 'ROUNDS must be >= 3' >&2; exit 2; }
[ "$MAP_SIZE" -ge 67108864 ] || { echo 'MAP_SIZE must be >= 64 MiB' >&2; exit 2; }
[ "$HEARTBEAT_SECS" -ge 1 ] || { echo 'HEARTBEAT_SECS must be >= 1' >&2; exit 2; }
[ -x "$ROOT/bin/flc" ] && [ -x "$ROOT/bin/flvm" ] || { echo 'build bin/flc and bin/flvm first' >&2; exit 1; }
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

make_source() {
  format=$1
  src="$TMP/set-get-$format.fl"
  fb="$TMP/set-get-$format.fb"
  cat > "$src" <<FL
use native dblm
use native math
#main
  db = dblm.open('set-get-bench.lmdb', {jsonFormat: $format, mapSize: $MAP_SIZE})
  insert_json = '{"kind":"record","payload":"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789","state":"ready"}'
  update_json = '{"kind":"record","payload":"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789","state":"updated"}'
  t0 = clock.now_us()
  for($ROWS, i, '#insert')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-SET-GET-SAMPLE|format=$format|op=insert|rows=$ROWS|elapsed_us=', n))
  dblm.count(db) == $ROWS

  t0 = clock.now_us()
  for($UPDATES, i, '#update')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-SET-GET-SAMPLE|format=$format|op=update|rows=$UPDATES|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#get_seq')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-SET-GET-SAMPLE|format=$format|op=get_seq|rows=$ROWS|elapsed_us=', n))

  t0 = clock.now_us()
  for($ROWS, i, '#get_reverse')
  t1 = clock.now_us()
  elapsed = math.calc('t1 - t0')
  n = str.from_num(elapsed, 0)
  io.outln(str.concat('DBLM-JSON-SET-GET-SAMPLE|format=$format|op=get_reverse|rows=$ROWS|elapsed_us=', n))

  stats = dblm.storageStats(db)
  map_n = str.from_num(stats.mapSize, 0)
  used_n = str.from_num(stats.usedBytes, 0)
  data_n = str.from_num(stats.dataFileBytes, 0)
  io.outln(str.concat('DBLM-JSON-SET-GET-STORAGE|format=$format|map_size=', map_n, '|used_bytes=', used_n, '|data_file_bytes=', data_n))
  dblm.close(db)
  io.outln('DBLM-JSON-SET-GET-VERIFY|format=$format|inserted=$ROWS|updated=$UPDATES|reads=$((ROWS * 2))|status=PASS')
  OK
#insert
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, insert_json)
  next
#update
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.set(db, key, update_json)
  next
#get_seq
  idx = str.from_num(i, 0)
  key = str.concat('record/', idx)
  dblm.get(db, key) == update_json
  next
#get_reverse
  reverse_i = math.calc('$ROWS - 1 - i')
  idx = str.from_num(reverse_i, 0)
  key = str.concat('record/', idx)
  dblm.get(db, key) == update_json
  next
FL
  "$ROOT/bin/flc" -o "$fb" "$src"
}

run_one() {
  format=$1; label=$2
  work="$TMP/run-$format-$label"
  mkdir -p "$work"
  echo "DBLM-JSON-SET-GET-PHASE|format=$format|sample=$label|status=started|heartbeat_secs=$HEARTBEAT_SECS"
  (cd "$work" && FLAT_NATIVE_PATH="$ROOT/bin" "$ROOT/bin/flvm" "$TMP/set-get-$format.fb") > "$work/out" 2> "$work/err" &
  pid=$!
  waited=0
  while kill -0 "$pid" 2>/dev/null; do
    if [ -r "/proc/$pid/stat" ]; then
      state=$(sed 's/.*) //' "/proc/$pid/stat" | cut -d' ' -f1)
      case "$state" in Z|X) break ;; esac
    fi
    sleep "$HEARTBEAT_SECS"
    if kill -0 "$pid" 2>/dev/null; then
      waited=$((waited + HEARTBEAT_SECS))
      echo "DBLM-JSON-SET-GET-HEARTBEAT|format=$format|sample=$label|elapsed_wait_secs=$waited"
    fi
  done
  if wait "$pid"; then :; else status=$?; cat "$work/out"; cat "$work/err" >&2; return "$status"; fi
  cat "$work/out"
  if [ -s "$work/err" ]; then
    grep '^DBLM-GET-PROFILE|' "$work/err" >> "$TMP/profile-raw" || :
    grep -v '^DBLM-GET-PROFILE|' "$work/err" > "$work/err-clean" || :
    if [ -s "$work/err-clean" ]; then cat "$work/err-clean" >&2; return 1; fi
  fi
  grep -q "^DBLM-JSON-SET-GET-VERIFY|format=$format|inserted=$ROWS|updated=$UPDATES|reads=$((ROWS * 2))|status=PASS$" "$work/out" || { echo "verification failed format=$format sample=$label" >&2; return 1; }
  for op in insert update get_seq get_reverse; do
    elapsed=$(sed -n "s/^DBLM-JSON-SET-GET-SAMPLE|format=$format|op=$op|.*|elapsed_us=//p" "$work/out" | tail -n 1)
    case "$elapsed" in ''|*[!0-9]*) echo "missing/invalid $op timing format=$format sample=$label" >&2; return 1;; esac
    case "$label" in
      warmup-*) echo "DBLM-JSON-SET-GET-SAMPLE-RESULT|format=$format|op=$op|sample=$label|elapsed_us=$elapsed|included=0" ;;
      *) printf '%s\n' "$elapsed" >> "$TMP/samples-$format-$op"; echo "DBLM-JSON-SET-GET-SAMPLE-RESULT|format=$format|op=$op|sample=$label|elapsed_us=$elapsed|included=1" ;;
    esac
  done
  echo "DBLM-JSON-SET-GET-PHASE|format=$format|sample=$label|status=finished"
}

echo "DBLM-JSON-SET-GET-CONFIG|rows=$ROWS|updates=$UPDATES|rounds=$ROUNDS|warmups=$WARMUPS|map_size=$MAP_SIZE|durability=lmdb-default|write_mode=individual-autocommit|indexes=none"
for format in 0 1; do make_source "$format"; done
for format in 0 1; do
  for op in insert update get_seq get_reverse; do : > "$TMP/samples-$format-$op"; done
done
# Warm-up both formats separately; measured rounds alternate execution order.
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
  echo "DBLM-JSON-SET-GET-SUMMARY|format=$format|op=$op|samples=$count|median_us=$median|p95_us=$p95|min_us=$min|max_us=$max"
}
for format in 0 1; do for op in insert update get_seq get_reverse; do summarize "$format" "$op"; done; done
if [ -s "$TMP/profile-raw" ]; then
  awk -F'[|=]' '
    /^DBLM-GET-PROFILE\|/ {
      layer=$3; format="unknown"
      for (i=4; i<=NF; i+=2) if ($i == "format") format=$(i+1)
      for (i=4; i<=NF; i+=2) {
        key=$i; value=$(i+1)
        if (key ~ /_ns$/ && value ~ /^[0-9]+$/) {
          id=layer "|format=" format "|" key
          count[id]++; sum[id]+=value
          if (!(id in min) || value<min[id]) min[id]=value
          if (!(id in max) || value>max[id]) max[id]=value
        }
      }
    }
    END {
      for (id in count)
        printf "DBLM-GET-PROFILE-SUMMARY|%s|samples=%d|total_us=%.3f|avg_us=%.3f|min_ns=%.0f|max_ns=%.0f\n", id, count[id], sum[id]/1000.0, sum[id]/count[id]/1000.0, min[id], max[id]
    }
  ' "$TMP/profile-raw" | sort
fi
echo 'DBLM-JSON-SET-GET-DONE|correctness=PASS|timing_thresholds=none'
