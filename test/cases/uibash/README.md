# UIBASH native/Core suite

All UIBASH Core and native-terminal regression cases belong in this suite.
Host-specific native tests may use PTYs and platform guards, but must remain
discoverable under this suite and must not make unrelated default test runs
depend on an interactive terminal. Shared Core semantics belong here even
when they are later exercised by the WASM host.

UIB1-v2 adds the first executable Core session-registry test. The session
registry is host-neutral and does not acquire or manipulate a terminal.


UIB1-v3 adds runtime ownership coverage: every `FlatRuntime` receives an
independent Core, and runtime teardown releases its Core even when sessions
remain registered. The runtime exposes an internal C accessor for the owning
Core; no public FlatL `uibash.*` functions are introduced in this iteration.

Successful UIBASH regression cases are intentionally silent: do not print
per-test success markers. Cases that use `show_output = true` must capture
program output and replay it from the command only when the tested process
fails. This preserves compiler/assertion diagnostics without replaying success
output. This is a test-case convention only; do not change `bin/run_tests`.


## Public session API (UIB1-v4)

The first runtime-backed public functions are available when the optional
`uibash` module is enabled:

- `uibash.createTerm()` returns a positive numeric session ID.
- `uibash.termExists(termId)` returns whether that ID is currently registered.
- `uibash.destroyTerm(termId)` returns `true` when an existing session is
  destroyed and `false` when the ID is unknown or already destroyed.

These operations require a runtime-owned VM. The Core is shared by tasks in
one runtime and isolated between runtimes. Access is serialized with the
runtime scheduler lock. This checkpoint does not acquire or manipulate a
terminal and does not add `enter`, `wait`, `stop`, or `exit` operations.


## Session lifecycle and native terminal ownership

`006_lifecycle_api` verifies `enter`/`exit`, duplicate transitions, unknown IDs,
destroyed sessions, restoration when an entered session is destroyed, and
restoration during runtime teardown. It runs the VM inside a PTY so the test is
independent of an interactive user terminal.

## Native terminal ownership (UIB1-v6)

The POSIX backend acquires stdin/stdout only when both descriptors refer to the
same TTY. It saves the original `termios`, applies raw input mode, and restores
the saved state on `exit`, session destruction, or runtime teardown. A
process-wide lease prevents two runtime sessions from changing the process
terminal concurrently. The PTY regression test validates raw-mode flags,
exclusive ownership, explicit release, and exact restoration of the relevant
terminal flags. Windows and WASM currently compile a backend stub; their host
terminal adapters are separate future work.

## Native input polling (UIB1-v7)

`flat_uibash_terminal_poll()` is an internal backend primitive, not yet a
public FlatL API. It waits for terminal input with a bounded `poll()` timeout,
returns raw bytes unchanged, and reports resize and EOF separately. It does
not decode keys, assemble escape sequences, enqueue a session FIFO, emit UDE
events, or create tasks. The POSIX PTY case `008_terminal_input` covers timeout,
fragmented input, resize, EOF, and cleanup when the PTY disappears.


## Key decoding and input FIFO (UIB1-v8)

`flat_uibash_input_feed()` incrementally decodes ASCII/control input and common
ANSI/VT cursor/navigation sequences into a fixed-capacity FIFO owned by each
session. `flat_uibash_input_tick()` resolves a standalone ESC after the 50 ms
ambiguity timeout and flushes incomplete escape sequences as literal input.
Unknown completed sequences are also preserved as ESC plus literal bytes.
The FIFO capacity is 256 keys; overflow drops newest keys, returns `-2` from
feed, and increments a counter retrieved with
`flat_uibash_input_take_dropped()`. The decoder is internal and does not yet
emit UDE events or expose a public FlatL key-reading function.


## UIB1-v9 UDE input-ready notification

Test #10 exercises the internal Event Broker adapter. A session's FIFO produces
one `uibash` / `input` ready event per non-empty burst, not one event per key.
The consumer acknowledgement keeps the edge active while keys remain and clears
it atomically only after the FIFO is empty. A later input burst must then produce
a new broker event. The test deliberately uses a direct Event Broker
subscription; public FlatL input-consumer APIs and the persistent consumer task
are not part of this iteration.

- `011_input_pump`: nonblocking terminal polling feeds the shared decoder/FIFO and emits one coalesced UDE `uibash/input` edge.


## Public input bridge (UIB1-v11)

The public input bridge is intentionally split into three operations:

- `uibash.pollInput(termId)` performs one nonblocking terminal poll and returns
  an event bitmask: `1` = input data, `2` = resize, `4` = EOF. It publishes
  the coalesced `uibash/input` event when decoded keys are available. Call it
  from the host/UI pump or a cooperative polling loop; it does not wait.
- `uibash.nextKey(termId)` removes one decoded key from the FIFO and returns
  `null` when the FIFO is empty. Printable keys are returned as one-character
  strings; named keys include `enter`, `tab`, `backsp`, `esc`, `arrowup`,
  `arrowdown`, `arrowleft`, `arrowright`, and `f1` through `f12`. `ctrl` and
  `alt` are emitted as modifier tokens before the associated character when
  the terminal reports those combinations.
- `uibash.inputFinish(termId)` acknowledges the current `uibash/input` edge.
  It returns `true` when keys remain and the handler must continue draining;
  it returns `false` when the FIFO is empty and the edge has been cleared.
  This empty result is idempotent, so a delayed/duplicate callback does not
  panic after an earlier handler has already cleared the edge. It should be
  called by the event consumer, not as a general queue query.

A consumer should subscribe to `(termId, 'uibash', 'input')` using the
existing `task.spawnForMode(..., 'serial', ...)` API. SERIAL dispatch guarantees
that only one handler for that subscription runs at a time. The handler drains
keys with `nextKey()` and acknowledges with `inputFinish()`; if acknowledgement
returns true, it drains again before returning. This is serialized event-handler
execution, not a permanently parked task. UIB1-v12 adds the first-class `uibash.on()` wrapper documented below.


## First-class input subscriptions (UIB1-v12)

- `uibash.on(termId, 'key', #handler, ...)` registers a handler for the
  session's coalesced `uibash/input` readiness event and returns a subscription
  ID. UIB1-v13 also supports `'resize'` and `'eof'` events. The subscription uses SERIAL dispatch with one active handler and a
  one-event queue. The event payload is a readiness marker; the terminal ID is
  bound as the first handler argument, followed by any supplied arguments.
  The handler drains keys with `uibash.nextKey(termId)` and acknowledges with
  `uibash.inputFinish(termId)` until it returns false.
- `uibash.off(subscriptionId)` stops the subscription and removes its session
  association. Already-running handlers are allowed to finish, following the
  existing `task.stopFor()` semantics.
- `uibash.destroyTerm(termId)` marks the session as closing, cancels all
  subscriptions associated with it using the existing task bridge, waits for
  already-dispatched handlers through the existing `event_wait` continuation,
  and only then destroys the session. The native call yields and retries while
  handlers are still active. No separate event dispatcher or scheduler is added.
- `uibash.on()` supports `'key'`, `'resize'`, and `'eof'`. Automatic terminal
  polling and a permanently parked consumer remain outside this iteration.
  A handler should not destroy its own terminal session: `destroyTerm()` waits
  for the subscription's handlers to settle, so self-destruction from that
  handler would be a wait-on-self condition. Stop/remove the subscription and
  let an owning application task destroy the session after the handler returns.

Test #13 covers registration, explicit unsubscribe, and automatic subscription
cancellation when a terminal session is destroyed.

- `014_terminal_lifecycle_events/` verifies resize event payloads (`[rows, columns]`), terminal EOF state, and one-shot EOF notification delivery.


## Terminal lifecycle events (UIB1-v13)

- `uibash.on(termId, 'resize', #handler, ...)` receives a two-element list
  `[rows, columns]` as its first handler argument, followed by the terminal ID
  and user-supplied arguments.
- `uibash.getSize(termId)` returns `[rows, columns]` after the first observed
  resize event, or `null` until dimensions have been observed.
- `uibash.on(termId, 'eof', #handler, ...)` receives a numeric readiness marker
  (`1`) followed by the terminal ID and user-supplied arguments.
- `uibash.isEof(termId)` reports whether EOF has been observed. The EOF event is
  published once per session; later `pollInput()` calls continue returning the
  EOF bit without publishing duplicates.
- The poller remains host-driven: `uibash.pollInput(termId)` must be called by
  the existing host/UI pump or a cooperative polling loop.

## Runtime-owned terminal polling (UIB1-v14)

- When a POSIX terminal session is entered and has at least one active UIBASH
  event subscription (`key`/`input`, `resize`, or `eof`), the runtime scheduler
  automatically performs nonblocking poll steps. Applications no longer need
  to call `uibash.pollInput()` for this native cooperative/worker scheduler
  path; the explicit function remains available for host-driven integration
  and deterministic one-step polling.
- The pump runs before normal Event Broker dispatch. A runtime-local gate
  serializes polling across scheduler workers; it does not hold the scheduler
  mutex while polling the terminal or allocating temporary event values.
- When the scheduler has no runnable FlatL task but an entered subscribed
  terminal remains active, cooperative and worker scheduling re-enter the
  nonblocking pump at a bounded 10 ms cadence. This keeps input responsive
  without blocking a worker in `poll()`.
- Polling stops automatically when the terminal is released, EOF is observed,
  the subscription is removed, or the runtime leaves RUNNING. A terminal with
  no UIBASH event subscribers does not keep the scheduler alive.
- `015_runtime_input_pump` uses a PTY and a queue-only Event Broker subscription
  to prove that a scheduler pass discovers input and publishes the event even
  when no FlatL task is runnable.
- This is native POSIX runtime integration. WASM still requires its xterm.js
  host adapter; Windows remains unsupported by the current terminal backend.

## Output batching foundation (UIB1-v15)

`016_output_buffer` covers the first per-session output queue and native PTY
flush path. Output is accumulated as raw bytes, bounded to 1 MiB per session,
and flushed in nonblocking chunks through the active terminal lease. The lease
temporarily enables `O_NONBLOCK` on the shared terminal open-file description
and restores the original file status flags on release. Partial writes remain
queued for a later flush; appending multiple fragments before a
flush produces one ordered byte stream. The queue is internal C infrastructure
in this checkpoint; it does not yet expose public FlatL drawing functions or
schedule redraws automatically.

## Public terminal output API (UIB1-v16)

The public output API appends text and ANSI control sequences to the session's
bounded output queue. `uibash.write(termId, text)` appends at the current cursor;
`uibash.writeAt(termId, x, y, text)` atomically appends a cursor-positioning
sequence followed by the text. Coordinates are 1-based: `x` is the column and
`y` is the row, with `(1, 1)` at the upper-left corner. Positions are checked
against the dimensions cached by the active terminal lease.

- `uibash.moveCursor(termId, x, y)` appends a cursor-positioning sequence.
- `uibash.clearLine(termId, y)` positions at column 1 and erases the row.
- `uibash.clearScreen(termId)` clears the screen and homes the cursor.
- `uibash.cursor(termId, visible)` controls cursor visibility.
- `uibash.flush(termId)` performs a nonblocking flush and returns the number
  of bytes accepted by the terminal. Unwritten bytes remain queued; callers
  may call `flush` again. The existing per-session 1 MiB queue and 16 KiB
  per-call flush budget still apply.

All writes append complete operation sequences under the runtime scheduler
lock, so a `writeAt` cursor move and its text cannot be interleaved by another
native output operation. `017_public_output_api` verifies the exact byte stream
through a PTY, including coordinate ordering and ANSI control sequences.


## Dirty/coalesced redraw scheduler foundation (UIB1-v17)

`018_redraw_scheduler` verifies the per-session scheduler state independently
of any renderer. The configured interval is stored per terminal session and
is supplied by user configuration in a later public-API step; this iteration
intentionally does not choose a default, add a public option name, or define
zero-interval behavior. Multiple invalidations coalesce, the first dirty frame
is immediately eligible, subsequent frames respect the configured interval,
and invalidations that arrive during a draw remain pending for the next frame.
A failed/abandoned draw does not consume the dirty state. Input polling remains
independent of this scheduler.

`018_redraw_scheduler` also verifies the 1000 ms default and the rule that an
explicit zero interval selects that default. The public session API case covers
`createTerm()` with omitted options, zero, and a positive `redrawInterval`.

## Runtime redraw pump for buffered output (UIB1-v19)

- Appending bytes through the public output operations marks the terminal
  session dirty. The existing runtime scheduler claims an eligible redraw frame
  and flushes the buffered bytes automatically; applications no longer need to
  call `uibash.flush()` merely to make queued `write()` output visible.
- The first dirty frame is eligible immediately. Later frames use the session's
  configured `redrawInterval`; omitted/zero selects 1000 ms, and positive values
  are exact milliseconds. A partially written queue remains pending for a later
  eligible frame instead of blocking the scheduler.
- The redraw pump reuses the runtime's existing nonblocking scheduler pass and
  does not throttle terminal input. This checkpoint flushes buffered ANSI output
  only; app/widget draw callbacks and widget rendering are future work.
- Application examples should normally rely on this automatic pump after
  `uibash.write()`. Explicit `uibash.flush()` remains available for callers that
  need a nonblocking manual flush, but it is not required for ordinary output.
- `019_runtime_redraw_pump` uses a PTY to verify automatic output delivery and
  the zero/default 1000 ms cadence.


## Render manager foundation (UIB1-v20)

`020_render_manager` verifies per-session operation registration, stable IDs,
registration-order execution, removal, invalidation during a frame and failed
callback handling. The runtime PTY redraw case also verifies that registered
operations append bytes before the same frame's automatic output flush. These
callbacks are internal C operations; FlatL application `draw` handler
integration and widget rendering are not part of this milestone.


## FlatL draw callback bridge (UIB1-v21)

`uibash.on(termId, 'draw', #handler, ...)` registers one SERIAL draw handler
for a terminal session. Its first parameter is the numeric redraw generation,
followed by the terminal ID and supplied arguments. The runtime publishes the
draw event only when a dirty frame becomes due, then waits asynchronously for
the event delivery to settle before executing registered native draw
operations and flushing the frame. The callback runs as an ordinary FlatL task;
it does not execute under the runtime scheduler lock. Only one draw handler may
be registered per terminal because a frame has one completion watermark.
Input polling remains independent while the draw task is running.

The draw callback should append output through `uibash.write()` /
`uibash.writeAt()` and return normally. Any invalidation produced while the
callback runs remains dirty and is eligible for a later frame. `uibash.off()`
uses the existing event subscription cancellation semantics.

## Draw cancellation safety and interactive quit example (UIB1-v22)

- A draw frame remains claimed until the Event Broker reports that the
  accepted draw-event sequence has settled. Requesting cancellation prevents
  future dispatch but does not permit the renderer to run concurrently with
  an already-active draw handler.
- `022_quit_key` is a small end-to-end application test: it enters a PTY,
  displays `Press q to exit`, receives the `q` key through the normal UIBASH
  input subscription/FIFO, acknowledges the input edge, prints `Goodbye`, and
  exits/restores the terminal. The PTY driver sends `q` only after observing
  the prompt, so the test exercises actual input delivery rather than calling
  the handler directly.

## Interactive application smoke tests (UIB1-v22/v23)

- `022_quit_key` is a minimal end-to-end app: display a prompt, receive `q`
  through the public key subscription/FIFO, print a goodbye message, and exit.
- `023_menu_navigation` exercises a slightly richer menu loop over a real PTY:
  Down, Down, Up, Enter must select `Beta`, then `q` exits. The PTY driver
  waits for the menu prompt before sending the navigation sequence and waits
  for the selected-result line before sending `q`.

These are application-level smoke tests, not widget APIs. They deliberately
use the current public key/input and output APIs so they can serve as
regression tests while the widget layer is developed in UIB2.

## Interactive input and draw coexistence (UIB1-v24)

`024_input_during_draw` uses a PTY to start a draw callback that explicitly
flushes a start marker and then yields in `task.sleep()`. The PTY driver sends
`q` only after observing that marker. The key handler must emit `Key-q` before
the draw callback resumes and emits `Draw-finish`, proving that terminal input
continues to be serviced while a draw task is suspended. The same test checks
that normal `exit()` restores the original terminal settings.


## Cooperative application wait/stop (UIB1-v27)

- `uibash.wait(termId)` parks the calling task until the application requests
  termination with `uibash.stop(termId)`.
- `uibash.stop(termId)` only requests that wait to finish. It does not call
  `exit()` or destroy the session; those remain the application's cleanup
  responsibilities after `wait()` returns.
- `enter()` resets the stop request for a new session run. Both operations
  require an existing entered session.
- The wait uses the runtime's existing cooperative scheduler; it does not create
  a dedicated input loop or native thread.

## Relative cursor movement and redraw areas (UIB1-v41)

`uibash.moveCursorBy(termId, dx, dy)` appends ANSI relative cursor movement.
Positive offsets move right/down; negative offsets move left/up. The operation
is relative to the terminal's current cursor position and does not query or
track terminal coordinates. `025_menu_redraw` clears the screen before drawing
and updating a menu. `026_menu_reserved_area` reserves rows below the shell
command, moves back to the start of that area, and redraws the menu by moving
up five rows before each full redraw. Cursor-position querying is intentionally
not part of this API iteration.
