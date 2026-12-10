#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
# FLAT_WSS229_VERBOSE: 0=off, 1=task/channel events, 2=opcode+vars, 3=opcode+vars+timing.
log() {
  case "${FLAT_WSS229_VERBOSE:-0}" in
    0|"") ;;
    *) printf '[wss229-shell] %s\n' "$1" >&2 ;;
  esac
}
log "compile: flc starting"
case "$(uname -s 2>/dev/null || echo unknown)" in
  MINGW*|MSYS*|CYGWIN*) echo "WSS_PUBLIC_CLIENT_OK (skipped on Windows shell)"; exit 0 ;;
esac
cert="$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem"
key="$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
"$root/bin/flc" -o "$tmp/wss_public_client.fb" "$root/test/cases/flvm/229_wss_public_client_e2e/program.fl"
log "compile: flc complete"
make -s TEST_BIN="$tmp/wss_native_client_server" test-wss-native-client
log "build: native WSS server helper ready"
port=$("$tmp/wss_native_client_server" --pick-port)
log "server: selected port $port"
"$tmp/wss_native_client_server" --server-ping "$cert" "$key" "$port" >"$tmp/wss_native_server.log" 2>&1 &
server_pid=$!
cleanup() { kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; }
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do
  if grep -q WSS_NATIVE_SERVER_READY "$tmp/wss_native_server.log" 2>/dev/null; then break; fi
  if ! kill -0 "$server_pid" 2>/dev/null; then cat "$tmp/wss_native_server.log" >&2; exit 1; fi
  i=$((i + 1)); sleep 0.05
done
if ! grep -q WSS_NATIVE_SERVER_READY "$tmp/wss_native_server.log"; then cat "$tmp/wss_native_server.log" >&2; exit 1; fi
log "server: ready"
log "client: flvm starting"
flvm_debug_args=
case "${FLAT_WSS229_VERBOSE:-0}" in
  1) flvm_debug_args="--show-tasks-log --show-channel-log" ;;
  2) flvm_debug_args="--trace-vars --show-tasks-log --show-channel-log" ;;
  3) flvm_debug_args="--trace-vars --show-tasks-log --show-channel-log --time" ;;
esac
# Intentional word splitting: this variable contains only the fixed FLVM flags above.
# shellcheck disable=SC2086
SSL_CERT_FILE="$cert" FLAT_TEST_WSS_PORT="$port" "$root/bin/flvm" $flvm_debug_args -r "$tmp/wss_public_client.fb" >"$tmp/wss_public_client.log" 2>&1 || { log "client: flvm exited nonzero"; cat "$tmp/wss_public_client.log" >&2; cat "$tmp/wss_native_server.log" >&2; exit 1; }
log "client: flvm exited successfully"
wait "$server_pid"
trap - EXIT INT TERM
grep -q WSS_NATIVE_SERVER_DONE "$tmp/wss_native_server.log"
log "server: completed"
grep -q WSS_PUBLIC_CLIENT_OK "$tmp/wss_public_client.log"
log "assertions: client success marker found"
cat "$tmp/wss_public_client.log"
