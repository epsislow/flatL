#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-block-call-$$
mkdir -p "$TMP/lib"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat > "$TMP/direct.fl" <<'FL'
#main
  call #outer
  OK
#outer
  call #worker
  return
#worker
  io.outln('worker')
  return
  io.outln('unreachable-worker')
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/direct-v7.fb" "$TMP/direct.fl"
[ "$("$FLVM" "$TMP/direct-v7.fb")" = "worker" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/direct-v6.fb" "$TMP/direct.fl"
[ "$("$FLVM" "$TMP/direct-v6.fb")" = "worker" ]

# RETURN from #main uses the existing VM completion behavior.
cat > "$TMP/main-return.fl" <<'FL'
#main
  io.outln('main-return')
  return
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/main-return-v7.fb" "$TMP/main-return.fl"
[ "$("$FLVM" "$TMP/main-return-v7.fb")" = "main-return" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/main-return-v6.fb" "$TMP/main-return.fl"
[ "$("$FLVM" "$TMP/main-return-v6.fb")" = "main-return" ]

# Imported ordinary block: its native alias declaration must remain attached
# to the imported source unit after canonical #main-first block ordering.
cat > "$TMP/lib/trig.fl" <<'FL'
use native math with trig
#trig_helper
  trig.sqrt(81) -> root
  io.outln(root)
  return
FL
cat > "$TMP/imported.fl" <<'FL'
use "lib/trig.fl" as #H_
#main
  call #H_trig_helper
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/imported-v7.fb" "$TMP/imported.fl"
[ "$("$FLVM" "$TMP/imported-v7.fb")" = "9" ]
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/imported-v6.fb" "$TMP/imported.fl"
[ "$("$FLVM" "$TMP/imported-v6.fb")" = "9" ]

# io.docs must see ordinary imported block labels in BLBL.
cat > "$TMP/docs-import.fl" <<'FL'
use "lib/helper.fl" as #H_
#main
  io.docs('#H')
  OK
FL
cat > "$TMP/lib/helper.fl" <<'FL'
#greet
  return
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/docs-import-v7.fb" "$TMP/docs-import.fl"
"$FLVM" "$TMP/docs-import-v7.fb" > "$TMP/docs-import.out"
grep -q '#H_greet' "$TMP/docs-import.out"

# #or blocks can end with RETURN; docs enumeration sees them as ordinary labels.
cat > "$TMP/docs-or.fl" <<'FL'
#main
  io.docs('#or')
  OK
#or.#main.1
  return
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/docs-or-v7.fb" "$TMP/docs-or.fl"
"$FLVM" "$TMP/docs-or-v7.fb" > "$TMP/docs-or.out"
grep -q '#or.#main.1' "$TMP/docs-or.out"

# The existing io.docs block cap remains the VM's implementation, not a new FB7 rule.
{
  echo '#main'
  echo "  io.docs('#')"
  echo '  OK'
  i=0
  while [ "$i" -lt 30 ]; do
    printf '#b%02d\n  return\n' "$i"
    i=$((i + 1))
  done
} > "$TMP/docs-many.fl"
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/docs-many-v7.fb" "$TMP/docs-many.fl"
"$FLVM" "$TMP/docs-many-v7.fb" > "$TMP/docs-many.out"
grep -q '(31 blocks)' "$TMP/docs-many.out"

echo 'OK: FB7 CALL/RETURN ordinary and imported blocks; FNUN scope; io.docs parity'
