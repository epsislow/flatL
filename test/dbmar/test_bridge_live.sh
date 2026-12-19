#!/bin/sh
set -eu
SERVER=${1:-./bin/dbmar_bridge_server}
PORT=${FLAT_DBMAR_BRIDGE_TEST_PORT:-18766}
TOKEN='stage1071-live-test-token'
LOG=${TMPDIR:-/tmp}/flat-dbmar-bridge-live-$$.log
: "${FLAT_DBMAR_DSN:?FLAT_DBMAR_DSN must point to a disposable test database}"
FLAT_DBMAR_BRIDGE_TOKEN="$TOKEN" "$SERVER" "$PORT" >"$LOG" 2>&1 &
PID=$!
cleanup() { kill -TERM "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; rm -f "$LOG"; }
trap cleanup EXIT INT TERM
n=0
# Wait for this exact child process to announce its listener before probing it.
# Probing first can accidentally hit an older server already occupying PORT,
# which used to make the test report a misleading 404 for POST /v1.
until grep -q "DBMAR bridge listening on 127.0.0.1:$PORT " "$LOG" 2>/dev/null; do
  if ! kill -0 "$PID" 2>/dev/null; then
    echo 'bridge server exited before becoming ready' >&2
    cat "$LOG" >&2
    exit 1
  fi
  n=$((n + 1)); [ "$n" -lt 50 ] || { echo 'bridge server readiness timeout' >&2; cat "$LOG" >&2; exit 1; }
  sleep 0.1
done
curl -fsS "http://127.0.0.1:$PORT/health" >/dev/null
request() {
  REQUEST_BODY=$1
  EXPECTED_STATUS=${2:-2xx}
  BODY_FILE=${TMPDIR:-/tmp}/flat-dbmar-bridge-response-$$
  HTTP_CODE=$(curl -sS -o "$BODY_FILE" -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/v1" \
    -H "Authorization: Bearer $TOKEN" -H 'Content-Type: application/json' --data "$REQUEST_BODY") || {
      cat "$BODY_FILE" 2>/dev/null || true; rm -f "$BODY_FILE"; return 1;
    }
  RESPONSE=$(cat "$BODY_FILE"); rm -f "$BODY_FILE"
  case "$EXPECTED_STATUS:$HTTP_CODE" in
    2xx:2[0-9][0-9]|400:400) printf '%s' "$RESPONSE" ;;
    *) printf 'unexpected HTTP %s (expected %s): %s\n' "$HTTP_CODE" "$EXPECTED_STATUS" "$RESPONSE" >&2; return 1 ;;
  esac
}
OPEN=$(request "{\"op\":\"open\",\"dsn\":\"$FLAT_DBMAR_DSN\"}")
DBID=$(printf '%s' "$OPEN" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$DBID" ] || { echo "open failed: $OPEN"; exit 1; }
post() { request "$1"; }
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"CREATE TEMPORARY TABLE bridge_stage1071 (v INT NOT NULL)\"}" | grep -q '"ok":true'
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"INSERT INTO bridge_stage1071(v) VALUES (7)\"}" | grep -q '"ok":true'
PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT ?\"}")
STMTID=$(printf '%s' "$PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$STMTID" ] || { echo "prepare failed: $PREP"; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$STMTID,\"index\":1,\"value\":42}" | grep -q '"ok":true' 
ROW=$(post "{\"op\":\"step\",\"stmtid\":$STMTID}")
printf '%s' "$ROW" | grep -q '"hasRow":true' 
printf '%s' "$ROW" | grep -q '"columns":\[42\]' 
EOFROW=$(post "{\"op\":\"step\",\"stmtid\":$STMTID}")
printf '%s' "$EOFROW" | grep -q '"hasRow":false' 
post "{\"op\":\"finalize\",\"stmtid\":$STMTID}" | grep -q '"ok":true' 
post "{\"op\":\"close\",\"dbid\":$DBID}" | grep -q '"ok":true'
CLOSED=$(request "{\"op\":\"close\",\"dbid\":$DBID}" 400)
printf '%s' "$CLOSED" | grep -q '"error":"dbmar-close-failed"'
printf '%s' "$CLOSED" | grep -q '"detail":"dbmar.invalid-handle"'
echo 'dbmar bridge live protocol: OK'
