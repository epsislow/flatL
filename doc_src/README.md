# flatL documentation (sources)

**Language:** all files under **`doc_src/`** (and the root [README.md](../README.md), [test/README.md](../test/README.md)) must be written in **English**. Source code and comments are **English** too. Cursor **plans** under [`.cursor/plans/`](../.cursor/plans/) may use Romanian.

**Offline browser docs:** from the repo root, run **`make docs`**, then open via **`make fleditor-serve`** → `http://127.0.0.1:8765/doc_site/` (output in **`docs/doc_site/`**). The table of contents is driven by **[index.json](./index.json)** — add a section there when you add a new normative doc page.

**Strict types (T0):** [STRICT_TYPES.md](./STRICT_TYPES.md) (overview) · [TYPED_BIND.md](./TYPED_BIND.md) (normative draft) · tests `test/cases/types_t0/`.

**Worker-mode native modules:** [NATIVE_THREAD_CAPABILITIES.md](./NATIVE_THREAD_CAPABILITIES.md) defines plugin capability declarations, conservative admission policy, and per-module invocation gates.

**Browser playground (fleditor):** see **[FLEDITOR.md](./FLEDITOR.md)** — site in **`docs/fleditor_site/`**; full stack rebuild: **`make rebuild`** (includes **`make fleditor-wasm`**).

**GitHub Pages:** publish folder **`docs/`** on branch `main` (see FLEDITOR.md).

- [Native FFI](natives/ffi.md) — native shared-library loading, explicit C ABI signatures/calls, asynchronous `void` callbacks, handle lifecycle, pointer ownership, and ELF symbol discovery.

- [Native math_gpu](natives/math_gpu.md) — optional Vulkan GPU `calc` / `calc_list` (aggregates, `filter`); build with `math_gpu=1`.

- [Runtime WebSocket registry](RUNTIME_WEBSOCKET_REGISTRY.md)

- [Tunnel Gateway Protocol](TUNNEL_GATEWAY_PROTOCOL.md)

- [Remote Tunnel UDP bridge](TUNNEL_UDP_BRIDGE.md) — bounded UDP_BIND/UDP_DATAGRAM forwarding, policy, datagram boundaries and backpressure.

- [FLJ1 binary JSON accessors](FLJ1_BINARY_ACCESSORS.md) — validated zero-copy traversal of FLJ1 buffers; DBLM path operations use a format-independent public API.

- [DBLM JSON_QUERY over FLJ1](FLJ1_JSON_QUERY.md) — direct JSON_QUERY evaluation against FLJ1 records.

- [DBLM secondary indexes over FLJ1](FLJ1_JSON_SECONDARY_INDEXES.md) — zero-copy path extraction for live index maintenance, build/rebuild, and integrity checks.
- [DBLM get() JSON text boundary](FLJ1_JSON_GET.md) — format-1 `dblm.get()` decodes FLJ1 and preserves the public JSON-text return type.
