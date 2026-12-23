#!/bin/sh
set -eu

FLC=${1:-./bin/flc}
TMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/flat-fb-version.XXXXXX")
trap 'rm -rf "$TMP_DIR"' EXIT HUP INT TERM
SRC=examples/hello.fl

# Unset selects FB7 (default compiler output).
unset FLAT_FB_VERSION
"$FLC" -o "$TMP_DIR/default.fb" "$SRC"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/default.fb" | tr -d ' \n')" = "15" ]

# Explicit FB7 matches the default path for the same source.
FLAT_FB_VERSION=7 "$FLC" -o "$TMP_DIR/fb7-explicit.fb" "$SRC"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/fb7-explicit.fb" | tr -d ' \n')" = "15" ]
cmp -s "$TMP_DIR/default.fb" "$TMP_DIR/fb7-explicit.fb"

# Legacy FB6 remains available via FLAT_FB_VERSION=6.
FLAT_FB_VERSION=6 "$FLC" -o "$TMP_DIR/fb6.fb" "$SRC"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/fb6.fb" | tr -d ' \n')" = "14" ]

# The first executable FB7 slice accepts a single terminal instruction.
cat > "$TMP_DIR/terminal.fl" <<'FL'
#main
  OK
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP_DIR/fb7.fb" "$TMP_DIR/terminal.fl"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/fb7.fb" | tr -d ' \n')" = "15" ]

# FB7 also accepts a block whose execution naturally reaches the bytecode end.
cat > "$TMP_DIR/implicit-end.fl" <<'FL'
#main
  value = 7
FL
FLAT_FB_VERSION=7 "$FLC" -o "$TMP_DIR/implicit-end.fb" "$TMP_DIR/implicit-end.fl"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/implicit-end.fb" | tr -d ' \n')" = "15" ]

# Invalid values fail explicitly rather than silently falling back to FB6.
if FLAT_FB_VERSION=8 "$FLC" -o "$TMP_DIR/invalid.fb" "$SRC" >"$TMP_DIR/invalid.out" 2>&1; then
    echo "invalid FLAT_FB_VERSION unexpectedly succeeded" >&2
    exit 1
fi
grep -q "invalid FLAT_FB_VERSION='8'" "$TMP_DIR/invalid.out"
[ ! -e "$TMP_DIR/invalid.fb" ]

echo "OK"
