#!/bin/sh
set -eu
SERVER=${1:-./bin/dbmar_bridge_server}
PORT=${FLAT_DBMAR_BRIDGE_TEST_PORT:-18765}
TOKEN='stage1070-test-token'
ADMIN_TOKEN='stage1077-admin-transport-token'
LOG=${TMPDIR:-/tmp}/flat-dbmar-bridge-$$.log
FLAT_DBMAR_BRIDGE_TOKEN="$TOKEN" FLAT_DBMAR_BRIDGE_ADMIN_TOKEN="$ADMIN_TOKEN" "$SERVER" "$PORT" >"$LOG" 2>&1 &
PID=$!
cleanup() { kill -TERM "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; rm -f "$LOG"; }
trap cleanup EXIT INT TERM
n=0
until curl -fsS "http://127.0.0.1:$PORT/health" >/dev/null 2>&1; do
  n=$((n + 1)); [ "$n" -lt 50 ] || { cat "$LOG"; exit 1; }; sleep 0.1
done
BODY=$(curl -sS -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/private")
[ "$BODY" = 401 ] || { echo "expected unauthenticated 401, got $BODY"; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -H "Authorization: Bearer $TOKEN" "http://127.0.0.1:$PORT/private")
[ "$BODY" = 404 ] || { echo "expected authenticated 404, got $BODY"; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -H "Authorization: Bearer $TOKEN" "http://127.0.0.1:$PORT/admin/status")
[ "$BODY" = 401 ] || { echo "expected client token to be rejected by admin API (401), got $BODY"; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
[ "$BODY" = 200 ] || { echo "expected admin token status 200, got $BODY"; exit 1; }
echo 'dbmar bridge transport smoke: OK'
