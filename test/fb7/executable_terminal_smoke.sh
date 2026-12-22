#!/bin/sh
set -eu

FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-exec-$$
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
cat > "$TMP/guard-true.fl" <<'FL'
#main
  3 == 3
  OK
FL
cat > "$TMP/guard-false.fl" <<'FL'
#main
  3 == 4
  OK
FL
cat > "$TMP/guard-handler.fl" <<'FL'
#main
  3 == 4 #.failed
  OK
#or.#main.failed
  OK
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

# A single unmapped GUARD preserves sequential-true and logical-FAIL-false semantics.
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/guard-true.fb" "$TMP/guard-true.fl"
"$FLVM" "$TMP/guard-true.fb"
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/guard-false.fb" "$TMP/guard-false.fl"
set +e
"$FLVM" "$TMP/guard-false.fb"
rc=$?
set -e
[ "$rc" -eq 2 ] || {
    echo "FAIL: false FB7 GUARD returned $rc (expected 2)" >&2
    exit 1
}

# Mapped #or handlers remain outside this deliberately narrow slice.
if FLAT_FB_VERSION=7 "$FLC" -o "$TMP/guard-handler.fb" "$TMP/guard-handler.fl" 2>/dev/null; then
    echo "FAIL: FB7-v14 unexpectedly accepted a mapped GUARD handler" >&2
    exit 1
fi
[ ! -e "$TMP/guard-handler.fb" ] || {
    echo "FAIL: rejected mapped GUARD left an output file" >&2
    exit 1
}

# RETURN is deliberately outside the v14 executable subset.
if FLAT_FB_VERSION=7 "$FLC" -o "$TMP/return.fb" "$TMP/return.fl" 2>/dev/null; then
    echo "FAIL: FB7-v14 unexpectedly accepted RETURN" >&2
    exit 1
fi
[ ! -e "$TMP/return.fb" ] || {
    echo "FAIL: rejected FB7 RETURN left an output file" >&2
    exit 1
}

echo "OK: FB7-v14 GUARD + terminal execution; mapped handlers and RETURN deferred; FB6 parity"
