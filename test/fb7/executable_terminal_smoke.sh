#!/bin/sh
set -eu

FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-terminal-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat > "$TMP/ok.fl" <<'FL'
#main
  OK
FL
cat > "$TMP/fail.fl" <<'FL'
#main
  FAIL
FL
cat > "$TMP/return.fl" <<'FL'
#main
  RETURN
FL

FLAT_FB_VERSION=7 "$FLC" -o "$TMP/ok.fb" "$TMP/ok.fl"
"$FLVM" "$TMP/ok.fb"

FLAT_FB_VERSION=7 "$FLC" -o "$TMP/fail.fb" "$TMP/fail.fl"
set +e
"$FLVM" "$TMP/fail.fb"
rc=$?
set -e
[ "$rc" -eq 2 ] || {
    echo "FAIL: FB7 FAIL returned $rc (expected 2)" >&2
    exit 1
}

# FB6 remains the compatibility reference for the same two programs.
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/fb6-ok.fb" "$TMP/ok.fl"
"$FLVM" "$TMP/fb6-ok.fb"
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/fb6-fail.fb" "$TMP/fail.fl"
set +e
"$FLVM" "$TMP/fb6-fail.fb"
rc=$?
set -e
[ "$rc" -eq 2 ] || {
    echo "FAIL: FB6 FAIL returned $rc (expected 2)" >&2
    exit 1
}

# RETURN is deliberately outside the v13 executable subset.
if FLAT_FB_VERSION=7 "$FLC" -o "$TMP/return.fb" "$TMP/return.fl" 2>/dev/null; then
    echo "FAIL: FB7-v13 unexpectedly accepted RETURN" >&2
    exit 1
fi
[ ! -e "$TMP/return.fb" ] || {
    echo "FAIL: rejected FB7 RETURN left an output file" >&2
    exit 1
}

echo "OK: FB7-v13 terminal execution (OK/FAIL); RETURN deferred; FB6 parity"
