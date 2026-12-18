#!/bin/sh
# Run each test-mjs Makefile smoke target with (k/N) progress and a run_tests-style footer.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$root"

now_ms() {
  ns=$(date +%s%N 2>/dev/null) || ns=
  if [ -n "$ns" ]; then
    echo $((ns / 1000000))
    return
  fi
  echo $(($(date +%s) * 1000))
}

format_tests_time() {
  ms=$1
  if [ "$ms" -lt 60000 ]; then
    printf '%d ms' "$ms"
    return
  fi
  m=$((ms / 60000))
  ss=$(((ms / 1000) % 60))
  mmm=$((ms % 1000))
  printf '%d:%02d,%03d' "$m" "$ss" "$mmm"
}

session_start_ms=$(now_ms)

total=$#
if [ "$total" -eq 0 ]; then
  echo "run_test_mjs.sh: no smoke targets" >&2
  exit 2
fi

n=0
passed=0
failed=0
fails=""

for t in "$@"; do
  n=$((n + 1))
  printf '(%d/%d) %s\n' "$n" "$total" "$t"
  if TEST_MJS_ORCHESTRATE=1 "${MAKE:-make}" "$t"; then
    passed=$((passed + 1))
    echo OK
  else
    failed=$((failed + 1))
    fails="$fails
$t"
    echo FAIL
  fi
done

elapsed_ms=$(($(now_ms) - session_start_ms))
printf '\nPassed: %d Failed: %d Total: %d\n' "$passed" "$failed" "$total"
printf 'Total tests time: %s\n' "$(format_tests_time "$elapsed_ms")"
if [ "$failed" -gt 0 ]; then
  printf 'Fails list:%s\n' "$fails"
  exit 1
fi