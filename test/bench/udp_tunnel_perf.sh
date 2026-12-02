#!/bin/sh
# Native in-process UDP Remote Tunnel adapter benchmark; no network dependency.
set -eu
ROOT="${1:?repo root}"
TMP="${TMPDIR:-/tmp}/flatl_udp_tunnel_perf_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
make -s -C "$ROOT" test-tunnel-runtime-udp-perf TEST_BIN="$TMP/udp_tunnel_perf"
"$TMP/udp_tunnel_perf"
