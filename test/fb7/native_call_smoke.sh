#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-native-call-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat > "$TMP/direct.fl" <<'FL'
use native math with m
#main
  m.sqrt(16)
  m.sqrt(81) -> root
  io.outln(root)
  root == 9
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/direct-v7.fb" "$TMP/direct.fl"
[ "$("$FLVM" "$TMP/direct-v7.fb")" = "9" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/direct-v6.fb" "$TMP/direct.fl"
[ "$("$FLVM" "$TMP/direct-v6.fb")" = "9" ]

cat > "$TMP/canonical.fl" <<'FL'
use native math
#main
  math.sqrt(49) -> root
  io.outln(root)
  root == 7
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/canonical-v7.fb" "$TMP/canonical.fl"
[ "$("$FLVM" "$TMP/canonical-v7.fb")" = "7" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/canonical-v6.fb" "$TMP/canonical.fl"
[ "$("$FLVM" "$TMP/canonical-v6.fb")" = "7" ]

cat > "$TMP/dense.fl" <<'FL'
use native math with m
@fb:pool
  '1 + 2'
@fb:natives
  m.calc
  io.outln
@fb:slots
  result
#main
  &na n0 p0 -> s0
  &na n1 s0
  &ok
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/dense-v7.fb" "$TMP/dense.fl"
[ "$("$FLVM" "$TMP/dense-v7.fb")" = "3" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/dense-v6.fb" "$TMP/dense.fl"
[ "$("$FLVM" "$TMP/dense-v6.fb")" = "3" ]

cat > "$TMP/native-handler.fl" <<'FL'
use native math with m
#main
  ~ m.sqrt('bad') #.native_failed
  io.outln('not handled')
  OK
#or.#main.native_failed
  io.outln('handled')
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/native-handler-v7.fb" "$TMP/native-handler.fl"
[ "$("$FLVM" "$TMP/native-handler-v7.fb")" = "handled" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/native-handler-v6.fb" "$TMP/native-handler.fl"
[ "$("$FLVM" "$TMP/native-handler-v6.fb")" = "handled" ]

echo "OK: FB7 NATV/FNUN native CALL and fbdense &na parity (alias, canonical, bind, #or handler)"
