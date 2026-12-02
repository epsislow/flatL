#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if ! command -v node >/dev/null 2>&1; then
  echo "Node.js is required. Install it in Termux with: pkg install nodejs" >&2
  exit 1
fi

export FLAT_TUNNEL_ECHO_HOST="${FLAT_TUNNEL_ECHO_HOST:-127.0.0.1}"
export FLAT_TUNNEL_ECHO_PORT="${FLAT_TUNNEL_ECHO_PORT:-8000}"

echo "Starting TCP echo server on ${FLAT_TUNNEL_ECHO_HOST}:${FLAT_TUNNEL_ECHO_PORT}"
echo "Keep this terminal open. Press Ctrl+C to stop the server."
exec node "$SCRIPT_DIR/tcp_echo_server.js"
