# HTTP transport smoke (standalone)

This directory contains a **standalone C transport test**, not the FlatL VM suite.
Run `bin/run_tests http[33] -v` (or `make test-http-transport`). The case uses
Node.js to start a loopback HTTP server and compile/run the C probe; it verifies
success/404/500 without internet. Node.js, libcurl development headers and a C
compiler are required.

## Layout

| Path | Role |
|------|------|
| `include/flat_http_transport.h` | request/response interface |
| `src/http/flat_http_curl.c` | native libcurl transport (+ `FLAT_HTTP_MOCK_FILE` fixtures) |
| `src/http/flat_http_fetch.c` | WASM/browser Fetch + Asyncify |
| `src/lib/mod_http.c` | FlatL `http.*` natives (resource IDs; optional — `use native http`) |
| `doc_src/natives/http.md` | public API docs |
| `test/cases/http/` | VM cases via `bin/run_tests` (mock fixtures) |

## Native vs WASM

- **Native** (`flvm` / `flatl`): links **libcurl** (`pkg-config libcurl` or `-lcurl`) unless built with `http=0`. Calls `curl_global_init` once on first real (non-mock) request.
- **WASM / fleditor**: no curl; uses the browser Fetch API (unless `make fleditor-wasm http=0`). Request bodies are passed as raw heap bytes (binary-safe). Browser CORS and mixed-content rules still apply. Fleditor **Settings → HTTP → Cross-origin requests** (default ON) can refuse cross-origin URLs before `fetch`; it never bypasses CORS.
- **Multipart builder:** `addPart` / `addFilePart` / `removePart` / `resetParts` / `partsLoad` / `partsMax` / `partInfo` (see `doc_src/natives/http.md`).
- **Feature probe**: `flvm --mods` / `flc --mods` / `flatl --mods` / WASM `flat_wasm_mods()` list built modules. Cases under `test/cases/http/` set `mods = "http"` so `run_tests` skips them on an `http=0` toolchain.

## Mock fixtures

For VM tests, `run_tests` sets `FLAT_HTTP_MOCK_FILE` to a case TOML with `[http.mock]`
(`method`, `path`, `status`, `headers` / `header_*`, `body` / `body_file`, `error` / `error_code`, `show_request_body`).
`show_request_body = true` makes the mock response body equal the request body passed to the transport.

## Not covered here

- Live TLS / public network integration
- Browser CORS / fleditor end-to-end HTTP smoke
- Asynchronous FlatL HTTP API (sync only today)
