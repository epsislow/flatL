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
| `proc.closePipe(pg)` | Pipe-group ID | BOOL | Releases the group and detaches its members. Fails while any member is starting/running or while a group wait is active; does not terminate processes or close their individual stream descriptors. |
| `proc.read(processId, stream, maxBytes)` | ID, `stdout` or `stderr`, positive integer byte limit | STRING or NULL | Performs a blocking read and returns up to `maxBytes` raw bytes. Returns `null` at EOF. |
| `proc.write(processId, data)` | ID, STRING byte buffer | NUMBER | Writes the entire byte buffer to the process stdin pipe and returns its byte length. |
| `proc.closeStream(processId, stream)` | ID, `stdin`, `stdout`, or `stderr` | BOOL | Closes the parent-side stream descriptor. Closing stdin sends EOF to the child after buffered data is written. |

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

`closePipe(pg)` rejects a group while it is starting, while any member is still
running, or while `waitPipe()` is active. On success it removes the group and
clears membership on its processes. This allows members of an unstarted group
to be configured or launched individually afterward. Closing a group never
kills a process and does not close the process-level stdin/stdout/stderr
descriptors; those remain owned by their process IDs.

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
