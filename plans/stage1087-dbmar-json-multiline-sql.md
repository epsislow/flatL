# Stage1087 – DBMAR JSON multiline SQL decoding

## Scope
Fix JSON string decoding in the DBMAR bridge so escaped SQL whitespace (`\\n`, `\\r`, `\\t`) is accepted after decoding. Literal unescaped JSON control bytes remain rejected.

## Root cause
Browser `JSON.stringify()` encodes textarea line breaks as JSON escapes. `json_string()` decoded `\\n` to a newline and then rejected the decoded byte with the generic `< 0x20` check, causing `missing-sql` for multiline textarea content.

## Changes
- `test/dbmar/bridge_server.c`: reject literal control bytes, but allow escaped newline, carriage return and tab.
- `test/dbmar/test_bridge_live.sh`: add a regression check sending two SQL statements separated by an escaped JSON newline and verify both result sets.

## Validation
The source-level patch was inspected. A local bridge rebuild in the artifact environment could not complete because the bundled Connector/C generated header `mariadb_version.h` is absent. Run `make bin/dbmar_bridge_server dbmar=1 dbmar_compile=1` in the configured Termux build environment, followed by `make test-dbmar-bridge-live dbmar=1 dbmar_compile=0`.
