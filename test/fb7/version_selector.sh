#!/bin/sh
set -eu

FLC=${1:-./bin/flc}
TMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/flat-fb-version.XXXXXX")
trap 'rm -rf "$TMP_DIR"' EXIT HUP INT TERM
SRC=examples/hello.fl

# Unset selects FB6, preserving the existing legacy compiler output.
unset FLAT_FB_VERSION
"$FLC" -o "$TMP_DIR/default.fb" "$SRC"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/default.fb" | tr -d ' \n')" = "14" ]

# Explicit FB6 must be identical in format selection to the default path.
FLAT_FB_VERSION=6 "$FLC" -o "$TMP_DIR/fb6.fb" "$SRC"
[ "$(od -An -tu1 -j5 -N1 "$TMP_DIR/fb6.fb" | tr -d ' \n')" = "14" ]
cmp -s "$TMP_DIR/default.fb" "$TMP_DIR/fb6.fb"

# FB7 is deliberately rejected until the FlatL-to-CODE translation is wired.
if FLAT_FB_VERSION=7 "$FLC" -o "$TMP_DIR/fb7.fb" "$SRC" >"$TMP_DIR/fb7.out" 2>&1; then
    echo "FLAT_FB_VERSION=7 unexpectedly succeeded" >&2
    exit 1
fi
grep -q "FB7 code generation is not integrated yet" "$TMP_DIR/fb7.out"
[ ! -e "$TMP_DIR/fb7.fb" ]

# Invalid values fail explicitly rather than silently falling back to FB6.
if FLAT_FB_VERSION=8 "$FLC" -o "$TMP_DIR/invalid.fb" "$SRC" >"$TMP_DIR/invalid.out" 2>&1; then
    echo "invalid FLAT_FB_VERSION unexpectedly succeeded" >&2
    exit 1
fi
grep -q "invalid FLAT_FB_VERSION='8'" "$TMP_DIR/invalid.out"
[ ! -e "$TMP_DIR/invalid.fb" ]

echo "OK"
