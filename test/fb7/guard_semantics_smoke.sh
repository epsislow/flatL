#!/bin/sh
set -eu
FLC=${1:-./bin/flc}
FLVM=${2:-./bin/flvm}
TMP=${TMPDIR:-/tmp}/flatl-fb7-guard-semantics-$$
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

# A true GUARD skips its indented local #or handler. The common instruction
# after the handler is the only output, for both legacy FB6 and FB7.
cat > "$TMP/true-local.fl" <<'FL'
#main
  sel = 1
  sel == 1
    sel = 2
    io.outln(sel)
  io.outln(sel)
FL
for version in 6 7; do
  FLAT_FB_VERSION=$version "$FLC" -o "$TMP/true-local-v$version.fb" "$TMP/true-local.fl"
  [ "$("$FLVM" "$TMP/true-local-v$version.fb")" = "1" ] || {
    echo "FAIL: FB$version true GUARD executed its local #or handler" >&2
    exit 1
  }
done

# A false GUARD transfers into the local handler block. It does not create
# an implicit join back into the owner block.
cat > "$TMP/false-local.fl" <<'FL'
#main
  sel = 0
  sel == 1
    sel = 2
    io.outln('handler')
  io.outln(sel)
  OK
FL
for version in 6 7; do
  FLAT_FB_VERSION=$version "$FLC" -o "$TMP/false-local-v$version.fb" "$TMP/false-local.fl"
  [ "$("$FLVM" "$TMP/false-local-v$version.fb")" = "handler" ] || {
    echo "FAIL: FB$version false GUARD did not route to its local #or handler" >&2
    exit 1
  }
done

# Nested local guards express IF / ELSEIF / ELSE using the existing GUARD
# transfer semantics and RETURN to leave the isolated call block.
cat > "$TMP/nested-local.fl" <<'FL'
#main
  nota = 8
  call #:
    nota >= 9
      nota >= 7
        nota >= 5
          calificativ = 'Insuficient'
          return
        calificativ = 'Suficient'
        return
      calificativ = 'Bine'
      return
    calificativ = 'Excelent'
    return
  io.outln(calificativ)
  OK
FL
for version in 6 7; do
  FLAT_FB_VERSION=$version "$FLC" -o "$TMP/nested-local-v$version.fb" "$TMP/nested-local.fl"
  [ "$("$FLVM" "$TMP/nested-local-v$version.fb")" = "Bine" ] || {
    echo "FAIL: FB$version nested local GUARD chain selected the wrong branch" >&2
    exit 1
  }
done

# Named #or blocks exercise the same chain without local-handler synthesis.
cat > "$TMP/named-handlers.fl" <<'FL'
#main
  nota = 8
  call #if_calificativ
  io.outln(calificativ)
  OK
#if_calificativ
  nota >= 9 #.caz_excelent
  calificativ = 'Excelent'
  return
#or.#if_calificativ.caz_excelent
  nota >= 7 #.caz_bine
  calificativ = 'Bine'
  return
#or.caz_bine
  nota >= 5 #.caz_suficient
  calificativ = 'Suficient'
  return
#or.caz_suficient
  calificativ = 'Insuficient'
  return
FL
for version in 6 7; do
  FLAT_FB_VERSION=$version "$FLC" -o "$TMP/named-handlers-v$version.fb" "$TMP/named-handlers.fl"
  [ "$("$FLVM" "$TMP/named-handlers-v$version.fb")" = "Bine" ] || {
    echo "FAIL: FB$version named #or chain selected the wrong branch" >&2
    exit 1
  }
done

printf '%s\n' 'OK: GUARD true/false local handlers and IF/ELSEIF/ELSE chains; FB6/FB7 parity'
