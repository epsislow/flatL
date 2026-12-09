#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
case "$(uname -s 2>/dev/null || echo unknown)" in
  MINGW*|MSYS*|CYGWIN*) echo "wss-public-e2e-ok (skipped on Windows shell)"; exit 0 ;;
esac
"$root/bin/flc" -o "$tmp/wss_public_e2e_server.fb" "$root/test/cases/flvm/227_wss_public_e2e/program.fl"
make -s TEST_BIN="$tmp/wss_public_e2e_client" test-wss-public-e2e
port=$("$tmp/wss_public_e2e_client" --pick-port)
FLAT_TEST_WSS_PORT="$port" "$root/bin/flvm" -r "$tmp/wss_public_e2e_server.fb" >"$tmp/wss_public_e2e_server.log" 2>&1 &
server_pid=$!
cleanup() {
  kill "$server_pid" 2>/dev/null || true
  wait "$server_pid" 2>/dev/null || true
}
trap cleanup EXIT INT TERM
i=0
while [ "$i" -lt 100 ]; do
  if grep -q 'WSS_PUBLIC_READY' "$tmp/wss_public_e2e_server.log" 2>/dev/null; then break; fi
  if ! kill -0 "$server_pid" 2>/dev/null; then
    cat "$tmp/wss_public_e2e_server.log" >&2
    exit 1
  fi
  i=$((i + 1))
  sleep 0.05
done
if ! grep -q 'WSS_PUBLIC_READY' "$tmp/wss_public_e2e_server.log"; then
  cat "$tmp/wss_public_e2e_server.log" >&2
  exit 1
fi
"$tmp/wss_public_e2e_client" "$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem" "$port"
wait "$server_pid"
trap - EXIT INT TERM
grep -q 'WSS_PUBLIC_DONE' "$tmp/wss_public_e2e_server.log"
echo "wss-public-e2e-suite-ok"
