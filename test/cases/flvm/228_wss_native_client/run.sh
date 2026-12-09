#!/bin/sh
set -eu
root=$1
tmp=$2
cd "$root"
case "$(uname -s 2>/dev/null || echo unknown)" in
  MINGW*|MSYS*|CYGWIN*) echo "wss-native-client-ok (skipped on Windows shell)"; exit 0 ;;
esac
make -s TEST_BIN="$tmp/wss_native_client_test" test-wss-native-client
"$tmp/wss_native_client_test" "$root/test/cases/tls/001_memory_bio_foundation/server-cert.pem" "$root/test/cases/tls/001_memory_bio_foundation/server-key.pem"
