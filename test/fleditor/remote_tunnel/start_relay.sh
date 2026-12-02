#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
RELAY="$REPO_ROOT/bin/flat-tunnel-relay"
CONFIG="$SCRIPT_DIR/relay.conf"

if [[ ! -x "$RELAY" ]]; then
  echo "Missing relay binary: $RELAY" >&2
  echo "Build it from the repository root with: make flat-tunnel-relay" >&2
  exit 1
fi

if ! "$RELAY" --config "$CONFIG" --check-config; then
  echo "Relay configuration validation failed." >&2
  exit 1
fi

echo "Starting local FLT1 relay at ws://127.0.0.1:18765"
echo "Test-only token: flatl-fleditor-local-test-only-526"
echo "Keep this terminal open. Press Ctrl+C to stop the relay."
exec "$RELAY" --config "$CONFIG"
