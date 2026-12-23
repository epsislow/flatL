#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-foreach-free-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

run_parity() {
    name=$1
    source=$2
    expected_rc=$3
    expected_stdout=$4
    expected_stderr=$5
    printf '%s\n' "$source" > "$TMP/$name.fl"
    FLAT_FB_VERSION=7 "$FLC" -o "$TMP/$name-v7.fb" "$TMP/$name.fl"
    FLAT_FB_VERSION=6 "$FLC" -o "$TMP/$name-v6.fb" "$TMP/$name.fl"
    set +e
    "$FLVM" "$TMP/$name-v7.fb" >"$TMP/$name-v7.out" 2>"$TMP/$name-v7.err"
    rc7=$?
    "$FLVM" "$TMP/$name-v6.fb" >"$TMP/$name-v6.out" 2>"$TMP/$name-v6.err"
    rc6=$?
    set -e
    [ "$rc7" -eq "$expected_rc" ]
    [ "$rc6" -eq "$expected_rc" ]
    printf '%s' "$expected_stdout" > "$TMP/$name.expected.out"
    cmp -s "$TMP/$name.expected.out" "$TMP/$name-v7.out"
    cmp -s "$TMP/$name-v6.out" "$TMP/$name-v7.out"
    if [ -n "$expected_stderr" ]; then
        grep -Fq "$expected_stderr" "$TMP/$name-v7.err"
        grep -Fq "$expected_stderr" "$TMP/$name-v6.err"
    else
        [ ! -s "$TMP/$name-v7.err" ]
        [ ! -s "$TMP/$name-v6.err" ]
    fi
}

run_parity foreach-variable "#main
  xs = ['a', 'b']
  foreach(xs, k, '#loop')
  OK
#loop
  io.outln(k)
  next" 0 "a
b
" ""

run_parity foreach-json "#main
  xs = json.parse_list('a,b')
  foreach(xs, k, '#loop')
  OK
#loop
  io.outln(k)
  next" 0 "a
b
" ""

run_parity foreach-object-path "use native obj with O

#main
  o = { tags: ['x', 'y'] }
  foreach(o.tags, t, '#each')
  io.outln('done')
  OK

#each
  io.outln(t)
  next" 0 "x
y
done
" ""

run_parity foreach-literal "use native math with M

#main
  M.calc('0') -> sum
  foreach([1, 2, 3], x, '#loop')
  io.outln(sum)
  OK

#loop
  io.outln(x)
  M.calc('sum + x') -> sum
  next" 0 "1
2
3
6
" ""

run_parity free-active-io-context "#main
  buf = mem.ref_empty()
  io.ctxout(buf)
  free(buf)
  io.out('after free')
  OK" 1 "" "unhandled PANIC: io.ctx_stale"

echo 'OK: FB7 FOREACH/NEXT (variable, JSON, object path, literal) + FREE; FB6 parity'
