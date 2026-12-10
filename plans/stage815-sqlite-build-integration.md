# Stage 815 — SQLite build integration

## Scope

- Vendor the official SQLite 3.55.0 amalgamation in `external/sqlite/`.
- Add native Make options `dbsl` and `dbsl_compile`.
- Default to the bundled amalgamation (`dbsl=1 dbsl_compile=1`).
- Support a system SQLite development package through `pkg-config sqlite3`
  (`dbsl=1 dbsl_compile=0`).
- Allow disabling the SQLite dependency (`dbsl=0`).
- Keep SQLite out of the Emscripten/WASM build.

This stage only integrates the SQLite native dependency. It does not expose the
FlatL `dbsl` native API; that work follows in a later stage.

## Verification

- Bundled SQLite amalgamation compiled as a standalone object.
- A small in-memory SQLite smoke test prepared and executed a query and
  reported SQLite 3.55.0.
- System SQLite mode was checked through `pkg-config` and a smoke test; the
  installed system library reported 3.46.1.
- Make dry-runs confirmed the bundled, system-linked, and disabled source/link
  selections.
- A full `make flvm jwt=0` build was attempted but exceeded the available
  execution window; no full toolchain build or test-suite pass is claimed.
