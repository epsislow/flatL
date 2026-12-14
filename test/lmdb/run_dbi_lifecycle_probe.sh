#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
LMDB_ROOT=${LMDB_ROOT:-"$ROOT/external/lmdb/liblmdb"}
OUT=${TMPDIR:-/tmp}/flatl-dbi-lifecycle-probe
CC=${CC:-cc}
for file in lmdb.h mdb.c midl.h midl.c; do
    [ -f "$LMDB_ROOT/$file" ] || { echo "LMDB source missing: $LMDB_ROOT/$file" >&2; exit 2; }
done
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I"$LMDB_ROOT" \
    "$ROOT/test/lmdb/dbi_lifecycle_probe.c" "$LMDB_ROOT/mdb.c" "$LMDB_ROOT/midl.c" \
    -pthread -o "$OUT"
"$OUT"
