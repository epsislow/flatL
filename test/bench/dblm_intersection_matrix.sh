#!/bin/sh
# DBLM intersection cost-model matrix: 2/4/8 indexes and short/long keys.
# Usage: FLAT_DBLM_MATRIX_ROWS=2048 sh test/bench/dblm_intersection_matrix.sh REPO_ROOT
set -eu
ROOT="${1:?repo root}"
ROWS="${FLAT_DBLM_MATRIX_ROWS:-2048}"
case "$ROWS" in ''|*[!0-9]*) echo "invalid FLAT_DBLM_MATRIX_ROWS: $ROWS" >&2; exit 2;; esac
[ "$ROWS" -ge 1024 ] || { echo 'FLAT_DBLM_MATRIX_ROWS must be >= 1024 to exercise sparse membership' >&2; exit 2; }
[ -f "$ROOT/bin/libflat_math.so" ] || make -C "$ROOT" bin/libflat_math.so
TMP="${TMPDIR:-/tmp}/flatl_dblm_matrix_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
HALF=$((ROWS / 2))
PAD=$(printf '%080d' 0 | tr '0' x)

run_width() {
    max_indexes=$1
    name=$2
    rows=$3
    half=$((rows / 2))
    src="$TMP/${name}.fl"
    fb="$TMP/${name}.fb"
    db="${name}.lmdb"
    {
        echo 'use native dblm'
        echo 'use native math'
        echo '#main'
        printf "  db = dblm.open('%s')\n  jump #load_000\n" "$db"
        i=0
        while [ "$i" -lt "$rows" ]; do
            if [ $((i % 50)) -eq 0 ]; then printf '#load_%03d\n' "$((i / 50))"; fi
            cut=$((half / 5))
            if [ "$i" -lt "$half" ]; then p0=hit; else p0=miss; fi
            if [ "$i" -lt "$cut" ] || { [ "$i" -ge "$half" ] && [ "$i" -lt $((half + cut)) ]; }; then p1=hit; else p1=miss; fi
            if [ "$i" -lt 3 ] || { [ "$i" -ge "$cut" ] && [ "$i" -lt "$half" ]; } || [ "$i" -ge $((half + cut)) ]; then p2=hit; else p2=miss; fi
            p3=hit; p4=hit; p5=hit; p6=hit; p7=hit
            if [ "$name" = long ]; then key=$(printf 'key-%s-%05d' "$PAD" "$i"); else key=$(printf 'k%05d' "$i"); fi
            printf "  dblm.set(db, '%s', '{\"p0\":\"%s\",\"p1\":\"%s\",\"p2\":\"%s\",\"p3\":\"%s\",\"p4\":\"%s\",\"p5\":\"%s\",\"p6\":\"%s\",\"p7\":\"%s\"}')\n" \
                "$key" "$p0" "$p1" "$p2" "$p3" "$p4" "$p5" "$p6" "$p7"
            i=$((i + 1))
            if [ $((i % 50)) -eq 0 ] || [ "$i" -eq "$rows" ]; then
                if [ "$i" -lt "$rows" ]; then printf '  jump #load_%03d\n' "$((i / 50))"; else echo '  jump #indexes'; fi
            fi
        done
        echo '#indexes'
        j=0
        while [ "$j" -lt "$max_indexes" ]; do
            printf "  dblm.indexDefine(db, 'by_p%d', 'p%d')\n  dblm.indexBuild(db, 'by_p%d')\n" "$j" "$j" "$j"
            j=$((j + 1))
        done
        for width in 2 4 8; do
            [ "$width" -le "$max_indexes" ] || continue
            query=''
            j=0
            while [ "$j" -lt "$width" ]; do
                [ -z "$query" ] || query="$query and "
                query="${query}\$.p${j} = \"hit\""
                j=$((j + 1))
            done
            cat <<FL
  started = clock.now_us()
  for(5, i, '#bench_${width}')
  finished = clock.now_us()
  elapsed = math.calc('finished - started')
  io.outln('$name indexes=$width')
  io.outln(dblm.count(db, '*', '$query'))
  io.outln(elapsed)
FL
        done
        echo '  dblm.close(db)'
        echo '  OK'
        for width in 2 4 8; do
            [ "$width" -le "$max_indexes" ] || continue
            query=''
            j=0
            while [ "$j" -lt "$width" ]; do
                [ -z "$query" ] || query="$query and "
                query="${query}\$.p${j} = \"hit\""
                j=$((j + 1))
            done
            cat <<FL
#bench_${width}
  dblm.count(db, '*', '$query')
  next
FL
        done
    } > "$src"
    "$ROOT/bin/flc" -o "$fb" "$src"
    (cd "$TMP" && "$ROOT/bin/flvm" "$fb")
}

run_width 8 short "$ROWS"
run_width 4 long 1024
