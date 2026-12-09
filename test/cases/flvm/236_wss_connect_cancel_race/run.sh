#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
case "$(uname -s 2>/dev/null || echo unknown)" in MINGW*|MSYS*|CYGWIN*) echo "WSS_CONNECT_CANCEL_OK (skipped on Windows shell)"; exit 0;; esac
cert="$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem"
key="$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
marker="$tmp/wss_connect_cancel.marker"
rm -f "$marker"
make -s TEST_BIN="$tmp/wss_connect_cancel_server" test-wss-connect-cancel-server
make -s TEST_BIN="$tmp/wss_connect_cancel_test" test-wss-connect-cancel
port=$("$tmp/wss_connect_cancel_server" --pick-port)
"$tmp/wss_connect_cancel_server" --server "$cert" "$key" "$port" "$marker" >"$tmp/wss_connect_cancel_server.log" 2>&1 &
server_pid=$!
cleanup() { kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; }
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do grep -q WSS_CONNECT_CANCEL_SERVER_READY "$tmp/wss_connect_cancel_server.log" 2>/dev/null && break; kill -0 "$server_pid" 2>/dev/null || { cat "$tmp/wss_connect_cancel_server.log" >&2; exit 1; }; i=$((i+1)); sleep 0.05; done
SSL_CERT_FILE="$cert" FLAT_TEST_WSS_PORT="$port" FLAT_TEST_WSS_MARKER="$marker" "$tmp/wss_connect_cancel_test" >"$tmp/wss_connect_cancel.log" 2>&1 || { cat "$tmp/wss_connect_cancel.log" >&2; cat "$tmp/wss_connect_cancel_server.log" >&2; exit 1; }
wait "$server_pid"
trap - EXIT INT TERM
grep -q 'WSS_CONNECT_CANCEL_SERVER_DONE accepted=1 post_cancel_attempts=0' "$tmp/wss_connect_cancel_server.log"
grep -q WSS_CONNECT_CANCEL_OK "$tmp/wss_connect_cancel.log"
cat "$tmp/wss_connect_cancel.log"
