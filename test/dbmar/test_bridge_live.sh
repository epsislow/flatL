#!/bin/sh
set -eu
SERVER=${1:-./bin/dbmar_bridge_server}
PORT=${FLAT_DBMAR_BRIDGE_TEST_PORT:-18766}
TOKEN='stage1071-live-test-token'
ADMIN_TOKEN='stage1077-admin-test-token'
LOG=${TMPDIR:-/tmp}/flat-dbmar-bridge-live-$$.log
: "${FLAT_DBMAR_DSN:?FLAT_DBMAR_DSN must point to a disposable test database}"
FLAT_DBMAR_BRIDGE_TOKEN="$TOKEN" FLAT_DBMAR_BRIDGE_ADMIN_TOKEN="$ADMIN_TOKEN" "$SERVER" "$PORT" >"$LOG" 2>&1 &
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
    2xx:2[0-9][0-9]|400:400|403:403|409:409) printf '%s' "$RESPONSE" ;;
    *) printf 'unexpected HTTP %s (expected %s): %s\n' "$HTTP_CODE" "$EXPECTED_STATUS" "$RESPONSE" >&2; return 1 ;;
  esac
}
HELLO=$(request '{"op":"hello"}')
SESSION=$(printf '%s' "$HELLO" | sed -n 's/.*"session":"\([0-9a-f][0-9a-f]*\)".*/\1/p')
[ "${#SESSION}" -eq 32 ] || { echo "hello failed: $HELLO" >&2; exit 1; }
post() { request "$(printf '%s' "$1" | sed "s/}$/ ,\"session\":\"$SESSION\"}/")" "${2:-2xx}"; }
OPEN=$(post "{\"op\":\"open\",\"dsn\":\"$FLAT_DBMAR_DSN\"}")
DBID=$(printf '%s' "$OPEN" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$DBID" ] || { echo "open failed: $OPEN"; exit 1; }
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"CREATE TEMPORARY TABLE bridge_stage1071 (v INT NOT NULL)\"}" | grep -q '"ok":true'
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"INSERT INTO bridge_stage1071(v) VALUES (7)\"}" | grep -q '"ok":true'
# exec() has no cursor: SELECT results are consumed before returning.
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"SELECT 888 AS discarded_by_exec\"}" | grep -q '"ok":true'
# SELECT has no affected rows; DBMAR normalizes MySQL's -1 sentinel to zero.
post "{\"op\":\"affectedRows\",\"dbid\":$DBID}" | grep -q '"value":"0"'
post "{\"op\":\"exec\",\"dbid\":$DBID,\"sql\":\"INSERT INTO bridge_stage1071(v) VALUES (8)\"}" | grep -q '"ok":true'
post "{\"op\":\"affectedRows\",\"dbid\":$DBID}" | grep -q '"value":"1"'
post "{\"op\":\"lastInsertId\",\"dbid\":$DBID}" | grep -q '"value":"0"'
PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT ?\"}")
STMTID=$(printf '%s' "$PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$STMTID" ] || { echo "prepare failed: $PREP"; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$STMTID,\"index\":1,\"value\":42}" | grep -q '"ok":true' 
ROW=$(post "{\"op\":\"step\",\"stmtid\":$STMTID}")
printf '%s' "$ROW" | grep -q '"hasRow":true' 
printf '%s' "$ROW" | grep -q '"columns":\[42\]' 
post "{\"op\":\"columnCount\",\"stmtid\":$STMTID}" | grep -q '"value":1'
post "{\"op\":\"column\",\"stmtid\":$STMTID,\"index\":0}" | grep -q '"value":42'
post "{\"op\":\"columnNames\",\"stmtid\":$STMTID}" | grep -q '"value":\['
post "{\"op\":\"row\",\"stmtid\":$STMTID}" | grep -q '"value":\[42\]'
post "{\"op\":\"rowObj\",\"stmtid\":$STMTID}" | grep -q '"value":{'
EOFROW=$(post "{\"op\":\"step\",\"stmtid\":$STMTID}")
printf '%s' "$EOFROW" | grep -q '"hasRow":false' 
post "{\"op\":\"finalize\",\"stmtid\":$STMTID}" | grep -q '"ok":true' 
# Buffered prepared results remain fetchable while another statement runs.
BUF_A_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT 101 AS v UNION ALL SELECT 102\"}")
BUF_A=$(printf '%s' "$BUF_A_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$BUF_A" ] || { echo "buffered statement A prepare failed: $BUF_A_JSON" >&2; exit 1; }
BUF_A_FIRST=$(post "{\"op\":\"step\",\"stmtid\":$BUF_A}")
printf '%s' "$BUF_A_FIRST" | grep -q '"columns":\[101\]' || { echo "buffered statement A first row failed: $BUF_A_FIRST" >&2; exit 1; }
BUF_B_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT 202 AS v\"}")
BUF_B=$(printf '%s' "$BUF_B_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$BUF_B" ] || { echo "buffered statement B prepare failed: $BUF_B_JSON" >&2; exit 1; }
BUF_B_ROW=$(post "{\"op\":\"step\",\"stmtid\":$BUF_B}")
printf '%s' "$BUF_B_ROW" | grep -q '"columns":\[202\]' || { echo "buffered statement B row failed: $BUF_B_ROW" >&2; exit 1; }
BUF_A_SECOND=$(post "{\"op\":\"step\",\"stmtid\":$BUF_A}")
printf '%s' "$BUF_A_SECOND" | grep -q '"columns":\[102\]' || { echo "buffered statement A second row failed after B: $BUF_A_SECOND" >&2; exit 1; }
post "{\"op\":\"finalize\",\"stmtid\":$BUF_A}" | grep -q '"ok":true'
post "{\"op\":\"finalize\",\"stmtid\":$BUF_B}" | grep -q '"ok":true'
# Preserve exact whole-number payloads above IEEE-754's 2^53 precision limit.
BIG_STMT_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT ?\"}")
BIG_STMT=$(printf '%s' "$BIG_STMT_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$BIG_STMT" ] || { echo "large integer prepare failed: $BIG_STMT_JSON" >&2; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$BIG_STMT,\"index\":1,\"value\":9007199254740993}" | grep -q '"ok":true'
BIG_ROW=$(post "{\"op\":\"step\",\"stmtid\":$BIG_STMT}")
printf '%s' "$BIG_ROW" | grep -q '"columns":\[9007199254740993\]' || { echo "large integer bind lost precision: $BIG_ROW" >&2; exit 1; }
U64_STMT_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT CAST(? AS UNSIGNED)\"}")
U64_STMT=$(printf '%s' "$U64_STMT_JSON" | sed -n -e 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p' -e 's/.*"stmtid":\([0-9][0-9]*\).*/\1/p')
[ -n "$U64_STMT" ] || { echo "UINT64 prepare failed: $U64_STMT_JSON" >&2; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$U64_STMT,\"index\":1,\"value\":18446744073709551615}" | grep -q '"ok":true'
post "{\"op\":\"step\",\"stmtid\":$U64_STMT}" >/dev/null
U64_ROW=$(post "{\"op\":\"row\",\"stmtid\":$U64_STMT}")
printf '%s' "$U64_ROW" | grep -q '"value":\[18446744073709551615\]' || { echo "UINT64 bind/fetch lost precision: $U64_ROW" >&2; exit 1; }
post "{\"op\":\"finalize\",\"stmtid\":$U64_STMT}" >/dev/null
# Stage1121: signed 64-bit boundaries must survive JSON bind, Connector/C and row JSON.
for SIGNED_VALUE in -9223372036854775808 9223372036854775807; do
  SIGNED_PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT CAST(? AS SIGNED)\"}")
  SIGNED_STMT=$(printf '%s' "$SIGNED_PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
  [ -n "$SIGNED_STMT" ] || { echo "signed boundary prepare failed: $SIGNED_PREP" >&2; exit 1; }
  post "{\"op\":\"bind\",\"stmtid\":$SIGNED_STMT,\"index\":1,\"value\":$SIGNED_VALUE}" | grep -q '"ok":true'
  post "{\"op\":\"step\",\"stmtid\":$SIGNED_STMT}" >/dev/null
  SIGNED_ROW=$(post "{\"op\":\"row\",\"stmtid\":$SIGNED_STMT}")
  printf '%s' "$SIGNED_ROW" | grep -Fq "\"value\":[$SIGNED_VALUE]" || { echo "signed 64-bit round-trip failed for $SIGNED_VALUE: $SIGNED_ROW" >&2; exit 1; }
  post "{\"op\":\"finalize\",\"stmtid\":$SIGNED_STMT}" >/dev/null
done
# DECIMAL is intentionally transported as text: no binary-double rounding.
DEC_PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT CAST(? AS DECIMAL(30,10))\"}")
DEC_STMT=$(printf '%s' "$DEC_PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$DEC_STMT" ] || { echo "DECIMAL prepare failed: $DEC_PREP" >&2; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$DEC_STMT,\"index\":1,\"value\":\"12345678901234567890.1234567890\"}" | grep -q '"ok":true'
post "{\"op\":\"step\",\"stmtid\":$DEC_STMT}" >/dev/null
DEC_ROW=$(post "{\"op\":\"row\",\"stmtid\":$DEC_STMT}")
printf '%s' "$DEC_ROW" | grep -Fq '"value":["12345678901234567890.1234567890"]' || { echo "DECIMAL text round-trip failed: $DEC_ROW" >&2; exit 1; }
post "{\"op\":\"finalize\",\"stmtid\":$DEC_STMT}" >/dev/null
# NULL remains NULL through the prepared bind and row path.
SCALAR_PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DBID,\"sql\":\"SELECT ?\"}")
SCALAR_STMT=$(printf '%s' "$SCALAR_PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$SCALAR_STMT" ] || { echo "scalar prepare failed: $SCALAR_PREP" >&2; exit 1; }
post "{\"op\":\"bind\",\"stmtid\":$SCALAR_STMT,\"index\":1,\"value\":null}" | grep -q '"ok":true'
post "{\"op\":\"step\",\"stmtid\":$SCALAR_STMT}" >/dev/null
NULL_ROW=$(post "{\"op\":\"row\",\"stmtid\":$SCALAR_STMT}")
printf '%s' "$NULL_ROW" | grep -Fq '"value":[null]' || { echo "NULL bind round-trip failed: $NULL_ROW" >&2; exit 1; }
post "{\"op\":\"finalize\",\"stmtid\":$SCALAR_STMT}" >/dev/null
post "{\"op\":\"finalize\",\"stmtid\":$BIG_STMT}" | grep -q '"ok":true'
post "{\"op\":\"close\",\"dbid\":$DBID}" | grep -q '"ok":true'
CLOSED=$(post "{\"op\":\"close\",\"dbid\":$DBID}" 400)
printf '%s' "$CLOSED" | grep -q '"error":"dbmar-close-failed"'
printf '%s' "$CLOSED" | grep -q '"detail":"dbmar.invalid-handle"'
# Stage1073: two independent persistent sessions and parallel requests.
OPEN_A=$(post "{\"op\":\"open\",\"dsn\":\"$FLAT_DBMAR_DSN\"}")
OPEN_B=$(post "{\"op\":\"open\",\"dsn\":\"$FLAT_DBMAR_DSN\"}")
DB_A=$(printf '%s' "$OPEN_A" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
DB_B=$(printf '%s' "$OPEN_B" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$DB_A" ] && [ -n "$DB_B" ] && [ "$DB_A" != "$DB_B" ] || { echo 'two open calls did not produce distinct dbids' >&2; exit 1; }
post "{\"op\":\"exec\",\"dbid\":$DB_A,\"sql\":\"SET @stage1073_session = 'alpha'\"}" | grep -q '"ok":true'
post "{\"op\":\"exec\",\"dbid\":$DB_B,\"sql\":\"SET @stage1073_session = 'beta'\"}" | grep -q '"ok":true'
# Launch requests concurrently on distinct dbids; each connection retains its own session state.
A_OUT=${TMPDIR:-/tmp}/flat-dbmar-stage1073-a-$$
B_OUT=${TMPDIR:-/tmp}/flat-dbmar-stage1073-b-$$
curl -fsS -X POST "http://127.0.0.1:$PORT/v1" -H "Authorization: Bearer $TOKEN" -H 'Content-Type: application/json' --data "{\"op\":\"exec\",\"dbid\":$DB_A,\"sql\":\"DO SLEEP(0.05)\",\"session\":\"$SESSION\"}" >"$A_OUT" & PA=$!
curl -fsS -X POST "http://127.0.0.1:$PORT/v1" -H "Authorization: Bearer $TOKEN" -H 'Content-Type: application/json' --data "{\"op\":\"exec\",\"dbid\":$DB_B,\"sql\":\"DO SLEEP(0.05)\",\"session\":\"$SESSION\"}" >"$B_OUT" & PB=$!
wait "$PA"; wait "$PB"
grep -q '"ok":true' "$A_OUT"; grep -q '"ok":true' "$B_OUT"
rm -f "$A_OUT" "$B_OUT"
# Read back each session variable using prepared statements bound to its dbid.
PA_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DB_A,\"sql\":\"SELECT @stage1073_session\"}")
PB_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DB_B,\"sql\":\"SELECT @stage1073_session\"}")
SA=$(printf '%s' "$PA_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
SB=$(printf '%s' "$PB_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$SA" ] && [ -n "$SB" ] || { echo 'prepare on concurrent sessions failed' >&2; exit 1; }
post "{\"op\":\"step\",\"stmtid\":$SA}" | grep -q '"columns":\["alpha"\]'
post "{\"op\":\"step\",\"stmtid\":$SB}" | grep -q '"columns":\["beta"\]'
post "{\"op\":\"finalize\",\"stmtid\":$SA}" | grep -q '"ok":true'
post "{\"op\":\"finalize\",\"stmtid\":$SB}" | grep -q '"ok":true'
ACTIVE_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$DB_A,\"sql\":\"SELECT 99\"}")
ACTIVE_STMT=$(printf '%s' "$ACTIVE_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$ACTIVE_STMT" ] || { echo 'active statement prepare failed' >&2; exit 1; }
post "{\"op\":\"close\",\"dbid\":$DB_A}" | grep -q '"ok":true'
INVALIDATED=$(post "{\"op\":\"step\",\"stmtid\":$ACTIVE_STMT}" 400)
printf '%s' "$INVALIDATED" | grep -q 'dbmar-step-failed'
# Keep DB_B alive until the cross-session ownership checks below.
# Stage1074: session capability ownership; a second authenticated session cannot use dbid/stmtid.
HELLO_B=$(request '{"op":"hello"}')
SESSION_B=$(printf '%s' "$HELLO_B" | sed -n 's/.*"session":"\([0-9a-f][0-9a-f]*\)".*/\1/p')
[ "${#SESSION_B}" -eq 32 ] || { echo "second hello failed: $HELLO_B" >&2; exit 1; }
CROSS=$(request "{\"op\":\"exec\",\"session\":\"$SESSION_B\",\"dbid\":$DB_B,\"sql\":\"SELECT 1\"}" 403)
printf '%s' "$CROSS" | grep -q 'not-owner'
CROSS_CLOSE=$(request "{\"op\":\"close\",\"session\":\"$SESSION_B\",\"dbid\":$DB_B}" 403)
printf '%s' "$CROSS_CLOSE" | grep -q 'not-owner'
CROSS_PREP=$(post "{\"op\":\"prepare\",\"dbid\":$DB_B,\"sql\":\"SELECT 123\"}")
CROSS_STMT=$(printf '%s' "$CROSS_PREP" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$CROSS_STMT" ] || { echo 'owner prepare for cross-session statement test failed' >&2; exit 1; }
CROSS_STEP=$(request "{\"op\":\"step\",\"session\":\"$SESSION_B\",\"stmtid\":$CROSS_STMT}" 403)
printf '%s' "$CROSS_STEP" | grep -q 'not-owner'
post "{\"op\":\"finalize\",\"stmtid\":$CROSS_STMT}" | grep -q '"ok":true'
# Stage1076/1077: admin API uses a separate bearer token; client token is rejected.
CLIENT_ADMIN_DENIED=$(curl -sS -o /dev/null -w '%{http_code}' -H "Authorization: Bearer $TOKEN" "http://127.0.0.1:$PORT/admin/status")
[ "$CLIENT_ADMIN_DENIED" = 401 ] || { echo "client token unexpectedly accessed admin API: HTTP $CLIENT_ADMIN_DENIED" >&2; exit 1; }
# Stage1076: authenticated admin read-only snapshots, while DB_B is still live.
ADMIN_STATUS=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
printf '%s' "$ADMIN_STATUS" | grep -q '"activeConnections":1'
printf '%s' "$ADMIN_STATUS" | grep -q '"activeSessions":2'
ADMIN_CONNECTIONS=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections")
printf '%s' "$ADMIN_CONNECTIONS" | grep -q "\"dbid\":\"$DB_B\""
printf '%s' "$ADMIN_CONNECTIONS" | grep -q '"activeStatements":0'
printf '%s' "$ADMIN_CONNECTIONS" | grep -Eq '"idleForMs":[0-9]+'
ADMIN_DETAIL=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections/$DB_B")
printf '%s' "$ADMIN_DETAIL" | grep -q "\"dbid\":\"$DB_B\""
printf '%s' "$ADMIN_DETAIL" | grep -q '"state":"active"'
printf '%s' "$ADMIN_DETAIL" | grep -q '"ownerSessionActive":true'
printf '%s' "$ADMIN_DETAIL" | grep -q '"activeStatements":0'
printf '%s' "$ADMIN_DETAIL" | grep -Eq '"idleForMs":[0-9]+'
UNKNOWN_DETAIL=$(curl -sS -o /dev/null -w '%{http_code}' -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections/18446744073709551614")
[ "$UNKNOWN_DETAIL" = 404 ] || { echo "unknown admin connection detail returned HTTP $UNKNOWN_DETAIL" >&2; exit 1; }
ADMIN_STATS=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/stats")
printf '%s' "$ADMIN_STATS" | grep -q '"connections":1'
# Stage1085: the admin SQL console executes on the selected existing DBID.
ADMIN_QUERY=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"SELECT 1 AS first_value; SELECT 2 AS second_value","maxRows":10}')
printf '%s' "$ADMIN_QUERY" | grep -q '"ok":true'
printf '%s' "$ADMIN_QUERY" | grep -q '"first_value"'
printf '%s' "$ADMIN_QUERY" | grep -q '"second_value"'
# Stage1087: escaped newlines in JSON SQL strings must be decoded as SQL whitespace.
# This mirrors a multiline textarea value serialized by browser JSON.stringify().
ADMIN_QUERY_MULTILINE=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"SELECT 11 AS first_line;\nSELECT 22 AS second_line;","maxRows":10}')
printf '%s' "$ADMIN_QUERY_MULTILINE" | grep -q '"first_line"'
printf '%s' "$ADMIN_QUERY_MULTILINE" | grep -q '"second_line"'
printf '%s' "$ADMIN_QUERY_MULTILINE" | grep -q '"11"'
printf '%s' "$ADMIN_QUERY_MULTILINE" | grep -q '"22"'
ADMIN_TX=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"START TRANSACTION; SET @admin_console_probe = 73; SELECT @admin_console_probe AS probe; COMMIT;"}')
printf '%s' "$ADMIN_TX" | grep -q '"probe"'
printf '%s' "$ADMIN_TX" | grep -q '"73"'
# If the JSON response limit is hit, the bridge must drain remaining result sets
# before accepting another statement on the same persistent connection.
OVERSIZE_CODE=$(curl -sS -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"SELECT REPEAT(\"x\",1100000) AS huge_value; SELECT 2 AS after_huge"}')
[ "$OVERSIZE_CODE" = 400 ] || { echo "oversized SQL result returned HTTP $OVERSIZE_CODE" >&2; exit 1; }
AFTER_DRAIN=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' --data '{"sql":"SELECT 4 AS after_drain"}')
printf '%s' "$AFTER_DRAIN" | grep -q '"after_drain"'
printf '%s' "$AFTER_DRAIN" | grep -q '"4"'
ADMIN_QUERY_BAD=$(curl -sS -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/admin/connections/18446744073709551614/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' --data '{"sql":"SELECT 1"}')
[ "$ADMIN_QUERY_BAD" = 400 ] || { echo "query on unknown DBID returned HTTP $ADMIN_QUERY_BAD" >&2; exit 1; }
# Stage1085: dedicated admin connections are independent of program-owned shared connections.
# Build the JSON body separately so the exact payload can be inspected on failure.
ADMIN_PAYLOAD=$(printf '{"dsn":"%s"}' "$FLAT_DBMAR_DSN")
ADMIN_OPEN=$(curl -sS -X POST "http://127.0.0.1:$PORT/admin/connections/admin" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data-binary "$ADMIN_PAYLOAD") || { echo 'dedicated admin connection: curl transport failed' >&2; exit 1; }
ADMIN_DB=$(printf '%s' "$ADMIN_OPEN" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$ADMIN_DB" ] || {
  echo "dedicated admin connection failed (payload bytes=${#ADMIN_PAYLOAD}): $ADMIN_OPEN" >&2
  exit 1
}
printf '%s' "$ADMIN_OPEN" | grep -q '"type":"admin"'
ADMIN_LIST=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections")
printf '%s' "$ADMIN_LIST" | grep -q "\"dbid\":\"$ADMIN_DB\",\"type\":\"admin\""
ADMIN_DEDICATED_DETAIL=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections/$ADMIN_DB")
printf '%s' "$ADMIN_DEDICATED_DETAIL" | grep -q '"type":"admin"'
printf '%s' "$ADMIN_DEDICATED_DETAIL" | grep -q '"ownerSessionActive":false'
ADMIN_DB_CLIENT_DENIED=$(request "{\"op\":\"exec\",\"session\":\"$SESSION\",\"dbid\":$ADMIN_DB,\"sql\":\"SELECT 1\"}" 403)
printf '%s' "$ADMIN_DB_CLIENT_DENIED" | grep -q 'not-owner'
ADMIN_DEDICATED_QUERY=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$ADMIN_DB/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"SET @dedicated_probe = 991; SELECT @dedicated_probe AS dedicated_value"}')
printf '%s' "$ADMIN_DEDICATED_QUERY" | grep -q '"dedicated_value"'
printf '%s' "$ADMIN_DEDICATED_QUERY" | grep -q '"991"'
SHARED_ISOLATION=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/$DB_B/query" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data '{"sql":"SELECT @dedicated_probe AS should_be_null"}')
printf '%s' "$SHARED_ISOLATION" | grep -q '"should_be_null"'
printf '%s' "$SHARED_ISOLATION" | grep -q '\[null\]'
ADMIN_COUNT_WITH_DEDICATED=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
printf '%s' "$ADMIN_COUNT_WITH_DEDICATED" | grep -q '"activeConnections":2'
ADMIN_DEDICATED_CLOSE=$(curl -fsS -X POST -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/connections/$ADMIN_DB/close")
printf '%s' "$ADMIN_DEDICATED_CLOSE" | grep -q '"closed":true'
# Logout closes all resources owned by the session and invalidates it.
LOGOUT_WITH_RESOURCES=$(post "{\"op\":\"logout\"}")
printf '%s' "$LOGOUT_WITH_RESOURCES" | grep -q '"ok":true'
LOGOUT_STATUS=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
printf '%s' "$LOGOUT_STATUS" | grep -q '"activeConnections":0'
printf '%s' "$LOGOUT_STATUS" | grep -q '"activeStatements":0'
# A released capability must remain invalid after another session is created.
HELLO_C=$(request '{"op":"hello"}')
SESSION_C=$(printf '%s' "$HELLO_C" | sed -n 's/.*"session":"\([0-9a-f][0-9a-f]*\)".*/\1/p')
[ "${#SESSION_C}" -eq 32 ] || { echo "third hello failed: $HELLO_C" >&2; exit 1; }
STALE=$(request "{\"op\":\"logout\",\"session\":\"$SESSION\"}" 403)
printf '%s' "$STALE" | grep -q 'invalid-session'
SESSION=$SESSION_C
# Stage1078: close-all requires explicit confirmation and invalidates every DB resource.
ALL_A_JSON=$(post "{\"op\":\"open\",\"dsn\":\"$FLAT_DBMAR_DSN\"}")
ALL_A=$(printf '%s' "$ALL_A_JSON" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
ALL_ADMIN_PAYLOAD=$(printf '{"dsn":"%s"}' "$FLAT_DBMAR_DSN")
ALL_ADMIN_JSON=$(curl -sS -X POST "http://127.0.0.1:$PORT/admin/connections/admin" \
  -H "Authorization: Bearer $ADMIN_TOKEN" -H 'Content-Type: application/json' \
  --data-binary "$ALL_ADMIN_PAYLOAD") || { echo 'close-all admin open: curl transport failed' >&2; exit 1; }
ALL_ADMIN=$(printf '%s' "$ALL_ADMIN_JSON" | sed -n 's/.*"dbid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$ALL_ADMIN" ] || {
  echo "close-all admin open failed (payload bytes=${#ALL_ADMIN_PAYLOAD}): $ALL_ADMIN_JSON" >&2
  exit 1
}
ALL_STMT_JSON=$(post "{\"op\":\"prepare\",\"dbid\":$ALL_A,\"sql\":\"SELECT 7\"}")
ALL_STMT=$(printf '%s' "$ALL_STMT_JSON" | sed -n 's/.*"stmtid":"\([0-9][0-9]*\)".*/\1/p')
[ -n "$ALL_A" ] && [ -n "$ALL_STMT" ] || { echo 'close-all setup failed' >&2; exit 1; }
NO_CONFIRM=$(curl -sS -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/admin/connections/close-all" -H "Authorization: Bearer $ADMIN_TOKEN")
[ "$NO_CONFIRM" = 400 ] || { echo "close-all without confirmation returned HTTP $NO_CONFIRM" >&2; exit 1; }
ALL_CLOSED=$(curl -fsS -X POST "http://127.0.0.1:$PORT/admin/connections/close-all" -H "Authorization: Bearer $ADMIN_TOKEN" -H 'X-DBMAR-Confirm: CLOSE-ALL')
printf '%s' "$ALL_CLOSED" | grep -q '"closed":2'
ALL_STATUS=$(curl -fsS -H "Authorization: Bearer $ADMIN_TOKEN" "http://127.0.0.1:$PORT/admin/status")
printf '%s' "$ALL_STATUS" | grep -q '"activeConnections":0'
printf '%s' "$ALL_STATUS" | grep -q '"activeStatements":0'
ALL_STALE=$(post "{\"op\":\"step\",\"stmtid\":$ALL_STMT}" 400)
printf '%s' "$ALL_STALE" | grep -q 'dbmar-step-failed'
request "{\"op\":\"logout\",\"session\":\"$SESSION_B\"}" | grep -q '"ok":true'
request "{\"op\":\"logout\",\"session\":\"$SESSION_C\"}" | grep -q '"ok":true'
echo 'dbmar bridge live protocol: OK'
