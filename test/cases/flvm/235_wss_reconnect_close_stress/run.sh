#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
case "$(uname -s 2>/dev/null || echo unknown)" in MINGW*|MSYS*|CYGWIN*) echo "WSS_RECONNECT_CLOSE_OK (skipped on Windows shell)"; exit 0;; esac
cert="$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem"
key="$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
make -s TEST_BIN="$tmp/wss_reconnect_server" test-wss-reconnect-server
make -s TEST_BIN="$tmp/wss_reconnect_test" test-wss-reconnect
port=$(FLAT_TEST_WSS_PORT=0 "$tmp/wss_reconnect_server" --pick-port)
FLAT_TEST_WSS_PORT="$port" "$tmp/wss_reconnect_server" --server "$cert" "$key" >"$tmp/wss_reconnect_server.log" 2>&1 &
server_pid=$!
cleanup() { kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; }
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do
  if grep -q WSS_RECONNECT_SERVER_READY "$tmp/wss_reconnect_server.log" 2>/dev/null; then break; fi
  if ! kill -0 "$server_pid" 2>/dev/null; then cat "$tmp/wss_reconnect_server.log" >&2; exit 1; fi
  i=$((i + 1)); sleep 0.05
done
if ! grep -q WSS_RECONNECT_SERVER_READY "$tmp/wss_reconnect_server.log"; then cat "$tmp/wss_reconnect_server.log" >&2; exit 1; fi
SSL_CERT_FILE="$cert" FLAT_TEST_WSS_PORT="$port" "$tmp/wss_reconnect_test" >"$tmp/wss_reconnect.log" 2>&1 || { cat "$tmp/wss_reconnect.log" >&2; cat "$tmp/wss_reconnect_server.log" >&2; exit 1; }
wait "$server_pid"
trap - EXIT INT TERM
grep -q WSS_RECONNECT_SERVER_DONE "$tmp/wss_reconnect_server.log"
grep -q 'WSS_RECONNECT_CLOSE_OK cycles=20 local=10 peer=10 socket_count=0 duplicate_close=0' "$tmp/wss_reconnect.log"
cat "$tmp/wss_reconnect.log"
