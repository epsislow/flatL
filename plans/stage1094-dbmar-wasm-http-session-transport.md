# Stage 1094 – DBMAR WASM HTTP transport and Bridge session

## Goal

Create the first independent C-side building block for the browser/WASM DBMAR connector. It uses the existing `flat_http_perform()` browser Fetch transport and the existing DBMAR Bridge `POST /v1` protocol. It does not link MariaDB Connector/C into WASM and does not change the Native DBMAR backend.

## Decisions retained

- Native DBMAR remains unchanged; WASM gets a separate implementation.
- Browser/WASM talks HTTP/JSON to DBMAR Bridge; Bridge owns the real Connector/C connection to MariaDB/MySQL.
- `hello` creates a Bridge session. Every subsequent operation carries that session. `logout` releases it.
- The Bridge URL is configured as a base URL; the connector appends `/v1`.
- Authentication uses `Authorization: Bearer <token>`.
- No automatic fallback from WASM to Native.
- The public FlatL DBMAR API and module registration are deliberately deferred to Stage 1095/1096.

## Stage 1094 implementation

- Added `include/flat_dbmar_wasm.h` and `src/lib/flat_dbmar_wasm.c`.
- Added `flat_dbmar_wasm.c` to the WASM HTTP source set in `Makefile.wasm`.
- Connector supports client creation, authenticated `hello`, extraction and retention of the 32-hex session id, generic JSON operation calls with automatic session injection, HTTP/Bridge error propagation, and best-effort `logout` on destroy.
- Response bodies are returned to the caller as owned JSON strings; higher-level DBMAR value conversion and local handle tables are not part of this stage.

## Constraints / follow-up

- Stage 1095 must add WASM module registration and configuration lookup for `DBMAR_BRIDGE_URL` and `DBMAR_TOKEN` (including agreed aliases/fallbacks from existing FLEditor settings).
- Stage 1096 must map local connection/statement handles to Bridge 64-bit ids and implement the complete FlatL DBMAR API.
- Bridge `logout` may reject while resources remain active; Stage 1096 cleanup must finalize statements and close connections before logout.
- Synchronous DBMAR semantics depend on the existing Asyncify-enabled `flat_http_perform()` path.
- Browser CORS and Bridge availability remain runtime requirements.

## Validation

No Emscripten compiler is assumed available in the development environment. The WASM build and browser integration must be validated in the user's Termux/Emscripten environment. This stage is a transport/session layer, not a complete `use native dbmar` implementation.
