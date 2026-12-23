#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-native-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat > "$TMP/alias.fl" <<'FL'
use native math with m
#main
  root = m.sqrt(81)
  root == 9
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/alias-v7.fb" "$TMP/alias.fl"
"$FLVM" "$TMP/alias-v7.fb"
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/alias-v6.fb" "$TMP/alias.fl"
"$FLVM" "$TMP/alias-v6.fb"

cat > "$TMP/canonical.fl" <<'FL'
use native math
#main
  root = math.sqrt(144)
  root == 12
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/canonical-v7.fb" "$TMP/canonical.fl"
"$FLVM" "$TMP/canonical-v7.fb"
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/canonical-v6.fb" "$TMP/canonical.fl"
"$FLVM" "$TMP/canonical-v6.fb"

echo "OK: FB7 FNUN/FNAT native ASSIGN RHS alias and canonical module parity"
