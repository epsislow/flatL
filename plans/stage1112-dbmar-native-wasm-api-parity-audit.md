# Stage1112 — DBMAR Native/WASM API parity audit

## Scope

Audit the shared `FlatDbmarBackendOps` contract and close a confirmed scalar-bind
serialization mismatch. Do not change the Native Connector/C backend, Bridge
protocol semantics, transaction behavior, or FLEditor settings.

## Shared backend operations reviewed

| Operation | Native backend | WASM backend | Audit result |
|---|---|---|---|
| open / close | Connector/C runtime | Bridge connection handle | Same backend contract; transport-specific errors |
| exec | Native SQL execution | Bridge `exec` | Same operation; Bridge owns remote connection |
| prepare / bind / step / finalize | Native prepared statement | Bridge prepared statement | Same operation family; scalar values serialized as JSON |
| column / columnCount / columnName(s) | Native metadata | Bridge metadata | Same exposed operation family |
| row / rowObj | Native row conversion | Bridge row conversion | Same exposed operation family |
| affectedRows / lastInsertId | Native unsigned 64-bit counters | Bridge returns decimal strings | WASM parses decimal strings to preserve integer precision |

## Confirmed mismatch and correction

`flat_dbmar_backend_wasm.c:w_bind()` previously serialized every value into a
fixed 65,536-byte temporary buffer. Native bind accepts string values held by
the Flat string pool (up to the pool's per-chunk limit), so sufficiently large
scalar strings failed only on WASM before reaching the Bridge.

WASM bind now sizes the JSON buffer from the scalar string length, accounting
for the maximum six-byte JSON escape expansion per input byte, with overflow
checking. Non-string scalar values retain a small fixed minimum buffer. The
existing scalar-only contract remains unchanged; collection/file values are
not newly enabled.

A typed-backend regression case binds a 70,000-byte string and verifies that
the generated Bridge request is larger than the former 64 KiB ceiling.

## Explicitly not changed

- Native DBMAR runtime and Connector/C behavior.
- Bridge protocol or SQL semantics.
- Numeric bind conversion rules.
- Transactions, reconnect/retry, TTL, or heartbeat.
- FLEditor settings and documentation introduced in Stage1111.

## Validation

The host typed API test source includes the large-string regression. Full
Termux validation remains required for the native and browser-WASM builds and
all MJS suites.
