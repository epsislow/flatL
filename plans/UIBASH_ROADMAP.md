# UIBASH — Terminal UI Framework Roadmap

## Status

**UIB1-v19 connects dirty buffered terminal output to the existing runtime scheduler: output is flushed automatically on an eligible redraw frame, using the configured per-session interval (zero/default = 1000 ms). Widget/application draw callbacks and the render manager remain pending.**

This roadmap records the architecture and decisions agreed so far. Implementation must proceed in small, independently testable archive iterations. Do not treat proposed APIs or unresolved items as approved contracts unless marked below.

## 1. Goals

- Add an optional FlatL native module named `uibash` for terminal text user interfaces.
- Reuse the existing FlatL task scheduler and User Defined Events (UDE) infrastructure; do not introduce a parallel task/event system.
- Support Linux/Android Termux terminals first, with an architecture that can later use the FLEditor xterm.js terminal host.
- Keep terminal input, rendering, widget lifecycle, focus and Z-order internally coordinated. Application code should register handlers and use widgets rather than implement a terminal loop or per-widget draw/key loops.
- V1 is keyboard-only. Mouse/touch support is deferred to V2.

## 2. Architecture

### 2.1 Terminal core

The low-level terminal loop is internal. It owns terminal lifecycle, input acquisition, key decoding/buffering, output batching, terminal dimensions and redraw scheduling.

Conceptual lifecycle points:

- `TerminalLoopStarted`
- `TerminalDraw`
- `TerminalHandleKey`

These are internal execution zones, not necessarily public FlatL event names or APIs.

### 2.2 Draw and input paths

The same registered widget instances participate in two independent paths:

- `TerminalDraw`: registered widget draw operations plus the application draw task where configured.
- `TerminalHandleKey`: registered widget key handlers plus application key handlers.

A widget is an active component with both rendering and input behavior where appropriate. Widgets must not require the application to call them from a `draw` function and separately implement their key processing.

### 2.3 Existing UDE integration

`uibash.on(...)` should create and manage the required topic/subscription internally. Reuse existing `task.createTopic`, `task.createEvent`, `task.spawnFor`, `task.emit` and their established queue/execution semantics where applicable. Do not expose internal topic IDs as a requirement for ordinary UIBASH use.

Verify exact signatures and lifecycle semantics against the current `task_ude` implementation during UIB1 implementation; this roadmap is not a substitute for source audit.

### 2.4 Render manager

- The render manager invokes the registered draw operations, including the application's `draw` handler when one is registered.
- Widget/application invalidations are coalesced: multiple changes before the next eligible render produce one redraw.
- The redraw interval is configured by the user for the terminal session. The render manager must use that configured interval; it must not substitute an independent hard-coded refresh cadence.
- The first dirty frame is eligible immediately. After a completed frame, another frame is eligible only when the configured interval has elapsed; repeated invalidations during that interval coalesce.
- An invalidation arriving while a draw is in progress remains pending for the next eligible frame.
- Input delivery must not be throttled by the redraw interval.
- Output should be batched during the redraw and flushed as part of that redraw, not by an independent periodic output timer. (UIB1-v19 connects the existing output buffer to the runtime's existing scheduler pump; widget/application draw callbacks are still pending.)

### 2.5 Widget registry and lifecycle

Each widget is an independently registered instance with a stable numeric ID. Its registration connects its draw and input behavior to the relevant internal paths.

- All registered widgets are drawn; unfocused widgets remain visible and are styled in a muted/grey appearance.
- The focused widget is visually emphasized with brighter text/colours.
- A widget that produces its final result is automatically removed unless its widget contract explicitly provides persistent behavior.
- Persistent widgets such as `wxTable` remain until explicitly removed.
- Removing a widget unregisters its draw/input participation and updates focus and Z-order state.

### 2.6 Focus

Focus and Z-order are independent.

- The newest widget registration receives focus by default.
- `uibash.wxFocus(wxId)` explicitly changes focus without changing drawing order.
- When the focused widget is removed, restore the previous still-valid focus where possible; otherwise choose a deterministic remaining widget.
- V1 has no mouse/touch focus. Application code can change focus with `wxFocus`.

### 2.7 Z-order

Z-order controls drawing order only; it does not change focus.

- Z-order values are consecutive integers `1..N`.
- `1` is drawn first (back); `N` is drawn last (front).
- New widgets are appended at the front of the drawing order unless implementation/design refinement specifies otherwise.
- Removal compacts the sequence so there are no gaps.

V1.5 additions:

```flat
uibash.wxOrderSet(wxId, position)
uibash.wxOrderSwitch(wxId1, wxId2)
```

`wxOrderSet` moves one widget to a target position and shifts the intervening widgets while preserving a consecutive `1..N` sequence. `wxOrderSwitch` exchanges the two widgets' positions. Neither operation changes focus.

### 2.8 Terminal backends

- Native Linux/Android: terminal mode management, nonblocking/poll-based input, terminal size detection and ANSI/VT output.
- FLEditor/WASM: xterm.js remains the terminal emulator; the host forwards input/resize and consumes ANSI output. Do not implement a second terminal emulator or glyph renderer inside FlatL.
- Public API and widget semantics should be shared; host-specific mechanics remain internal.

## UIBASH test-output convention

Successful UIBASH functional regression cases should not emit per-test success
text or replay captured output. Keep `bin/run_tests` unchanged; its progress
markers and summary remain the runner's responsibility. Failure diagnostics
should remain available. Performance tests and benchmarks may emit successful
measurements and reports.

## 3. Agreed public API direction

The following is the current API direction, not yet a finalized signature contract:

```flat
termId = uibash.createTerm({ withWx: 1 })
uibash.on(termId, 'key', #handleKey, termId, uiFlags)
uibash.enter(termId)
uibash.wait(termId)
uibash.exit(termId)
uibash.stop(termId)

wxId = uibash.wxConfirm(...)
wxId = uibash.wxChoice(...)
wxId = uibash.wxTable(...)
uibash.wxFocus(wxId)
uibash.wxRemove(wxId)
```

The `withWx` option enables the widget framework for the terminal session. Exact `createTerm` return/lifecycle semantics, `on` event signatures, and the callback result contract must be finalized before implementation.

Widget callback examples:

```flat
uibash.wxConfirm(x, y, 'You want to quit?', '#quitYes', '#quitNo', 'style1')
```

A terminal confirm is text-oriented, for example:

```text
[ You want to quit? ]
[ y/n: _ ]
```

Do not assume graphical cards, browser layout, or mouse interaction in V1.

## 4. Version families and archive naming

Use separate UIB families for major subsystems and versioned snapshots within each family:

- `UIB1-vN`: terminal core, lifecycle, input/output backend and redraw foundation.
- `UIB2-vN`: widget registry, internal draw/input integration, lifecycle and focus.
- `UIB3-vN`: first interactive widgets (`wxConfirm`, `wxChoice`) and callback/result semantics.
- `UIB4-vN`: persistent/data widgets, starting with `wxTable`, explicit removal and practical navigation.
- `UIB5-vN`: styling, layout, widget composition and additional terminal controls.
- `UIB6-vN`: host parity, hardening, portability and broader integration/validation (including xterm.js where scheduled).

These are planning buckets, not a requirement to finish every family before beginning design work in another. Each archive is named `<family>-v<iteration>`, for example `UIB1-v1.zip`, `UIB1-v2.zip`, `UIB2-v1.zip`. Iteration numbers increase monotonically within each family; never overwrite or reuse an earlier archive identifier. If an already-reserved iteration number is chosen (for example `UIB2-v3`), preserve that numbering and do not silently renumber it.

Each archive should be a complete source snapshot based on the immediately preceding agreed baseline, with a short change note and validation results. The roadmap remains in `plans/` and is updated as decisions or implementation status change.

## 5. Implementation checkpoints

### UIB1-v1 — Core boundary and integration audit

Completed as a documentation/test-layout checkpoint. See `plans/UIB1-v1_CORE_BOUNDARY.md`. The audit confirms the existing optional native-module pattern, the available task/UDE primitives, the distinction between line-oriented `io.in*` and interactive terminal input, and the current FLEditor xterm.js host path. It reserves `test/cases/uibash/` and `test/cases/uibash_wasm/`; executable cases are added with the behaviors they test. No runtime code or public UIBASH API is introduced in UIB1-v1.

### UIB1-v2 — Optional module and minimal Core/session skeleton

Implemented in this checkpoint:

- Added the `uibash` build switch (`uibash=1` by default; `uibash=0` omits it) to both native and WASM build configurations.
- Registered `uibash` as a built native module when enabled.
- Added a host-neutral internal Core object and session registry. Session IDs are positive, monotonically increasing, and not reused within one Core.
- Added deterministic session create/destroy, existence and count operations. Destroying an unknown/previously destroyed ID fails without changing state. Destroying the Core releases all remaining session storage.
- Added the first executable test in `test/cases/uibash/001_core_session/`.

The Core registry is caller-owned and not internally synchronized; its owner must serialize access. No public FlatL `uibash.*` functions are exposed yet. No terminal acquisition, raw mode, key decoding, redraw scheduling, widgets, or FLEditor bridge changes are included.

Validation is recorded in `plans/UIB1-v2_CHANGELOG.md`.

### UIB1-v19 — Runtime redraw pump for buffered terminal output

Implemented:

- Appending terminal output now invalidates the session's redraw generation.
- The existing runtime scheduler pump claims eligible dirty frames and flushes the session output buffer without introducing a timer or thread.
- The first dirty frame is eligible immediately; subsequent frames respect the configured interval (`0` means 1000 ms, positive values are exact).
- A backpressured/partially written output queue remains pending and is retried on a later eligible frame. Input polling remains independent and continues to use the existing pump.
- Added `019_runtime_redraw_pump`, a PTY/runtime integration regression covering automatic flush and interval throttling.

Not included: application/widget draw callbacks, a widget registry, or a full render manager. Those remain later milestones.

Validation is recorded in `plans/UIB1-v19_CHANGELOG.md`.

### UIB1-v5 — Session lifecycle transitions

Implemented:

- Added `uibash.enter(termId)` and `uibash.exit(termId)`.
- Each session has a host-neutral `created`/`entered` lifecycle state.
- `enter` succeeds only for an existing session that is not already entered; `exit` succeeds only for an entered session. Repeated or unknown transitions return `false`.
- Session destruction removes the lifecycle state as part of releasing the session.
- Operations are serialized with the owning runtime scheduler mutex.
- Added FlatL integration coverage in both single-threaded and four-worker execution.

Important boundary: these functions currently manage the Core lifecycle state only. They do not yet acquire a TTY, change termios/raw mode, read input, or write terminal output. OS terminal ownership and guaranteed terminal restoration remain a separate backend milestone.



## UIB1-v20 — Render-operation manager foundation

- Added a per-terminal render-operation registry. Operations receive stable,
  monotonically increasing IDs and execute in registration order.
- Registering or removing an operation invalidates the terminal session. The
  runtime redraw pump now claims dirty frames even when the output queue is
  initially empty, executes the registered operations, then flushes the output
  they append as part of that same frame.
- A failed draw operation aborts the frame; the redraw claim is cancelled so
  dirty state is retained for a later retry. Invalidations raised during a draw
  remain pending for the next eligible frame.
- Draw callbacks are internal synchronous C operations executed under the
  runtime scheduler lock. They may append terminal output but must not re-enter
  runtime APIs or mutate the operation registry. Application-level FlatL
  `draw` handler integration and public draw-operation APIs are not included;
  those require a separate task-dispatch/lifecycle design. Widget registry and
  widget rendering remain in UIB2.
- Added `020_render_manager` for operation ordering, removal, invalidation and
  failure semantics; extended the runtime PTY redraw case to prove registered
  operations render before the frame flush.

## 6. Initial implementation sequence

### UIB1 — terminal foundation

1. Audit existing `io`, task/UI-task, UDE, native module registration and FLEditor xterm.js integration points in the supplied source tree.
2. Define terminal ownership and lifecycle (`createTerm`, `enter`, `wait`, `stop`, `exit`) without duplicating scheduler/UI-task infrastructure. (The host-neutral session transitions are implemented in UIB1-v5.)
3. Implement native terminal acquisition/restoration and safe cleanup on normal exit, stop, errors and runtime shutdown.
4. Implement key decoding and a session-owned FIFO input buffer. Handle partial escape sequences and distinguish key decoding from UDE delivery. (Decoder/FIFO foundation implemented in UIB1-v8; see its changelog.)
5. Implement ANSI output batching, terminal dimensions and a dirty/coalesced redraw scheduler.
6. Add focused native tests for lifecycle, key decoding/buffering, resize, redraw coalescing/rate limiting and cleanup.

### UIB2 — widget runtime

1. Implement widget IDs and registry lifecycle.
2. Integrate widget draw and key paths with the terminal loop.
3. Reuse UDE/task subscriptions for application handlers.
4. Implement focus stack/default focus and automatic focus restoration after removal.
5. Implement always-visible widgets with focused/unfocused terminal styling.
6. Validate that focus changes do not alter Z-order.

### UIB3 — first interactive widgets

1. Implement `wxConfirm` with terminal text rendering and keyboard behavior.
2. Implement `wxChoice` with selection and callback behavior.
3. Define final-result semantics and automatic removal after result delivery.
4. Test overlapping widgets, focus, callback ordering and cleanup.

### UIB4 — persistent widgets

1. Implement `wxTable` as a persistent widget.
2. Implement `wxRemove` and deterministic registry/focus/Z-order compaction.
3. Add practical keyboard navigation and selection behavior.

### UIB1.5 / UIB2+ ordering milestone

Implement and test `wxOrderSet` and `wxOrderSwitch` after the basic registry exists. These operations are planned for V1.5 and must preserve consecutive Z-order values without changing focus.

### Later work

- V2: mouse/touch input and pointer-based focus/interaction.
- Additional widgets and styles after the first widget contracts are stable.
- xterm.js backend parity and browser-host integration according to the host audit.

## 7. Explicitly deferred / unresolved

- Mouse and touch input (V2).
- Runtime/render-manager integration and the renderer remain pending. The public creation option is `uibash.createTerm({ redrawInterval: milliseconds })`; omitted or zero values select the 1000 ms default, while positive values are used exactly. Zero never disables redraw throttling.
- UTF-8 key decoding and modified-key CSI normalization.
- Whether the 50 ms ESC timeout and 256-key FIFO capacity need configuration; current values are implementation defaults.
- Input FIFO overflow currently drops newest keys and exposes a dropped counter; alternate backpressure policies remain unresolved.
- Exact callback argument/result conventions and whether widget IDs are returned synchronously for all widget constructors.
- Whether and how application `draw` handlers coexist with widget draw registrations in the final API.
- Exact focus fallback when no prior focus remains.
- Exact style configuration API; named styles such as `style1`/`style2` are illustrative only.
- Exact terminal behavior for resize, suspend/resume and unsupported terminal capabilities.

## UIB1-v8 — Key decoder and per-session input FIFO

Implemented a host-neutral decoder/FIFO layer in `src/lib/uibash_input.c`:

- ASCII bytes are delivered as individual key codes; CR/LF normalize to Enter,
  Tab to Tab, and DEL/BS to Backspace.
- Recognizes fragmented CSI arrow, Home/End and Delete sequences, plus SS3
  Home/End sequences.
- A standalone ESC is held for a 50 ms ambiguity timeout and emitted by
  `flat_uibash_input_tick()`; incomplete CSI/SS3 sequences time out and are
  preserved as ESC plus their literal bytes.
- Unknown completed escape sequences are preserved rather than silently lost.
- Each session has a 256-entry FIFO. On overflow, newest keys are dropped and
  counted; feed returns `-2`, and `flat_uibash_input_take_dropped()` retrieves
  and clears the drop count.
- Decoder state and FIFO are session-owned and disappear with the session.

The layer is internal C infrastructure only. It is not yet exposed as a public
FlatL API, does not create tasks or emit UDE events, and does not decode UTF-8
into Unicode code points or normalize modified-key CSI sequences. The test
`009_key_decoder_fifo` covers controls, fragmented sequences, timeout, unknown
sequences, FIFO ordering and overflow.

## 8. Engineering constraints

- Do not invent FlatL syntax or native APIs; verify all examples against the current compiler/runtime conventions.
- Reuse existing scheduler, UI Task and UDE mechanisms. Avoid a parallel event dispatcher or a per-key task explosion.
- Keep input acquisition/decoding, UDE event delivery and widget input dispatch as distinct layers.
- Preserve terminal state on every exit path.
- Keep native and WASM host-specific code behind a shared conceptual API.
- Do not begin widget implementation before the terminal core and widget lifecycle contracts are documented and testable.


## UIB1-v3 — Runtime lifecycle ownership

- Each `FlatRuntime` owns one independent `FlatUibashCore`.
- The Core is created during successful runtime initialization and destroyed
  during runtime teardown, including when terminal-session records remain.
- An internal C accessor exposes the runtime-owned Core to future UIBASH
  integration; this does not add public FlatL `uibash.*` functions.
- Regression coverage verifies Core isolation, independent ID sequences,
  monotonic IDs within one runtime, and cleanup with live session records.
- No terminal backend, input handling, rendering, or widget API is added.


## UIB1-v4 — Minimal public session API

- Added `uibash.createTerm()`, returning a positive numeric session ID from
  the Core owned by the current runtime.
- Added `uibash.termExists(termId)`, returning a BOOL for current registration.
- Added `uibash.destroyTerm(termId)`, returning `true` when an existing
  session is removed and `false` for an unknown/already removed numeric ID.
- Calls require a runtime-backed VM; standalone VMs fail with a native context
  error rather than accessing a process-global registry.
- Core operations are serialized with the owning runtime scheduler mutex, so
  concurrent task workers cannot race the registry.
- Added a FlatL integration test for creation, lookup, destruction, repeated
  destruction and monotonic/non-reused IDs.
- No terminal acquisition, terminal modes, input, output, rendering, or widget
  functionality is introduced.

## UIB1-v6 — Native terminal ownership

Implemented the first POSIX terminal backend. `uibash.enter(termId)` now
requires stdin and stdout to refer to the same TTY, acquires a process-wide
terminal lease, saves the original `termios`, and switches input to raw mode
(disabling canonical input, echo, signal processing, and output post-processing).
`uibash.exit(termId)` restores the saved settings. Destroying an entered session
and runtime teardown also attempt restoration. Only one UIBASH session may own
the process terminal at a time, including across distinct runtimes. If restoring
terminal attributes fails, explicit `exit`/`destroyTerm` reports an error and
retains the lease so restoration can be retried.

The native POSIX PTY tests cover acquisition, raw-mode flags, competing-session
rejection, release, and restoration. Windows and WASM currently compile a
non-acquiring stub; their console/xterm host adapters are not implemented in
this milestone. Key decoding, escape-sequence assembly, ANSI output, and redraw
remain deferred to later UIB1 stages.

## UIB1-v7 — Native terminal input polling

- Extended the POSIX terminal backend with a bounded `poll()`-based input
  operation. It duplicates the active terminal descriptor while holding the
  lease mutex, waits without holding that mutex, then validates the lease
  generation before reading. This prevents a concurrent release/reacquire from
  making an old poll consume input from a new session.
- Returns raw bytes unchanged; key decoding, escape-sequence assembly, FIFO
  policy, UDE delivery and task scheduling remain separate future layers.
- Reports terminal dimension changes independently through a resize event and
  supplies the current rows/columns.
- Reports end-of-input distinctly from backend errors. PTY hangup (`EIO` with
  `POLLHUP`) is treated as EOF; release treats `EIO`/`ENOTTY` during restoration
  as a vanished terminal and clears the process lease rather than retaining a
  stale Core pointer.
- Added PTY coverage for empty timeout, raw input, fragmented writes across
  poll calls, resize detection, EOF, and release after terminal disappearance.
- Windows and WASM remain explicit unsupported stubs in this iteration.


## UIB1-v9 — Coalesced UDE input-ready notifications

- Added a per-session input notification edge. The first transition from an
  empty FIFO to a non-empty FIFO can publish one `uibash` / `input` event through
  the existing FlatRuntime Event Broker; further keys coalesce behind that edge.
- Added consumer acknowledgement semantics. A consumer that finds more keys
  after draining a batch keeps the same notification and continues draining.
  The notification is cleared only while the FIFO is empty under the runtime
  scheduler mutex, so a later producer transition can publish a fresh wake-up
  without a lost-wakeup window.
- Added `flat_uibash_event_publish_input_ready()` and
  `flat_uibash_event_input_consumer_finish()` as the internal adapter boundary.
  Event payload is a numeric ready marker; actual keys remain in the session
  FIFO and are not copied into per-key UDE tasks.
- The adapter uses the existing UDE broker source tuple `source_kind="uibash"`,
  `event_name="input"`; no parallel dispatcher or scheduler was introduced.
- The integration test verifies notification coalescing, a key arriving while
  the consumer is draining, atomic empty-edge acknowledgement, and a later
  fresh notification. It uses a direct broker subscription to test the source
  contract without creating one task per key.
- This stage does not yet create a persistent FlatL input-consumer task or add
  public `uibash.on()` / `uibash.nextKey()` APIs. The actual poller-to-adapter
  call site and persistent task wait/wake lifecycle remain the next step.


### UIB1-v10 — nonblocking terminal input pump

- Connect the existing POSIX terminal poller to the shared key decoder/FIFO.
- Add a nonblocking pump that feeds bytes, advances the ESC timeout, and publishes the existing coalesced UDE input-ready edge.
- Keep task creation and dispatch outside the pump; it creates no task and never waits for input.
- Validate PTY input through the real runtime Event Broker.
- Remaining: schedule the pump from the runtime/UI I/O loop and attach the one-per-session SERIAL consumer; this iteration does not yet expose `uibash.on()` or `uibash.nextKey()`.

### UIB1-v11 — public input bridge and serialized consumer contract

- Expose `uibash.pollInput(termId)` as one nonblocking poll step. It returns the
  terminal event bitmask (`1` data, `2` resize, `4` EOF); backend errors remain
  native errors. Decoded input is published through the existing coalesced
  `uibash/input` Event Broker source.
- Expose `uibash.nextKey(termId)` to pop one normalized key code, returning
  `null` when the FIFO is empty.
- Expose `uibash.inputFinish(termId)` to atomically acknowledge the current
  input edge. `true` means more keys remain and the handler must continue
  draining; `false` means the FIFO was empty and the edge was cleared.
- Document the intended consumer as an existing
  `task.spawnForMode(termId, 'uibash', 'input', handler, 'serial', ...)`
  subscription. SERIAL dispatch prevents overlapping handler executions for
  that subscription and keeps dispatch in the existing Event Broker/task
  scheduler.
- This is not a permanently parked task: the event handler is invoked for
  ready edges and drains all queued keys. A first-class `uibash.on()` wrapper,
  automatic host-loop polling, and EOF lifecycle policy remain future work.
- Add FlatL API coverage for the empty-FIFO `null` result; retain the PTY/Event
  Broker integration coverage for the poll/decode/publish path.


### UIB1-v12 — first-class input subscriptions

- Add `uibash.on(termId, 'key', #handler, ...)` as a convenience wrapper over
  the existing runtime `spawn_for` bridge and Event Broker.
- Force SERIAL dispatch, one active handler, and a one-event queue so the
  coalesced readiness edge is not expanded into one task per key.
- Bind the terminal ID as the first handler argument after the Event Broker's
  readiness payload; additional arguments are copied using the task bridge's
  normal bound-argument semantics.
- Add `uibash.off(subscriptionId)` using the existing graceful stop semantics.
- Associate subscriptions with their terminal session. `destroyTerm()` marks
  the session closing, cancels its subscriptions, waits for already-dispatched
  handlers using the existing `event_wait` retry/yield continuation, and only
  then destroys the session.
- Add FlatL integration coverage for registration, explicit unsubscribe, and
  automatic cancellation during session destruction.
- Limitation: only the `'key'` event is exposed; host-driven polling remains
  required and no persistent parked consumer is introduced. An input handler
  must not synchronously destroy its own session because destruction waits for
  that subscription's active handlers to settle.


### UIB1-v13 — Terminal resize and EOF events

Implemented:
- `uibash.on(termId, 'resize', handler, ...)` and `uibash.on(termId, 'eof', handler, ...)` use the existing SERIAL Event Broker path.
- Resize notifications carry `[rows, columns]` as the event payload. The terminal dimensions are retained in the session and exposed through `uibash.getSize(termId)`, which returns a two-element list or `null` before dimensions are known.
- EOF is retained as terminal-session state and exposed through `uibash.isEof(termId)`. The EOF event is published once; later polls report the EOF flag without repeatedly publishing notifications.
- Poll ordering preserves queued key readiness before EOF notification when both are observed in one pump cycle.
- Added PTY integration coverage for resize dimensions and one-shot EOF delivery.

The runtime still does not autonomously schedule the terminal poller. The existing host/UI pump must call `uibash.pollInput(termId)`; automatic host-pump integration remains a later milestone.


### UIB1-v14 — Runtime-owned native terminal polling

Implemented:
- Added `flat_uibash_terminal_active()` so the runtime can identify the
  currently leased terminal session without exposing terminal lease internals.
- Integrated one nonblocking UIBASH poll step into the existing runtime
  scheduler before Event Broker dispatch. The runtime creates short-lived
  scratch value pools for event payload cloning; it does not borrow a task's
  collection/pool or retain task-owned values.
- Added a runtime-local poll gate so cooperative scheduling and multiple
  scheduler workers cannot poll the process terminal concurrently.
- When no FlatL task is runnable, the cooperative scheduler and worker loop
  re-enter the poller at a 10 ms cadence only while an entered terminal has an
  active `uibash` input/resize/EOF subscription. The terminal poll itself
  remains nonblocking and does not occupy a worker in `poll()`.
- Polling stops when the terminal is released, EOF is recorded, all relevant
  subscriptions are removed, or runtime lifecycle leaves RUNNING. A terminal
  without listeners does not keep the runtime alive.
- Added PTY coverage that enters a terminal, registers a queue-only
  `uibash/input` Event Broker subscription, writes a key from the PTY master,
  and verifies that a scheduler pass publishes the event without any runnable
  FlatL task.

Scope/limitations:
- This iteration wires the native POSIX backend into the existing runtime
  scheduler. It does not implement the WASM/xterm.js host adapter or Windows
  terminal input backend.
- `uibash.pollInput()` remains available for explicit host-driven polling and
  deterministic tests; automatic polling is used when the native runtime sees
  an entered session with relevant event subscriptions.
- The scheduler pump only polls when at least one matching subscription exists;
  it intentionally does not keep an otherwise idle runtime alive for an
  unobserved terminal.


### UIB1-v15 — Per-session output batching foundation

- Added `FlatUibashTerm`-owned output storage and the internal
  `flat_uibash_output_append`, `flat_uibash_output_pending`, and
  `flat_uibash_output_clear` operations. Calls are serialized by the runtime
  scheduler lock, matching the Core ownership contract.
- Pending output is bounded to 1 MiB per session. Appends preserve byte order;
  exceeding the limit returns `-2` without changing the existing queue.
- Added `flat_uibash_terminal_write`, which writes at most one 4 KiB chunk when
  the active terminal lease is writable. It polls with timeout zero and does
  not wait for terminal writability.
- Added `flat_uibash_output_flush`, which drains available chunks and retains
  any unwritten suffix for a later flush. It reports the number of bytes
  accepted by the OS. Each flush call is capped at 16 KiB to bound scheduler
  time; any remaining suffix is retained for the next pump iteration.
- Registered `uibash_output.c` in native and WASM source lists. Non-POSIX
  terminal output remains an explicit unsupported stub pending the xterm.js
  host adapter.
- Added PTY test #16 covering ordered fragment batching, successful flush,
  empty queue after flush, and the 1 MiB bound/overflow behavior.
- This is internal C infrastructure only: no public `uibash.write()` API,
  ANSI drawing helpers, automatic output pump, or redraw scheduler is added.


## UIB1-v16 — public output and ANSI positioning

The public output surface now includes `uibash.write(termId, text)`,
`uibash.writeAt(termId, x, y, text)`, `uibash.moveCursor(termId, x, y)`,
`uibash.clearLine(termId, y)`, `uibash.clearScreen(termId)`,
`uibash.cursor(termId, visible)`, and `uibash.flush(termId)`. Coordinates are
1-based with `x` as column and `y` as row. `writeAt` appends its cursor
positioning sequence and text as one queue operation. `flush` is nonblocking;
any remaining bytes stay queued. PTY test #17 checks the exact ANSI byte stream.


## UIB1-v17 — Per-session dirty/coalesced redraw scheduler foundation

Implemented host-neutral redraw scheduling state per terminal session:

- The configured redraw interval is stored per session. The scheduler primitive
  accepts a positive interval supplied by the eventual user-facing configuration;
  it does not select a default or expose a guessed public option name.
- `flat_uibash_redraw_invalidate()` increments a dirty generation. Repeated
  invalidations before a frame are coalesced into the latest generation.
- `flat_uibash_redraw_begin()` claims a frame only when dirty and eligible.
  The first dirty frame is immediately eligible; later frames are rate-limited
  against the completion time of the previous frame and the configured interval.
- `flat_uibash_redraw_finish()` consumes only the generation actually drawn.
  An invalidation arriving during drawing remains dirty for the next eligible
  frame. `flat_uibash_redraw_cancel()` abandons a failed draw without consuming
  its dirty state.
- Entering a terminal starts a fresh redraw epoch while preserving its
  configured interval.
- Input polling is unchanged and remains independent of redraw timing.

This iteration adds scheduler primitives and deterministic Core tests only.
It does not yet connect them to runtime drawing, widget draw handlers, or
output flushing. Output flush must be integrated into the render cycle when the
render manager is implemented; no independent periodic flush timer is allowed.
Public interval configuration syntax/default and zero semantics remain open.
Test `018_redraw_scheduler` covers coalescing, deadline boundaries, invalidation
while drawing, cancellation/retry, and fresh-enter reset behavior.


## UIB1-v18 — Public redraw interval configuration

The terminal creation API now accepts an optional options object:

```flat
termId = uibash.createTerm()
termId = uibash.createTerm({ redrawInterval: 0 })
termId = uibash.createTerm({ redrawInterval: 25 })
```

`redrawInterval` is expressed in milliseconds. An omitted option or the value
`0` selects the default interval of **1000 ms**; a positive integer is used
exactly. Zero does not disable redraw. The effective interval is stored per
session and survives `enter()` resets. Unknown option keys, non-numeric values,
negative values, fractional values, and values above the exact-integer range
are rejected.

The internal scheduler setter applies the same zero-to-1000 ms rule, and newly
created Core sessions default to 1000 ms. Input polling and delivery remain
independent. This stage does not yet connect the scheduler to runtime drawing
or add a renderer; those remain subsequent work.


### UIB1-v21 — FlatL draw callback bridge

- Added `uibash.on(termId, 'draw', #handler, ...)` as a single SERIAL draw
  subscription per terminal. Handler arguments are `(generation, termId, ...)`.
- The runtime publishes a draw event when a dirty redraw becomes due and keeps
  the frame claimed until the normal Event Broker delivery settles. The handler
  runs as a normal FlatL task, outside the scheduler lock.
- Registered native draw operations and buffered terminal output are processed
  only after the FlatL draw handler completes. Input polling remains independent.
- A callback that invalidates during its execution leaves the newer generation
  dirty for a subsequent frame.
- Validation: `make flc flvm-minimal uibash=1 -j2 -B`;
  `bin/run_tests uibash -v`.

### UIB1-v22 — Draw cancellation safety and application smoke test

- A draw frame remains claimed until its accepted Event Broker sequence is
  settled. `cancel_requested` prevents future dispatches but does not mean an
  already-running handler has completed; rendering and frame flushing must
  not race that handler.
- Added `022_quit_key`, an end-to-end PTY smoke test: display a prompt, receive
  `q` through the public key subscription/FIFO, acknowledge the input edge,
  display a goodbye message, and restore/exit the terminal.
- Validation: `make flc flvm-minimal uibash=1 -j2 -B`; `make run_tests -j2`
  (the source archive does not include generated `bin/run_tests`); then
  `bin/run_tests uibash -v` — 22/22 passed.

## UIB1-v23 — Interactive menu application smoke test

- Added `023_menu_navigation`, a small FlatL application that displays three
  choices, moves the selection with Up/Down, confirms with Enter, and exits
  with `q`.
- The PTY driver waits for the initial menu before sending Down, Down, Up,
  Enter; it then verifies `Chosen: Beta` before sending `q` and checking the
  clean goodbye/exit path.
- This is an application-level regression using the existing public key
  subscription/FIFO and terminal output APIs. It does not introduce a widget
  API or change runtime behavior; the actual `wxChoice` widget remains in UIB3.
- Validation command: `make flc flvm-minimal uibash=1 -j2 -B`, followed by
  `bin/run_tests uibash -v`.

## UIB1-v24 — Input responsiveness during draw and terminal cleanup

- Added `024_input_during_draw`, an end-to-end PTY application test. It starts
  a draw callback that flushes `Draw-start` and then yields for 500 ms. The PTY
  driver sends `q` only after observing the marker; the key handler must emit
  `Key-q` before the draw callback resumes and emits `Draw-finish`.
- The test also checks that the normal application `exit()` path restores the
  original PTY `termios` settings.
- This validates input/draw coexistence and normal terminal cleanup. It does
  not claim to validate forced runtime CANCEL or signal-driven teardown; those
  require a separate lifecycle test and explicit runtime cancellation trigger.
- Validation command: `make flc flvm-minimal uibash=1 -j2 -B`; `make run_tests
  -j2`; `bin/run_tests uibash -v`.


## UIB1-v25 — Use the runtime output pump in application examples

- Removed explicit `uibash.flush()` calls from the quit-key and menu-navigation
  application examples. Their `uibash.write()` output is delivered by the
  existing runtime redraw/output pump.
- Explicit `uibash.flush()` remains available as a nonblocking manual operation,
  but is not required for ordinary application output.
- The dedicated public-output API test remains unchanged and continues to cover
  the manual `flush()` API.
- Validation status: source/test checkpoint only; run the UIBASH build and test
  commands on the target Termux environment before treating this version as
  validated.


## UIB1-v26 — String-based public key API

- Changed `uibash.nextKey(termId)` to return readable strings instead of numeric
  key codes: printable characters retain their character/case; named keys use
  `enter`, `tab`, `backsp`, `esc`, `arrowup`, `arrowdown`, `arrowleft`,
  `arrowright`, and `f1` through `f12`.
- Added `ctrl` and `alt` modifier tokens before the associated character when
  the terminal encodes Ctrl/Alt combinations. A standalone modifier press is
  not observable through the traditional terminal byte protocol.
- Updated the 022, 023, and 024 application examples to compare string keys.
- Extended the decoder/FIFO test for function keys and modifier-token ordering.
- Validation in the available Linux build environment: `make flc flvm-minimal
  uibash=1 -j2 -B` succeeded; `bin/run_tests uibash -v` passed 24/24.
  Termux validation remains pending.


## UIB1-v27 — Cooperative session wait/stop lifecycle

- Added `uibash.stop(termId)` to request termination of the session's
  application wait loop. It does not release terminal ownership or destroy the
  session; the application performs `exit()` and `destroyTerm()` after `wait()`
  returns.
- Added `uibash.wait(termId)`, which cooperatively suspends the calling task
  and retries until `stop()` is requested. It uses the existing runtime task
  scheduler and its sleep/yield mechanism; no extra thread or scheduler is
  created.
- A fresh `enter(termId)` clears the stopped state. Calls against unknown or
  non-entered sessions fail.
- Restructured the key-drain loop in tests 022/023 so `loop('#drainKeys')`
  targets a separately declared block rather than an indented inline block.
- Validation in the available Linux environment: `make flc flvm-minimal
  uibash=1 -B -j2` succeeded; `flc --check` succeeded for both programs;
  PTY test 022 passed. PTY test 023 still hangs during navigation and is not
  considered validated. Full UIBASH suite and Termux validation remain pending.
