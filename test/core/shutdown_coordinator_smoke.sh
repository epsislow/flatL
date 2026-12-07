#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
TMP=${TMPDIR:-/tmp}/flat-shutdown-coordinator-smoke-$$
trap 'rm -f "$TMP"' EXIT
${CC:-cc} -std=c99 -Wall -Wextra -Werror -I"$ROOT/include" \
  "$ROOT/src/common/flat_shutdown_coordinator.c" \
  "$ROOT/test/core/shutdown_coordinator_smoke.c" -o "$TMP"
"$TMP"
echo "OK: core shutdown coordinator smoke"
