#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
# FLAT_RUNTIME_VERBOSE: 0=off, 1=task/channel events, 2=opcode+vars, 3=opcode+vars+timing.
log() {
  case "${FLAT_RUNTIME_VERBOSE:-0}" in
    0|"") ;;
    *) printf '[wss229-shell] %s\n' "$1" >&2 ;;
  esac
}
diagnostic() {
  printf '[wss229-error] %s\n' "$1" >&2
}
case "$(uname -s 2>/dev/null || echo unknown)" in
  MINGW*|MSYS*|CYGWIN*) echo "WSS_PUBLIC_CLIENT_OK (skipped on Windows shell)"; exit 0 ;;
esac
cert="$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem"
key="$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
fb_src="$root/test/cases/flvm/229_wss_public_client_e2e/program.fl"
# Compile into per-run tmp (not bin/test-fb): rebuilding flc wipes the shared
# test bytecode cache while long exec tests may still be running in parallel.
fb="$tmp/program.fb"
log "bytecode: compiling for this run"
if ! "$root/bin/flc" -o "$fb" "$fb_src"; then
  diagnostic "flc failed for $fb_src"
  exit 1
fi
log "bytecode: ready"
cc_rel=$(make -s print-test-wss-native-client-bin)
cc_bin="$root/$cc_rel"
if [ "${FLAT_RUN_TESTS_NO_CC_CACHE:-0}" = "1" ]; then
  make -s -B TEST_BIN="$cc_rel" test-wss-native-client
else
  make -s TEST_BIN="$cc_rel" test-wss-native-client
fi
log "build: native WSS server helper ready"
if ! port=$("$cc_bin" --pick-port); then
  diagnostic "native server helper could not allocate a loopback port"
  exit 1
fi
log "server: selected port $port"
"$cc_bin" --server-ping "$cert" "$key" "$port" >"$tmp/wss_native_server.log" 2>&1 &
server_pid=$!
cleanup() { kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; }
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do
  if grep -q WSS_NATIVE_SERVER_READY "$tmp/wss_native_server.log" 2>/dev/null; then break; fi
  if ! kill -0 "$server_pid" 2>/dev/null; then cat "$tmp/wss_native_server.log" >&2; exit 1; fi
  i=$((i + 1)); sleep 0.05
done
if ! grep -q WSS_NATIVE_SERVER_READY "$tmp/wss_native_server.log"; then
  diagnostic "native server did not become ready within 5 seconds"
  cat "$tmp/wss_native_server.log" >&2
  exit 1
fi
log "server: ready"
log "client: flvm starting"
flvm_debug_args=
case "${FLAT_RUNTIME_VERBOSE:-0}" in
  1) flvm_debug_args="--show-tasks-log --show-channel-log" ;;
  2) flvm_debug_args="--trace-vars --show-tasks-log --show-channel-log" ;;
  3) flvm_debug_args="--trace-vars --show-tasks-log --show-channel-log --time" ;;
esac
# Intentional word splitting: this variable contains only the fixed FLVM flags above.
# shellcheck disable=SC2086
SSL_CERT_FILE="$cert" FLAT_TEST_WSS_PORT="$port" "$root/bin/flvm" $flvm_debug_args -r "$fb" >"$tmp/wss_public_client.log" 2>&1 || { log "client: flvm exited nonzero"; cat "$tmp/wss_public_client.log" >&2; cat "$tmp/wss_native_server.log" >&2; exit 1; }
log "client: flvm exited successfully"
set +e
wait "$server_pid"
server_rc=$?
set -e
trap - EXIT INT TERM
if [ "$server_rc" -ne 0 ]; then
  diagnostic "native server exited with status $server_rc"
  cat "$tmp/wss_native_server.log" >&2
  cat "$tmp/wss_public_client.log" >&2
  exit 1
fi
if ! grep -q WSS_NATIVE_SERVER_DONE "$tmp/wss_native_server.log"; then
  diagnostic "native server exited without its completion marker"
  cat "$tmp/wss_native_server.log" >&2
  cat "$tmp/wss_public_client.log" >&2
  exit 1
fi
log "server: completed"
if ! grep -q WSS_PUBLIC_CLIENT_OK "$tmp/wss_public_client.log"; then
  diagnostic "FLVM exited successfully but did not emit WSS_PUBLIC_CLIENT_OK"
  cat "$tmp/wss_public_client.log" >&2
  cat "$tmp/wss_native_server.log" >&2
  exit 1
fi
log "assertions: client success marker found"
cat "$tmp/wss_public_client.log"
