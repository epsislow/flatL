#!/bin/sh
set -eu
SERVER=${1:-./bin/dbmar_bridge_server}
PORT=${FLAT_DBMAR_BRIDGE_TEST_PORT:-18765}
TOKEN='stage1070-test-token'
ADMIN_TOKEN='stage1077-admin-transport-token'
ADMIN_ORIGIN='https://fleditor.example.test'
LOG=${TMPDIR:-/tmp}/flat-dbmar-bridge-$$.log
FLAT_DBMAR_BRIDGE_TOKEN="$TOKEN" FLAT_DBMAR_BRIDGE_ADMIN_TOKEN="$ADMIN_TOKEN" FLAT_DBMAR_BRIDGE_ADMIN_ORIGIN="$ADMIN_ORIGIN" "$SERVER" "$PORT" >"$LOG" 2>&1 &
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
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/admin/connections/admin" -H 'Content-Type: application/json' --data '{"dsn":"mysql://user:pass@127.0.0.1/db"}')
[ "$BODY" = 401 ] || { echo "expected dedicated admin open to require admin auth (401), got $BODY"; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/admin/connections/admin" -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' --data '{"dsn":""}')
[ "$BODY" = 400 ] || { echo "expected empty dedicated admin DSN to be rejected (400), got $BODY"; exit 1; }
HEADERS=$(curl -sS -D - -o /dev/null -X OPTIONS "http://127.0.0.1:$PORT/admin/status" \
  -H "Origin: $ADMIN_ORIGIN" -H 'Access-Control-Request-Method: GET' \
  -H 'Access-Control-Request-Headers: authorization, x-dbmar-confirm')
printf '%s' "$HEADERS" | grep -qi "Access-Control-Allow-Origin: $ADMIN_ORIGIN" || { echo 'allowed CORS origin missing from preflight'; exit 1; }
printf '%s' "$HEADERS" | grep -qi 'Access-Control-Allow-Headers: Authorization, Content-Type, X-DBMAR-Confirm' || { echo 'CORS allowed headers missing'; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -X OPTIONS "http://127.0.0.1:$PORT/admin/status" \
  -H "Origin: $ADMIN_ORIGIN" -H 'Access-Control-Request-Method: GET' \
  -H 'Access-Control-Request-Headers: x-untrusted-header')
[ "$BODY" = 403 ] || { echo "expected unsupported preflight header 403, got $BODY"; exit 1; }
BODY=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Origin: https://attacker.example.test' -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
[ "$BODY" = 403 ] || { echo "expected disallowed origin 403, got $BODY"; exit 1; }
HEADERS=$(curl -sS -D - -o /dev/null -H "Origin: $ADMIN_ORIGIN" -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
printf '%s' "$HEADERS" | grep -qi "Access-Control-Allow-Origin: $ADMIN_ORIGIN" || { echo 'allowed CORS origin missing from admin response'; exit 1; }
echo 'dbmar bridge transport smoke: OK'
