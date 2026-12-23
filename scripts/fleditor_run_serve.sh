#!/bin/sh
# Start fleditor static server: prefer Linux node, else Windows node.exe via wslpath (WSL1).
set -u

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
SERVE_JS="$ROOT/docs/fleditor_site/node/serve.js"
PORT=${1:-8765}
HOST=${2:-127.0.0.1}

if [ ! -f "$SERVE_JS" ]; then
  echo "fleditor: missing $SERVE_JS" >&2
  exit 1
fi

try_linux() {
  c=$1
  [ -n "$c" ] || return 1
  [ -x "$c" ] || [ -f "$c" ] || return 1
  if ! "$c" --version >/dev/null 2>&1; then
    return 1
  fi
  exec "$c" "$SERVE_JS" "$PORT" "$HOST"
}

# Termux has a native Linux/Android Node under $PREFIX/bin; prefer it before WSL fallback logic.
if [ -n "${TERMUX_VERSION:-}" ] || { [ -n "${PREFIX:-}" ] && case "$PREFIX" in */com.termux/*) true ;; *) false ;; esac; }; then
  TERMUX_NODE="${PREFIX:-/data/data/com.termux/files/usr}/bin/node"
  if [ -x "$TERMUX_NODE" ] && "$TERMUX_NODE" --version >/dev/null 2>&1; then
    exec "$TERMUX_NODE" "$SERVE_JS" "$PORT" "$HOST"
  fi
fi

LINUX=$(sh "$ROOT/scripts/fleditor_linux_node.sh" 2>/dev/null || true)
if try_linux "$LINUX"; then
  : # exec above
fi

for c in /usr/bin/node /usr/bin/nodejs; do
  if try_linux "$c"; then
    :
  fi
done

find_win_node() {
  # PATH only — no hardcoded Program Files probes.
  if command -v node.exe >/dev/null 2>&1; then
    command -v node.exe
    return 0
  fi
  if command -v node >/dev/null 2>&1; then
    command -v node
    return 0
  fi
  w=$(cmd //c "where node" 2>/dev/null | tr -d '\r' | head -n1)
  if [ -n "$w" ]; then
    printf '%s\n' "$w"
    return 0
  fi
  return 1
}

WIN_NODE=$(find_win_node || true)
if [ -n "$WIN_NODE" ]; then
  if ! command -v wslpath >/dev/null 2>&1; then
    echo "fleditor: wslpath required for Windows Node fallback" >&2
    exit 1
  fi
  WIN_SERVE=$(wslpath -w "$SERVE_JS")
  exec "$WIN_NODE" "$WIN_SERVE" "$PORT" "$HOST"
fi

cat >&2 <<'EOF'
fleditor: no working Node found.

  WSL1: Ubuntu nodejs (/usr/bin/node) often fails with "Exec format error".
  Options:
    nvm install --lts   # native Linux Node in WSL
    or ensure Windows Node is at: C:\Program Files\nodejs\node.exe

  make fleditor-node-check
EOF
exit 1
