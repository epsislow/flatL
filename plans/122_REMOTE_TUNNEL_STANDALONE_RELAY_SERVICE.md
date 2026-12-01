# Plan 122 — Standalone Remote Tunnel relay service

## Goal

Package the existing authenticated FLT1 native WebSocket relay and TCP/UDP
bridge as an independently runnable POSIX service with a validated bounded
configuration and documented lifecycle.

## Delivered in archive 512

- Added `make flat-tunnel-relay` and `bin/flat-tunnel-relay`.
- Added strict `key = value` configuration parsing, bounded numeric values,
  repeatable exact `allow_host` and `allow_port` rules, and rejection of unknown
  or malformed settings.
- Required POSIX config-file permissions of 0600 or stricter because the file
  contains a shared bearer token; token length is 16..256 bytes.
- Added `--help`, `--version`, and `--config FILE --check-config`.
- Composed `FlatTunnelWsRelay`, `FlatTunnelTcpBridge` and
  `FlatTunnelDestinationPolicy` in one foreground process.
- Added constant-time shared-token verification and per-operation policy gates
  for TCP_OPEN, TCP_LISTEN and UDP_BIND.
- Added configuration for peer/frame/queue limits, TCP buffers and windows,
  TCP listener/accepted-socket limits, UDP socket/datagram limits and optional
  UDP asynchronous DNS workers.
- Added SIGINT/SIGTERM graceful cleanup and SIGUSR1 sanitized resource stats.
- Added a loopback example config, operator documentation and updated the
  operations guide and documentation index.
- Added `flvm#166` for build/version/config validation, secret-file permission
  rejection, invalid-key rejection, loopback listener startup and graceful
  shutdown.

## Explicit limitations

- POSIX only; no Windows service integration.
- Plain WebSocket only; TLS must terminate at a trusted reverse proxy.
- Static per-tenant bearer tokens are now supported by plan 123. Runtime token
  rotation/revocation and external identity-provider integration remain open.
- No HTTP health endpoint or daemonization; process supervision and SIGUSR1
  statistics are provided.
- FLEditor Remote Tunnel settings and Connect/Disconnect remain separate work.

## Validation — archive 512

- `make -j2 all`: PASS (includes the standalone relay target on POSIX).
- `bin/run_tests 'flvm[141-166]' -v -e`: 26/26 PASS.
- `make docs`: PASS, 78 sections.
- `make fleditor-smoke`: PASS.
- `make fleditor-examples-smoke`: PASS, 35 examples.
- `bin/flat-tunnel-relay --version`: PASS.
- `bin/flat-tunnel-relay --config examples/remote_tunnel/relay.conf.example --check-config`: PASS.
- `flvm#166`: PASS, including ephemeral loopback listener startup and SIGTERM
  cleanup.
