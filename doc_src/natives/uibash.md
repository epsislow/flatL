# uibash — interactive terminal UI

`uibash` is an optional native module for building interactive terminal
interfaces: menus, fixed-area displays, progress indicators, and keyboard-driven
programs. It owns terminal sessions per `FlatRuntime`, uses the existing runtime
scheduler and event broker, and restores terminal state when a session exits or
is destroyed.

```flat
use native uibash

#main
  term = uibash.createTerm()
  uibash.enter(term) == true
  uibash.cursor(term, false) == true
  uibash.write(term, 'Hello from UIBASH\r\n') == true
  uibash.cursor(term, true) == true
  uibash.exit(term) == true
  uibash.destroyTerm(term) == true
  OK
```

## Availability

| Host | Availability |
|---|---|
| Native `flvm` on supported POSIX terminals | Available when built with `uibash=1`. |
| FLEditor / browser WASM | The documentation page is included in the FLEditor Docs viewer, but the `uibash` runtime module is **not linked in WASM**; UIBASH programs cannot be executed in the browser editor. |
| Windows | Not currently supported. |

Declare `use native uibash` in each `.fl` source file that calls this module.
The terminal must be an interactive terminal (TTY); output operations require
that the session has successfully entered its terminal lease.

## Lifecycle and execution model

A terminal session is created with `createTerm()`, activated with `enter()`,
used while the program waits for input, then exited and destroyed. `enter()`
acquires the process terminal and saves the state needed for restoration.
`exit()` restores that state and emits an ANSI SGR reset (`ESC[0m`) so the
terminal's foreground, background, and text attributes return to their defaults.
`destroyTerm()` performs the same terminal cleanup if the session is still
entered, then cancels its subscriptions; it waits cooperatively for
already-running handlers to finish. Programs do not need to call
`resetColors()` or `resetStyle()` before closing a session. Do not destroy a
session from one of its own active event handlers.

`wait()` is cooperative: it yields while the session is running and returns
when `stop(termId)` has been requested. It is not a blocking OS read. The
runtime's terminal input pump publishes readiness events; handlers consume
queued keys using `nextKey()` and acknowledge the input edge using
`inputFinish()`.

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `uibash.createTerm([options])` | Optional object; currently `redrawInterval` (integer milliseconds, default `1000`) | NUMBER — term ID | Creates a runtime-local terminal session. `redrawInterval: 100` selects a 100 ms redraw interval. |
| `uibash.termExists(termId)` | Term ID | BOOL | Checks whether the session exists. |
| `uibash.destroyTerm(termId)` | Term ID | BOOL | Resets terminal SGR state and releases terminal state if entered, cancels owned subscriptions, waits for active handlers, and destroys the session. Returns false if the ID does not exist. |
| `uibash.enter(termId)` | Term ID | BOOL | Acquires the terminal lease and enters interactive mode. |
| `uibash.exit(termId)` | Term ID | BOOL | Emits ANSI SGR reset (`ESC[0m`), releases the terminal lease, and restores terminal settings. |
| `uibash.wait(termId)` | Term ID | BOOL | Cooperatively waits until `stop()` marks the session stopped. |
| `uibash.stop(termId)` | Term ID | BOOL | Requests that `wait()` return. Safe to call from an event handler. |
| `uibash.pollInput(termId)` | Term ID | NUMBER — event flags | Performs one nonblocking input poll. Flags: `1` data, `2` resize, `4` EOF. Normally driven by the host/UI input pump. |
| `uibash.nextKey(termId)` | Term ID | STRING or NULL | Removes one decoded key from the session FIFO; returns null when empty. |
| `uibash.inputFinish(termId)` | Term ID | BOOL | Atomically acknowledges the current key-ready edge. True means more queued keys remain and the handler should continue draining; false means the FIFO is empty. |
| `uibash.on(termId, event, #handler, ...)` | Term ID, event name, handler block, optional user arguments | NUMBER — subscription ID | Subscribes to `key`, `resize`, `eof`, or `draw` events. Dispatch is SERIAL (one active handler per subscription). |
| `uibash.off(subscriptionId)` | Subscription ID | BOOL | Cancels the subscription and waits cooperatively for active handler work to settle. |
| `uibash.getSize(termId)` | Term ID | LIST `[rows, columns]` or NULL | Returns the most recently observed terminal dimensions; null until dimensions are known. |
| `uibash.isEof(termId)` | Term ID | BOOL | Reports whether terminal input EOF has been observed. |
| `uibash.write(termId, text)` | Term ID, STRING | BOOL | Appends text to the terminal output buffer. |
| `uibash.writeAt(termId, x, y, text)` | Term ID, 1-based column, 1-based row, STRING | BOOL | Writes at an absolute terminal position. Requires known terminal dimensions and an in-bounds position. Does not erase trailing characters after shorter replacement text. |
| `uibash.moveCursor(termId, x, y)` | Term ID, 1-based column, 1-based row | BOOL | Moves to an absolute position; coordinates must be within the known terminal size. |
| `uibash.moveCursorBy(termId, dx, dy)` | Term ID, signed integer column/row offsets | BOOL | Moves relative to the current cursor. Negative values move left/up; positive values move right/down. |
| `uibash.clearLine(termId, y)` | Term ID, 1-based row | BOOL | Clears the specified terminal row. |
| `uibash.clearScreen(termId)` | Term ID | BOOL | Clears the screen and homes the cursor. |
| `uibash.cursor(termId, visible)` | Term ID, BOOL | BOOL | Shows (`true`) or hides (`false`) the terminal cursor. |
| `uibash.flush(termId)` | Term ID | NUMBER — bytes written | Attempts a nonblocking flush of buffered terminal output and returns the number of bytes written. |
| `uibash.setFg(termId, color)` | Term ID, color | BOOL | Sets foreground using an ANSI name, a 0–255 palette index, or RGB `[r,g,b]`. |
| `uibash.setBg(termId, color)` | Term ID, color | BOOL | Sets background using an ANSI name, a 0–255 palette index, or RGB `[r,g,b]`. |
| `uibash.resetFg(termId)` | Term ID | BOOL | Restores the terminal default foreground. |
| `uibash.resetBg(termId)` | Term ID | BOOL | Restores the terminal default background. |
| `uibash.resetColors(termId)` | Term ID | BOOL | Restores both default colors. |
| `uibash.setStyle(termId, style)` | Term ID, style or list | BOOL | Enables `bold`, `dim`, `italic`, `underline`, `blink`, `reverse`, `hidden`, or `strikethrough`. |
| `uibash.unsetStyle(termId, style)` | Term ID, style or list | BOOL | Disables the specified style or styles. |
| `uibash.resetStyle(termId)` | Term ID | BOOL | Disables all supported text styles without resetting colors. |
| `uibash.setColors(termId, fg, bg)` | Term ID, foreground, background | BOOL | Sets both colors in one call. |


Term IDs and subscription IDs are runtime-local numeric handles, not OS file
descriptors. Invalid arguments, unknown sessions, unavailable terminal leases,
out-of-range coordinates, and output-buffer failures raise a `uibash.*` native
error.

## Keyboard input

`nextKey()` returns readable strings for special keys rather than exposing the
terminal decoder's numeric codes:

| Key | Returned value |
|---|---|
| Enter | `'enter'` |
| Tab | `'tab'` |
| Backspace | `'backsp'` |
| Escape | `'esc'` |
| Arrow keys | `'arrowup'`, `'arrowdown'`, `'arrowleft'`, `'arrowright'` |
| Home / End / Delete | `'home'`, `'end'`, `'delete'` |
| Function keys | `'f1'` through `'f12'` |
| Modifier keys | `'ctrl'`, `'alt'` |
| Printable ASCII | One-character string, e.g. `'q'`, `'s'`, `'w'` |
| No queued key | `null` |

A key event is a readiness notification, not one key per callback. Drain the
FIFO until `nextKey()` returns null, then call `inputFinish()` to acknowledge
the edge. If it returns true, continue draining because another key is already
queued. Do not invert this condition: a false result means the current batch is
finished.

## Event subscriptions

```flat
sub = uibash.on(term, 'key', #onKey, state)
sub > 0
```

Handlers receive the event payload first, then `termId`, then the user-supplied
arguments. For `key`, the payload is a readiness marker; obtain actual keys
through `nextKey(termId)`. For `resize`, the payload is `[rows, columns]`. For
`eof`, the payload is a readiness marker. `draw` is a redraw callback and only
one draw subscription may be registered for a session.

Subscriptions use SERIAL dispatch. Key input is coalesced into a readiness
edge while the FIFO retains the keys. Resize/EOF notifications retain the
newest pending state snapshot. `off()` cancels future delivery and cooperatively
waits for already-dispatched work to settle.

### Correct input-draining pattern

```flat
#onKey(eventValue, termId, state)
  loop('#:')
    key = uibash.nextKey(termId)
    key != null
      more = uibash.inputFinish(termId)
      more != false
        return
      next

    ; Handle one key here. Do not keep a channel lock across write()/yield.
    key != 'q'
      uibash.stop(termId)
      return

    ; Continue processing other keys in this FIFO batch.
    next
```

The `inputFinish()` check belongs at the empty-FIFO boundary. In FlatL's
conditional syntax, test the returned BOOL explicitly: when it is true, more
keys remain; when false, the handler can return.

## Terminal output, cursor, and redraw

`write()` appends text at the current cursor position. `writeAt()` and
`moveCursor()` use 1-based coordinates. `moveCursorBy()` emits relative cursor
movement and does not query or track the terminal's cursor position. `clearLine`
and `clearScreen` use terminal control sequences. `cursor(termId, false)` hides
the blinking cursor; restore it with `cursor(termId, true)` before leaving if
the application hid it.

The `redrawInterval` option configures the session redraw interval in
milliseconds. It is not a keyboard polling interval. For example:

```flat
term = uibash.createTerm({redrawInterval: 100})
```

`write()`, `writeAt()`, cursor movement, and clear operations append output to
the session buffer. `flush()` is nonblocking; callers should not assume that a
single flush writes the entire buffer if the output backend cannot accept it
all at once.

## Example 1 — minimal terminal lifecycle

```flat
use native uibash

#main
  term = uibash.createTerm()
  uibash.enter(term) == true
  uibash.cursor(term, false) == true
  uibash.clearScreen(term) == true
  uibash.write(term, 'Terminal ready\r\n') == true
  uibash.cursor(term, true) == true
  uibash.exit(term) == true
  uibash.destroyTerm(term) == true
  OK
```

## Example 2 — fixed-area menu

Reserve rows below the shell prompt, move back to the reserved area, and redraw
at the same location. This keeps the command and previous shell output visible.

```flat
use native uibash

#main
  term = uibash.createTerm({redrawInterval: 100})
  uibash.enter(term) == true
  uibash.cursor(term, false) == true
  uibash.write(term, '\r\n\r\n\r\n\r\n\r\n\r\n') == true
  uibash.moveCursorBy(term, 0, -6) == true
  uibash.write(term, 'Menu\r\n  Alfa [x]\r\n  Beta [ ]\r\n  Gamma [ ]\r\nUse w/s, Enter, q\r\n') == true
  ; A real application registers a key handler and waits here.
  uibash.cursor(term, true) == true
  uibash.exit(term) == true
  uibash.destroyTerm(term) == true
  OK
```

## Example 3 — redraw a fixed row

```flat
use native uibash

#main
  term = uibash.createTerm()
  uibash.enter(term) == true
  size = uibash.getSize(term)
  uibash.writeAt(term, 1, 1, 'Progress: [          ] 0%') == true
  uibash.writeAt(term, 1, 1, 'Progress: [#####     ] 50%') == true
  uibash.writeAt(term, 1, 1, 'Progress: [##########] 100%') == true
  uibash.exit(term) == true
  uibash.destroyTerm(term) == true
  OK
```

`writeAt()` overwrites only the characters supplied. Keep replacement strings
at a fixed width or clear the rest of the line with `clearLine(termId, y)`
before writing a shorter value.

## Example 4 — interactive menu lifecycle

The complete working menu examples are maintained alongside the UIBASH PTY
regressions: `test/cases/uibash/025_menu_redraw/program.fl` and
`test/cases/uibash/026_menu_reserved_area/program.fl`. They demonstrate key
navigation, channel-protected selection state, redraw in place, Enter
confirmation, `q` cancellation, `wait()`/`stop()`, subscription cleanup, cursor
restoration, and terminal destruction. Run them on a native interactive
terminal; they are reference examples and cannot run in FLEditor's WASM runtime.

## Cleanup checklist

1. Register handlers only after creating the terminal session.
2. Call `enter()` before terminal output operations.
3. Hide the cursor only when needed, and restore it before exit.
4. Release channel/resource locks before output calls that may yield.
5. On normal completion, call `stop()` so `wait()` can return.
6. Call `off()` to cancel and settle subscriptions.
7. Call `exit()` to restore terminal settings, then `destroyTerm()`.
8. `exit()` and an entered session's `destroyTerm()` automatically reset ANSI colors and styles; explicit reset calls are only needed while the session remains open.
9. Ensure error and early-exit paths also restore the cursor and terminal lease.

## Related

- [Native modules overview](./README.md)
- [Native channel](./channel.md) — shared state used by event handlers
- [Native task](./task.md) — cooperative task execution and event handlers


## Colors and text styles (UIBASH-v44)

Colors accept a standard name (`"red"`, `"green"`, `"brightcyan"`, etc.), an
ANSI 256-color palette index from 0 through 255, or an RGB list containing
exactly three integer components from 0 through 255. RGB is always expressed
as `[r, g, b]`; separate RGB arguments are not supported.

```flat
uibash.setFg(term, [255, 140, 0])
uibash.setBg(term, [30, 30, 30])
uibash.setStyle(term, ["bold", "underline"])
uibash.write(term, "Orange highlighted text")
uibash.unsetStyle(term, "underline")
uibash.resetStyle(term)
uibash.resetColors(term)
```

Style calls accept either one style name or a list of style names. `resetStyle`
leaves foreground and background colors unchanged; `resetColors` leaves text
styles unchanged. These functions emit ANSI SGR sequences, so support depends
on the terminal's ANSI/VT capabilities.
