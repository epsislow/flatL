# fleditor examples

Curated `.fl` samples shipped with the browser playground. Paths in the editor project are prefixed with `examples/` (e.g. `examples/hello.fl`).

| File | What it shows |
|------|----------------|
| `hello.fl` | Minimal `#main` + `io.outln` |
| `http_get.fl` | HTTPS `http.*` GET + `transportOk` / `statusOk` (CORS-friendly demo API) |
| `http_post.fl` | HTTPS `http.*` POST + `http.json` + asserts (same demo API) |
| `io_inln.fl` | `io.inln` prompt (modal stdin) |
| `use/main.fl` + `use/lib/helper.fl` | Multi-file `use "…" as #Prefix` |
| `native_list.fl` | `use native list` (static-linked in WASM) |
| `guard/while_dynamic.fl` | `while` with a runtime-built guard text STRING |
| `guard/truly_dynamic.fl` | `guard.truly` on concatenated comparison text |
| `enc/base64_roundtrip.fl` | `use native enc` — base64 encode/decode |
| `re/find_fields.fl` | `use native re` — `re.find` capture groups as LIST |
| `dbsl/memory_crud.fl` | SQLite in-memory database in browser WASM; prepared insert/query and explicit statement cleanup |
| `dbsl/project_database.fl` | File-backed SQLite database stored as an explicit FLEditor project asset in IndexedDB and preserved between Runs |
| `dbsl/bind_while_tasks.fl` | `binds` insert + `bind` on SELECT; `rowObj` + `while` print open tasks (`:memory:`) |
| `dbsl/row_scan.fl` | `dbsl.row` vs `rowObj`, then `while` + `row` to sum remaining values |
| `dbsl/binds_bulk_types.fl` | `dbsl.binds` with a LIST of typed parameters and read-back via `column` |
| `order_flow.fl` + `blocks/executor.fl` | User `def`, FlatL executor blocks, `math`/`str`, guards + `#or` (v0.4) |
| `native_executor_nested.fl` + `blocks/native-exec.fl` | Native executor, nested unique `def` calls and return propagation |
| `json_query_report.fl` | Parses JSON, filters product objects with JSON Query and serializes the result |
| `csv_object_roundtrip.fl` | Writes and reads CSV records using object headers and selected columns |
| `mem_resource_audit.fl` | Inspects CSV, VCX and HTTP resource IDs before and after cleanup |
| `io_capture_report.fl` | Redirects stdout into a STRING REF buffer and restores the terminal sink |
| `vcx_context.fl` | Isolated VCX storage, explicit value copies, context switching and cleanup |
| `vcx_schema_policy.fl` | Per-context dynamic schema whitelist with `vcx.dSchemaList()` |
| `guess_number/guess_number.fl` | stdin loop, relational guards (`<`/`>`), `math.calc`, score |
| `csv_reader/grid_row_build.fl` | `csv.next` + `L.push` → `t16[][]`, `call` + `str.to_num`, fără `getCells` |
| `bytes/binary_file_roundtrip.fl` | `bytes.read` / `bytes.write`, endianness, binary file write/read |
| `bytes/binary_random_record.fl` | `hash.randomBytes`, fixed-width fields and binary records |
| `task_channel/parallel_inventory.fl` | `task.spawn` / `task.wait`, shared inventory Channel, transaction lock/retry and worker states |
| `task_channel/transaction_rollback.fl` | Channel snapshot, `channel.revert()` and explicit commit with `channel.unlock()` |
| `task_channel/task_results.fl` | successful/failed child tasks, `task.state()` and `task.result()` |
| `task_channel/task_sleep.fl` | monotonic `task.sleep()` timers, zero-duration yield and cooperative task interleaving |
| `task_channel/mutex_counter.fl` | runtime-owned `sync.mx*` Mutex serializes updates to a shared Channel across child tasks |
| `task_channel/named_lock.fl` | runtime-wide `sync.nl*` Named Lock coordinates child tasks by a string name, without passing a numeric handle |
| `task_channel/resource_lock.fl` | `sync.rl*` atomically reserves a namespace and a list of typed resource keys across tasks |
| `task_channel/wait_group.fl` | `sync.wg*` registers task IDs, waits for terminal outcomes and reads the summary |
| `task_channel/once.fl` | `sync.ocRun()` executes one initializer block across concurrent tasks |
| `task_channel/atomic_counter.fl` | `sync.at*` provides a shared signed 64-bit atomic counter |
| `task_channel/sync_lifecycle.fl` | Composes the Phase I synchronization primitives in one cooperative runtime |
| `websocket_client_request_ack.fl` | browser WebSocket client with open-event gating, request IDs, ACK timeout/retry and close cleanup (connects to the native server example) |
| `virtual_tcp_echo_half_close.fl` | in-memory TCP echo using `sockets.tcp*`, `task.spawnFor`, stream accumulation and bidirectional half-close; works in FLEditor WASM without a gateway |
| `remote_tcp_echo_tunnel.fl` | real TCP echo through the FLT1 Remote Tunnel (requires relay, route and reachable echo server) |
| `remote_udp_echo_tunnel.fl` | real UDP request/reply through the FLT1 Remote Tunnel (requires relay, exact UDP route and reachable UDP echo server) |
| `tcp_server_client/main.fl` + `server.fl` + `client.fl` | paired TCP server and client modules; `main.fl` orchestrates both over the FLEditor in-memory virtual network, with request send ordered after synchronous virtual connect |
| `virtual_udp_request_reply.fl` | in-memory UDP request/reply using `sockets.udp*` and Channel; works in FLEditor WASM without a gateway |
| `native_only/raw_udp_server_reply.fl` + `native_only/raw_udp_client_request.fl` | native-runtime UDP request/reply source references; not runnable in browser WASM (see `native_only/README.md`) |
| `dbmar/*.fl` | MariaDB/MySQL teaching copies (`connect`, CRUD, binds, `rowObj`+`while`, MySQL DSN); **native `flvm` only** — see `dbmar/README.md`; not in WASM |
| `uibash/wasm_input_keys.fl` | UIBASH terminal key echo and quit (`q`); WASM/mobile-friendly input drain |
| `uibash/024_input_during_draw.fl` | UIBASH keys + `draw` callback while `task.sleep` runs (from test `024`) |
| `uibash/025_menu_redraw.fl` | UIBASH menu (`w`/`s`/`enter`/`q`) with `channel` + `writeAt` (from test `025`) |

**Reset project** reloads `main.fl` plus all files listed in `manifest.json`.

Task/Channel samples run through the FLEditor WASM cooperative runtime. They do not start an OS worker pool; the browser scheduler is single-threaded and cooperative. These are teaching samples, not the full `test/cases/` CI corpus.

### Imported-module event handlers

The paired `tcp_server_client` sample imports `server.fl` as `#srv_` and
`client.fl` as `#cli_`. Event-handler block references passed to
`task.spawnFor()` must use the imported, prefixed block labels (for example,
`#srv_onConnection` and `#cli_onReceive`), because `use ... as #Prefix` applies
the prefix to block labels as well as exported entry points. The examples smoke
check compiles this project and verifies these handler references resolve.

### Virtual TCP connect event timing

The in-memory FLEditor `sockets.tcpConnect()` creates the virtual peer and publishes
its `open` event synchronously before returning. Therefore the paired client sample
registers `receive` and `error` subscriptions after the call, then sends its first
request immediately; it must not wait for a late `open` subscription.


### Calling imported subroutines

The TCP sample uses `call #srv_start(state)`, `call #cli_start(state)` and the corresponding stop blocks. These blocks end with `return`, not `OK`: `return` resumes the caller, while `OK` terminates the current task. Event-handler entry blocks such as `#srv_onConnection` are independent tasks and therefore end with `OK`. The main sample briefly yields before cleanup so the final receive handlers can finish, then stops the server subscriptions/listener before closing the client socket.

| `task_lifecycle/cancel_task.fl` | Cancels one task execution without affecting its subscription or sibling tasks |
| `task_lifecycle/cancel_subscription.fl` | `task.cancelFor(subscriptionId)` stops future event dispatch and drains active handlers |
| `task_lifecycle/graceful_shutdown.fl` | `task.shutdown()` requests application-wide graceful shutdown |

| `memory_pool_footprint.fl` | staged STRING / LIST / OBJECT allocation and release workload for the FLEditor Memory monitor; inspect each printed phase in the timeline |

| `advanced/mq/worker_pool.fl` | Three competing Task workers consume messages from one MQ queue, inspect OBJECT payloads and ACK each delivery |
| `advanced/mq/publisher_subscribers.fl` | Broadcasts each event to three independent subscriber queues; each subscriber receives and ACKs both events |
| `advanced/mq/ack_nack_requeue.fl` | One worker NACKs with requeue and a different worker verifies the same message ID/payload before ACK |
| `advanced/mq/request_reply_correlation.fl` | Two concurrent callers route requests through a shared MQ worker queue, use bounded `mq.receiveUntil()` waits on dedicated reply queues, and verify correlation IDs |
| `advanced/mq/request_reply_timeout.fl` | Two concurrent callers receive correlated replies while a third caller with no responder exits cleanly when its `mq.receiveUntil()` deadline expires |
| `advanced/sync/parallel_processing.fl` | Four Task workers process independent batches; `sync.at*` aggregates completed work and `sync.wg*` joins the workers |
| `advanced/sync/resource_locking.fl` | Two concurrent inventory updates reserve overlapping product key sets atomically with `sync.rl*`; Channel protects shared stock values |
| `advanced/sync/parallel_pipeline.fl` | Three Task stages pass OBJECT jobs through bounded MQ queues; `sync.wg*` joins stages, `sync.at*` counts completions and Channel aggregates the final value |
| `advanced/mq_http/http_to_mq.fl` | Fetches a JSON job over HTTP, passes the OBJECT through MQ, and ACKs it in a Task using the cooperative browser runtime; configure the endpoint for CORS |

### SQLite / DBSl examples

The `dbsl/` samples require a FLEditor WASM build with `dbsl=1`. `memory_crud.fl` creates a transient `:memory:` database. `project_database.fl` opens the relative project path `fleditor-demo.sqlite`; FLEditor classifies the new database explicitly and persists its SQLite bytes in IndexedDB after each successful Run. The database is not inferred from its filename extension and is not an ordinary editable text file. `bind_while_tasks.fl`, `row_scan.fl`, and `binds_bulk_types.fl` add `while` loops, `bind` / `binds`, and `row` / `rowObj` patterns on `:memory:` SQLite.

### DBMAR (native only)

The `dbmar/` samples are teaching copies with literal DSN strings. They require **`make flvm dbmar=1`** and a reachable MariaDB/MySQL server (local Docker fixtures in `test/dbmar/`). They are **not** compiled into FLEditor WASM; for SQL in the browser use **`dbsl`** or an HTTP API.

### DBLM / LMDB example

| `dblm/21_practical_workflow.fl` + `dblm/products.jsonl` | End-to-end DBLM workflow: import JSONL, build READY indexes, execute a nested AND/OR query, save `EXPLAIN ANALYZE`, and demonstrate bulk delete, clear and reset |
| `dblm/22_map_size_options.fl` … `dblm/31_wait_resize.fl` | map size, query budgets, rebuild journal, `storageStats`, `mapGrow`, resize events (see `dblm/README.MD`) |
| `dblm/26_storage_stats.fl` | Compare online rebuild journal bytes with LMDB map capacity, file length, page extent, and the new `usedPercent` / `freePercent` capacity indicators |
| `dblm/27_map_grow.fl` | Safely grow a process-local shared LMDB map with `dblm.mapGrow()` and verify persistence after a successful write/reopen |
| `dblm/28_map_grow_modes.fl` | Use `dblm.mapGrow()` with immediate `noActivity` and bounded `wait` policies |
| `dblm/29_map_grow_force.fl` | Abort eligible process-local DBLM transactions and invalidate their transaction/cursor handles before growing the map |
| `dblm/30_resize_events.fl` | Subscribe to DBLM resize `started`/`finished`/`error` lifecycle events through `task.spawnFor()` and inspect the latest state with `dblm.resizeState()` |
| `dblm/31_wait_resize.fl` | Wait for the active DBLM resize through the scheduler, with a bounded timeout and no worker-thread blocking |

This sample requires a FLEditor WASM build with `dblm=1`. DBLM uses LMDB in
WASM, but LMDB environment directories are not currently persisted/exported as
IndexedDB project assets; see `dblm/README.MD` for the runtime-storage caveat.
