#!/bin/sh
# Validate opt-in DBLM intersection telemetry against the 2/4/8-index matrix.
# Requires a native build made with: make rebuild-native dblm_trace=1
set -eu
ROOT=$(cd "${1:?repo root}" && pwd)
OUT=$(FLAT_DBLM_TRACE=1 sh "$ROOT/test/bench/dblm_intersection_matrix.sh" "$ROOT" 2>&1)
printf '%s\n' "$OUT"
printf '%s\n' "$OUT" | grep -q '^DBLM-INTERSECTION indexes='
printf '%s\n' "$OUT" | grep -Eq 'sparse=[1-9][0-9]*'
printf '%s\n' "$OUT" | grep -Eq 'bitmap=[1-9][0-9]*'
printf '%s\n' "$OUT" | grep -Eq 'peak_temp_bytes=[1-9][0-9]*'
