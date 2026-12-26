# proc — native process management

`proc` is an optional native module for Linux and Android (including Termux).
It is not available on Windows or WASM. It provides runtime-local numeric
process IDs, pre-start configuration, individual process execution, and linear
pipe groups backed by real OS pipes.

```flat
use native proc

#main
  p = proc.create()
  proc.setExecutable(p, 'echo')
  proc.setArgs(p, ['hello', 'world'])
  proc.setStdout(p, 'pipe')
  proc.run(p)
  proc.wait(p)

  a = proc.create()
  b = proc.create()
  c = proc.create()
  proc.setExecutable(a, 'printf')
  proc.setArgs(a, ['alphabeta'])
  proc.setExecutable(b, 'tr')
  proc.setArgs(b, ['a-z', 'A-Z'])
  proc.setExecutable(c, 'rev')
  pg = proc.pipeTo(a, b)
  proc.addPipeTo(pg, c)
  proc.runPipe(pg)
  proc.wait(a)
  proc.wait(b)
  proc.wait(c)
  OK
```

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `proc.create()` | None | NUMBER — process ID | Creates an unstarted process configuration. |
| `proc.clone(processId)` | Positive safe-integer NUMBER ID | NUMBER — new process ID | Copies the source process's current configuration. It does not copy runtime state, OS PID, streams, or pipe-group membership. |
| `proc.setExecutable(processId, executable)` | ID, non-empty STRING | BOOL | Replaces the executable path. |
| `proc.setArgs(processId, args)` | ID, LIST of STRING | BOOL | Replaces the complete argument list. An empty list clears it. |
| `proc.setCwd(processId, path)` | ID, non-empty STRING | BOOL | Sets the working directory. |
| `proc.setEnv(processId, name, value)` | ID, non-empty STRING name, STRING value | BOOL | Adds or replaces one environment override. Names cannot contain `=`; empty values are allowed. |
| `proc.unsetEnv(processId, name)` | ID, non-empty STRING name | BOOL | Marks the name as absent in the child environment, even if it exists in the inherited environment. |
| `proc.setStdin(processId, mode)` | ID, `pipe`, `inherit`, or `ignore` | BOOL | Selects stdin handling. |
| `proc.setStdout(processId, mode)` | ID, `pipe`, `inherit`, or `ignore` | BOOL | Selects stdout handling. |
| `proc.setStderr(processId, mode)` | ID, `pipe`, `inherit`, or `ignore` | BOOL | Selects stderr handling. |
| `proc.run(processId)` | Process ID | BOOL | Starts one process that does not belong to a pipe group. |
| `proc.pid(processId)` | Process ID | NUMBER or NULL | Returns the OS PID after successful start. |
| `proc.wait(processId)` | Process ID | BOOL | Blocks until the process exits. |
| `proc.tryWait(processId)` | Process ID | BOOL | Returns whether the process has exited, without blocking. |
| `proc.exitCode(processId)` | Process ID | NUMBER or NULL | Returns the exit code after termination. A signal exit is represented as `128 + signal`. |
| `proc.isRunning(processId)` | Process ID | BOOL | Reports whether the process is currently running. |
| `proc.hasRun(processId)` | Process ID | BOOL | Reports whether OS execution successfully started at least once. |
| `proc.pipeTo(a, b, ...)` | At least two process IDs | NUMBER — pipe-group ID | Creates a linear pipeline in the supplied order. |
| `proc.addPipeTo(pg, c, d, ...)` | Pipe-group ID and process IDs | BOOL | Appends new, ungrouped processes to the pipeline tail. |
| `proc.runPipe(pg)` | Pipe-group ID | BOOL | Creates the OS pipes and starts every process in the group. |
| `proc.waitPipe(pg)` | Pipe-group ID | BOOL | Blocks until every member that successfully started has terminated. Repeated calls are safe. |
| `proc.pipeExitCode(pg)` | Pipe-group ID | LIST of NUMBER or NULL | Returns one entry per member, in pipeline order. Entries are `null` until that member has terminated, and remain `null` for members that never started. |
| `proc.closePipe(pg, timeoutMs?)` | Pipe-group ID, optional timeout in milliseconds (default 5000) | BOOL | Sends SIGTERM to all live members, waits using one shared deadline, then releases the group and detaches its members. Raises `proc.closePipe.timeout` if any member is still running; it does not send SIGKILL. Process IDs/configurations remain available after group closure. |
| `proc.forceClosePipe(pg)` | Pipe-group ID | BOOL | Sends SIGKILL to all live members, waits until all are reaped, then releases the group and detaches its members. Process IDs/configurations remain available for inspection or individual cleanup. |
| `proc.read(processId, stream, maxBytes)` | ID, `stdout` or `stderr`, positive integer byte limit | STRING or NULL | Performs a blocking read and returns up to `maxBytes` raw bytes. Returns `null` at EOF. |
| `proc.write(processId, data)` | ID, STRING byte buffer | NUMBER | Writes the entire byte buffer to the process stdin pipe and returns its byte length. |
| `proc.closeStream(processId, stream)` | ID, `stdin`, `stdout`, or `stderr` | BOOL | Closes the parent-side stream descriptor. Closing stdin sends EOF to the child after buffered data is written. |
| `proc.terminate(processId)` | Process ID | BOOL | Sends `SIGTERM` to a running process. Does not wait for termination. |
| `proc.kill(processId)` | Process ID | BOOL | Sends `SIGKILL` to a running process. Does not wait for termination. |
| `proc.signal(processId, signal)` | Process ID, signal number or symbolic name | BOOL | Sends a POSIX signal. Symbolic names are uppercase, with or without the `SIG` prefix (for example `TERM` or `SIGTERM`). |
| `proc.close(processId, timeoutMs?)` | Process ID, optional timeout in milliseconds (default 5000, range 0–86400000) | BOOL | Sends SIGTERM, waits for exit, then releases the process. Raises `proc.close.timeout` if the timeout expires; it does not send SIGKILL. |
| `proc.forceClose(processId)` | Process ID | BOOL | Sends SIGKILL to a running process, waits until it is reaped, then releases its resources. Also releases an unstarted or already-exited process. |

All three streams default to `inherit`. Setters replace configuration and return
`true` on success. Unknown IDs, malformed arguments, invalid stream modes, and
allocation failures raise a `proc.*` native error. Process and pipe-group IDs
are runtime-local numeric values, not OS PIDs or special FlatL value types.

`clone()` copies the executable, arguments, working directory, environment
overrides, and stream modes at the moment it is called. Later changes to either
process do not affect the other. The clone is unstarted and receives a new ID.

The executable is configured separately from the argument list. The argument
list contains arguments passed to that executable; it does not include a shell
command string. Shell execution is not implicit. Executables without `/` in
their name are resolved through the configured child `PATH` (or `/bin:/usr/bin`
when no PATH is present).


## Runtime shutdown

Processes owned by a runtime participate in the runtime's existing shutdown
coordinator. No separate proc shutdown worker or timeout is introduced.

- During `DRAIN`, FlatL sends `SIGTERM` to every running child process and
  waits for children to exit and for existing proc event-monitor threads to
  finish. There is no automatic timeout and no automatic `SIGKILL`.
- During `CANCEL`, FlatL sends `SIGKILL` to running child processes and asks
  existing proc event-monitor threads to stop. Runtime shutdown waits until
  children have been reaped and monitor threads have finished.
- New child processes cannot be started after the owning runtime has entered
  `DRAIN` or `CANCEL`.
- The existing runtime cleanup remains responsible for joining native threads,
  releasing activity leases, and destroying the Event Broker/runtime state.

These rules apply to individual processes and to every process in a pipeGroup.
The runtime does not change the process-level `close()` timeout behavior: an
explicit `proc.close()` timeout raises panic and never escalates to `SIGKILL`.

## Signals and process cleanup

`terminate()` sends `SIGTERM`; `kill()` sends `SIGKILL`. Both return after the
signal has been sent and do not wait for the process to exit. Use `wait()` or
`tryWait()` to observe completion. `signal()` accepts a numeric POSIX signal
number or an uppercase symbolic name such as `TERM`, `SIGTERM`, `KILL`, or
`SIGUSR1`. Signal `0` may be supplied numerically for the POSIX existence and
permission check.

These operations target one process at a time, including a member of a pipe
group. They do not automatically signal the other members of that group.

`close(processId, timeoutMs?)` requests graceful process termination. For a
running process it sends `SIGTERM` and waits up to the supplied timeout (default
5000 ms). If the process exits in time, `close()` joins its event monitor,
closes remaining parent-side stream descriptors, removes the runtime-local
process ID, and returns `true`. If the timeout expires, it raises the recoverable
native panic `proc.close.timeout`; it does not send `SIGKILL` and does not release
the process configuration. The process remains registered and can be inspected,
waited on, closed again, or passed to `forceClose()` from a panic handler.
Timeout values are integer milliseconds from 0 through 86400000. A zero timeout
sends `SIGTERM` and performs an immediate completion check.

`forceClose(processId)` sends `SIGKILL` if the process is still running, waits
until the child has actually been reaped, then joins its event monitor and
releases its stream descriptors and process ID. It also releases an unstarted
or already-exited process. Neither close operation accepts a process that
belongs to a pipe group; use the group-level close operation for those members.
Both operations reject a process while it is starting or has an explicit
`wait()` or manual stream operation in progress. If an asynchronous event
monitor exists, it is stopped and joined before its `ProcConfig` is freed; any
not-yet-delivered output events may be discarded. After a successful close,
the ID is no longer valid.

## Linear pipe groups

`pipeTo(a, b, ...)` creates a runtime-local numeric pipe-group ID and records
the ordered topology `a.stdout -> b.stdin -> ...`. `addPipeTo(pg, c, d, ...)`
appends only new processes to the tail. A group can contain at most 64 processes.
The topology is linear: no branching, fan-out, or process reuse. A process may
belong to only one group. `clone()` never copies group membership.

`runPipe(pg)` creates all inter-process OS pipes before launching any member,
then starts the processes in pipeline order without waiting for an upstream
process to finish. Parent-side copies of the internal pipe descriptors are
closed after launch so EOF and broken-pipe behavior work normally. The first
process's stdin and the last process's stdout use their configured stream
modes; each intermediate connection overrides the corresponding member
stdin/stdout modes. Each process's stderr remains independently configured.

A successful call means every member passed its `exec` step. A fork/setup/exec
failure causes already-created children to be terminated and reaped; no child
is intentionally left running. If some members had already passed `exec`
before another member's exec failed, those members are still reported as
having run and expose their resulting exit status. The failed member does not
report `hasRun()`. A group cannot be started a second time after successful
launch. A process assigned to a group cannot be started with `proc.run()`.

`waitPipe(pg)` waits for all members that successfully passed `exec`; it also
coordinates with an individual `proc.wait()` already in progress, avoiding a
double `waitpid()`. Calling it again after completion succeeds immediately.
`pipeExitCode(pg)` polls each member and returns an ordered list; a member
that has not started or has not yet exited has a `null` entry. A non-zero exit
status is an ordinary process result, not a pipe-group error.

`closePipe(pg, timeoutMs?)` gracefully closes an active group. It sends
`SIGTERM` to every live member before waiting for any member, then waits against
one shared monotonic deadline (default 5000 ms, range 0–86400000). If the
deadline expires while at least one member is still running, it raises the
recoverable native panic `proc.closePipe.timeout`; it does not send `SIGKILL`,
does not detach the group, and leaves all process IDs and the group available
for `forceClosePipe()` or another close attempt. The timeout is common to the
whole group, not a separate timeout per process.

`forceClosePipe(pg)` sends `SIGKILL` to all live members and waits until all
started children are reaped. Both group-close operations then wait for existing
event monitors to finish naturally (including draining subscribed output to
EOF), remove the group topology, and clear membership on each process. They
preserve the individual process IDs/configurations and exit statuses, allowing
`exitCode()`, stream inspection, or a later individual `close()` after the
group has been detached. They do not close process-level stream descriptors.

If a group has never successfully started any member, `closePipe()` and
`forceClosePipe()` simply release the group topology immediately: no signals,
wait, timeout, or panic occur, and member process IDs/configurations remain
available for individual use. A process cannot be closed individually while
it still belongs to a pipe group. After successful group closure, members are
detached and can be individually closed. Both group-close operations reject a
group that is starting, already closing, has an active `waitPipe()`, or has
members with an in-flight manual stream operation or individual wait.

The `pipe` mode creates and retains the parent-side stream descriptor. `read()`
accepts only `stdout` and `stderr`; it blocks until at least one byte is
available or EOF is reached. The returned STRING is a byte buffer: its length
is authoritative, embedded NUL bytes are preserved, and no UTF-8 conversion is
performed. `maxBytes` must be between 1 and 16 MiB.

`write()` sends the complete STRING byte buffer to stdin and returns its byte
length. It blocks as needed and reports a broken pipe as a native error rather
than allowing SIGPIPE to terminate the FlatL process. Operations on the same
stream are serialized, so concurrent writes do not interleave. `closeStream()`
explicitly closes a parent-side endpoint; in particular, closing stdin is how
the caller sends EOF to a child that reads until end-of-input. Closing a stream
waits for any in-flight operation on that endpoint to finish. A stream
belonging to an internal pipe-group edge is not exposed as a parent-side
endpoint. Streams are not closed automatically by `wait()`; callers should
close them when finished. When a child writes to both stdout and stderr, callers
should drain both streams concurrently (or redirect one) to avoid the child
blocking on a full pipe.

## Build and tests

The module is built into native Linux/Android `flvm` and is declared per source
file with `use native proc`. Run its suite with:

```sh
bin/run_tests proc
```

The first implementation stages deliberately exclude Windows and WASM.

## Asynchronous events

`proc` publishes process events through the existing Runtime Event Broker. Register
handlers with `task.spawnFor()` before starting the process whenever possible:

```flat
use native proc
use native task

#main
  p = proc.create()
  proc.setExecutable(p, 'sh')
  proc.setArgs(p, ['-c', 'printf hello; printf warning >&2'])
  proc.setStdout(p, 'pipe')
  proc.setStderr(p, 'pipe')
  task.spawnFor(p, 'proc.proc', 'stdout', #onStdout)
  task.spawnFor(p, 'proc.proc', 'stderr', #onStderr)
  task.spawnFor(p, 'proc.proc', 'exit', #onExit)
  task.spawnFor(p, 'proc.proc', 'error', #onError)
  proc.run(p)
  OK

#onStdout(bytes)
  io.outln(bytes)
  OK
```

The `proc.proc` events are `stdout`, `stderr`, `exit`, and `error`. Output events
carry raw byte STRING chunks; `exit` carries the numeric exit code. A nonzero exit
is a normal process result, not an `error` event. `error` carries a diagnostic
STRING for asynchronous stream-read or event-publication failures.

For a pipe group, `task.spawnFor(pg, 'proc.pipe', 'exit', #handler)` receives one
LIST containing member exit codes in pipeline order (with `null` for members
that never started). The `proc.pipe` `error` event reports asynchronous member
stream errors. A process's stdout connected to the next pipeline member is an
internal edge and does not produce a stdout event; only exposed parent-side
stdout/stderr endpoints can produce output events.

For each stdout/stderr endpoint, event delivery and `proc.read()` are mutually
exclusive consumers. If an event subscription is present when monitoring starts,
that endpoint is reserved for event delivery. If `proc.read()` claims it first,
no output events are emitted for that endpoint. Subscribe before `run()` or
`runPipe()` to avoid this race. Event handlers execute as ordinary FlatL tasks;
native monitor threads only read bytes and publish to the broker. They never
execute VM code. Runtime activity leases keep the scheduler alive while a
started process can still publish events. A `task.spawnFor()` subscription with
`overflow: 'wait'` applies backpressure to the native reader rather than dropping
that chunk.

### Event backpressure and shutdown

When a `task.spawnFor()` subscription uses `overflow: 'wait'`, the native
monitor thread retries publication while the runtime is running and the process
monitor remains active. If runtime cancellation begins, or owner teardown asks
the monitor to stop, a blocked publication attempt is abandoned. This ensures
that a full subscriber queue cannot prevent process-monitor threads from
exiting and releasing their runtime activity leases. During cancellation,
remaining child processes are terminated by the existing process teardown path;
no FlatL code is executed on the monitor thread.
