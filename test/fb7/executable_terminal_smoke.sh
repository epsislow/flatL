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
cat > "$TMP/assign-values.fl" <<'FL'
#main
  signed = -42
  unsigned:u16 = 64
  ratio = 3.125
  enabled = true
  disabled = false
  message = 'FlatL FB7 assignment'
  numbers = [1, 2, 3, 5, 8]
  object = { name: 'FlatL', active: true, count: 8 }
  object.name = 'FlatL FB7'
  object.count = 9
  copy = signed
  signed = 99
  const limit:u16 = 128
  matrix:f64[][] = [[1, 2], [3, 4]]
  OK
FL
cat > "$TMP/assign-invalid.fl" <<'FL'
#main
  const fixed:u16 = 7
  fixed = 8
  OK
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


# ASSIGN keeps the original VM implementation: typed scalars, booleans, strings,
# lists, objects, reassignment, const and multidimensional typed lists.
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/assign-values.fb" "$TMP/assign-values.fl"
"$FLVM" "$TMP/assign-values.fb"
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/assign-values-fb6.fb" "$TMP/assign-values.fl"
"$FLVM" "$TMP/assign-values-fb6.fb"

# Runtime const protection remains the same as FB6.
FLAT_FB_VERSION=7 "$FLC" -o "$TMP/assign-invalid.fb" "$TMP/assign-invalid.fl"
set +e
"$FLVM" "$TMP/assign-invalid.fb" >/dev/null 2>&1
fb7_rc=$?
set -e
FLAT_FB_VERSION=6 "$FLC" -o "$TMP/assign-invalid-fb6.fb" "$TMP/assign-invalid.fl"
set +e
"$FLVM" "$TMP/assign-invalid-fb6.fb" >/dev/null 2>&1
fb6_rc=$?
set -e
[ "$fb7_rc" -eq "$fb6_rc" ] && [ "$fb7_rc" -ne 0 ] || {
    echo "FAIL: FB7 ASSIGN const behavior differs from FB6 (FB7=$fb7_rc FB6=$fb6_rc)" >&2
    exit 1
}

# Mapped #or handlers remain outside this deliberately narrow slice.
if FLAT_FB_VERSION=7 "$FLC" -o "$TMP/guard-handler.fb" "$TMP/guard-handler.fl" 2>/dev/null; then
    echo "FAIL: FB7-v15 unexpectedly accepted a mapped GUARD handler" >&2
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

echo "OK: FB7-v15 ASSIGN + GUARD + terminal execution; mapped handlers and RETURN deferred; FB6 parity"
