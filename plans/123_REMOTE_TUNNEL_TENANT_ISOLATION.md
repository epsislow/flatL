# Plan 123 — Remote Tunnel tenant authentication and destination isolation

## Goal

Allow one standalone relay process to serve multiple independently authenticated
tenants without sharing destination permissions or exceeding bounded per-tenant
peer admission.

## Delivered in archive 513

- Added `FlatTunnelWsRelayCallbacks.verify_auth_peer`, an optional identity-aware
  authentication callback receiving the stable peer ID. It supersedes the legacy
  verifier when present; the legacy callback remains compatible.
- Added standalone relay `tenant = id|token|exact-host|first-last-port` records.
- Supports up to 32 tenants, 32 rules per tenant and 16 concurrent peers per
  tenant; total peers remain bounded by the relay's global `max_peers`.
- Requires unique bearer tokens and consistent token values for repeated rules
  belonging to one tenant. Legacy `auth_token` mode cannot be mixed with tenants.
- Binds successful authentication to the peer ID and clears the identity on
  peer close.
- Checks each requested destination against an exact host/port pair for the
  authenticated tenant before applying the common destination/IP policy.
- Keeps destination rules pair-specific; a host allowed on one port is not
  implicitly granted every other port configured for that tenant.
- Added `flvm#167` config validation for multi-tenant records, duplicate-token
  rejection and legacy/tenant mode exclusivity.
- Updated relay service and operations documentation.

## Explicit limitations

- Tokens and tenant rules are static for the process lifetime; runtime token
  rotation/revocation without restart is not yet implemented.
- No external identity provider, per-tenant byte-rate quota or tenant-specific
  WebSocket Origin policy. Enforce Origin at the trusted TLS reverse proxy.
- TLS remains delegated to a trusted reverse proxy.
- `flvm#156` is present in the supplied archive's case catalog but its referenced
  `tunnel_ws_relay_test.c` source is absent, so that pre-existing test cannot run
  from the supplied source archive. Do not treat it as a pass.

## Validation — archive 513

- `make -j2 all`: PASS.
- Standalone relay compiled with `-Wall -Wextra -Werror`: PASS.
- `flvm[141-155]`: 15/15 PASS.
- `flvm[157-167]`: 11/11 PASS.
- `make docs`: PASS, 79 sections.
- `make fleditor-smoke`: PASS.
- `make fleditor-examples-smoke`: PASS, 35 examples.
- ZIP integrity: PASS.
- `flvm#156` is not counted: its case file references a C test source missing from
  the supplied 512 archive; the same missing-file failure is present before any
  513 code changes.
