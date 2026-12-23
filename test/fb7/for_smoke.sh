#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-for-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

run_parity() {
    name=$1 source=$2 expected_rc=$3 expected_stdout=$4 expected_stderr=$5
    printf '%s\n' "$source" > "$TMP/$name.fl"
    FLAT_FB_VERSION=7 "$FLC" -o "$TMP/$name-v7.fb" "$TMP/$name.fl"
    FLAT_FB_VERSION=6 "$FLC" -o "$TMP/$name-v6.fb" "$TMP/$name.fl"
    set +e
    "$FLVM" "$TMP/$name-v7.fb" >"$TMP/$name-v7.out" 2>"$TMP/$name-v7.err"; rc7=$?
    "$FLVM" "$TMP/$name-v6.fb" >"$TMP/$name-v6.out" 2>"$TMP/$name-v6.err"; rc6=$?
    set -e
    [ "$rc7" -eq "$expected_rc" ] && [ "$rc6" -eq "$expected_rc" ]
    printf '%s' "$expected_stdout" > "$TMP/$name.expected.out"
    cmp -s "$TMP/$name.expected.out" "$TMP/$name-v7.out"
    cmp -s "$TMP/$name-v6.out" "$TMP/$name-v7.out"
    if [ -n "$expected_stderr" ]; then
        grep -Fq "$expected_stderr" "$TMP/$name-v7.err"
        grep -Fq "$expected_stderr" "$TMP/$name-v6.err"
    else
        [ ! -s "$TMP/$name-v7.err" ] && [ ! -s "$TMP/$name-v6.err" ]
    fi
}

run_parity for-basic "#main
  for(3, i, '#loop')
  io.outln('done')
  OK
#loop
  io.outln(i)
  next" 0 "0
1
2
done
" ""

run_parity for-variable-limit "#main
  n = 2
  for(n, i, '#loop')
  OK
#loop
  io.outln(i)
  next" 0 "0
1
" ""

run_parity for-zero "#main
  for(0, i, '#loop')
  io.outln('after')
  OK
#loop
  io.outln(i)
  next" 0 "after
" ""

echo 'OK: FB7 FOR (literal limit, variable limit, zero iterations) + FB6 parity'
