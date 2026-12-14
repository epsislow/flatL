#!/bin/sh
set -eu
ROOT="$(cd "${1:?repo root}" && pwd)"
exec env FLAT_DBLM_SCALE_PHASE=unindexed-update \
  sh "$ROOT/test/bench/dblm_scale.sh" "$ROOT"
