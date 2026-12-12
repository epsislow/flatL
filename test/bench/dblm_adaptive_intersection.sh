#!/bin/sh
# Informational DBLM adaptive-intersection benchmark.
# Usage: FLAT_DBLM_BENCH_ROWS=5000 sh test/bench/dblm_adaptive_intersection.sh REPO_ROOT
set -eu
ROOT="${1:?repo root}"
ROWS="${FLAT_DBLM_BENCH_ROWS:-5000}"
case "$ROWS" in ''|*[!0-9]*) echo "invalid FLAT_DBLM_BENCH_ROWS: $ROWS" >&2; exit 2;; esac
[ "$ROWS" -ge 2000 ] || { echo 'FLAT_DBLM_BENCH_ROWS must be >= 2000' >&2; exit 2; }
FLC="$ROOT/bin/flc"
FLVM="$ROOT/bin/flvm"
if [ ! -f "$ROOT/bin/libflat_math.so" ]; then make -C "$ROOT" bin/libflat_math.so; fi
TMP="${TMPDIR:-/tmp}/flatl_dblm_adaptive_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
HALF=$((ROWS / 2))
RARE=200
[ "$RARE" -lt "$HALF" ] || RARE=$((HALF / 2))

run_scenario() {
    scenario=$1
    src="$TMP/$scenario.fl"
    fb="$TMP/$scenario.fb"
    case "$scenario" in
        uniform) query='$.group = "g0" and $.active = true and $.region = "r0"' ;;
        dense) query='$.group = "common" and $.active = true and $.region = "zone"' ;;
        skewed) query='$.group = "base" and $.active = true and $.region = "target"' ;;
    esac
    {
        echo 'use native dblm'
        echo 'use native math'
        echo '#main'
        echo "  db = dblm.open('$scenario.lmdb')"
        echo '  jump #load_000'
        block=0
        blocks=$(((ROWS + 49) / 50))
        while [ "$block" -lt "$blocks" ]; do
            printf '#load_%03d\n' "$block"
            first=$((block * 50))
            last=$((first + 50))
            [ "$last" -gt "$ROWS" ] && last=$ROWS
            i=$first
            while [ "$i" -lt "$last" ]; do
                case "$scenario" in
                    uniform)
                        if [ $((i % 4)) -eq 0 ]; then group=g0; region=r0; else group=g1; region=r1; fi
                        if [ $((i % 2)) -eq 0 ]; then active=true; else active=false; fi
                        ;;
                    dense)
                        if [ $((i % 10)) -eq 0 ]; then group=other; active=false; region=other; else group=common; active=true; region=zone; fi
                        ;;
                    skewed)
                        if [ "$i" -lt "$HALF" ]; then group=base; else group=outside; fi
                        if [ "$i" -ge "$HALF" ] || [ "$i" -lt "$RARE" ]; then active=true; region=target; else active=false; region=other; fi
                        ;;
                esac
                printf "  dblm.set(db, 'k%05d', '{\"group\":\"%s\",\"active\":%s,\"region\":\"%s\"}')\n" \
                    "$i" "$group" "$active" "$region"
                i=$((i + 1))
            done
            if [ "$last" -lt "$ROWS" ]; then printf '  jump #load_%03d\n' "$((block + 1))"; else echo '  jump #indexes'; fi
            block=$((block + 1))
        done
        cat <<FL
#indexes
  dblm.indexDefine(db, 'by_group', 'group')
  dblm.indexBuild(db, 'by_group')
  dblm.indexDefine(db, 'by_active', 'active')
  dblm.indexBuild(db, 'by_active')
  dblm.indexDefine(db, 'by_region', 'region')
  dblm.indexBuild(db, 'by_region')
  started = clock.now_us()
  for(5, i, '#bench_step')
  finished = clock.now_us()
  elapsed_us = math.calc('finished - started')
  result_count = dblm.count(db, '*', '$query')
  io.outln('$scenario')
  io.outln(result_count)
  io.outln(elapsed_us)
  dblm.close(db)
  OK
#bench_step
  dblm.count(db, '*', '$query')
  next
FL
    } > "$src"
    "$FLC" -o "$fb" "$src"
    (cd "$TMP" && "$FLVM" "$fb")
}

run_scenario uniform
run_scenario dense
run_scenario skewed
