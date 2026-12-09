#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
case "$(uname -s 2>/dev/null || echo unknown)" in
  MINGW*|MSYS*|CYGWIN*) echo "WSS_RUNTIME_CLEANUP_OK (skipped on Windows shell)"; exit 0 ;;
esac
cert="$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem"
key="$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
"$root/bin/flc" -o "$tmp/wss_runtime_cleanup.fb" "$root/test/cases/flvm/231_wss_runtime_cleanup/program.fl"
make -s TEST_BIN="$tmp/wss_runtime_cleanup_server" test-wss-runtime-cleanup
port=$("$tmp/wss_runtime_cleanup_server" --pick-port)
"$tmp/wss_runtime_cleanup_server" --server "$cert" "$key" "$port" 3 >"$tmp/wss_runtime_cleanup_server.log" 2>&1 &
server_pid=$!
cleanup() { kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; }
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do
  if grep -q WSS_RUNTIME_SERVER_READY "$tmp/wss_runtime_cleanup_server.log" 2>/dev/null; then break; fi
  if ! kill -0 "$server_pid" 2>/dev/null; then cat "$tmp/wss_runtime_cleanup_server.log" >&2; exit 1; fi
  i=$((i + 1)); sleep 0.05
done
if ! grep -q WSS_RUNTIME_SERVER_READY "$tmp/wss_runtime_cleanup_server.log"; then cat "$tmp/wss_runtime_cleanup_server.log" >&2; exit 1; fi
SSL_CERT_FILE="$cert" FLAT_TEST_WSS_PORT="$port" "$root/bin/flvm" -r "$tmp/wss_runtime_cleanup.fb" >"$tmp/wss_runtime_cleanup.log" 2>&1 || { cat "$tmp/wss_runtime_cleanup.log" >&2; cat "$tmp/wss_runtime_cleanup_server.log" >&2; exit 1; }
wait "$server_pid"
trap - EXIT INT TERM
grep -q WSS_RUNTIME_SERVER_DONE "$tmp/wss_runtime_cleanup_server.log"
grep -q WSS_RUNTIME_CLEANUP_CONNECTED "$tmp/wss_runtime_cleanup.log"
echo WSS_RUNTIME_CLEANUP_OK
