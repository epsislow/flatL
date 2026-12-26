# proc — native process configuration

`proc` is an optional native module for Linux and Android (including Termux).
It is not available on Windows or WASM. It provides numeric process IDs,
pre-start configuration, individual process execution, and linear pipe-group
topology. Pipe-group OS execution is added in a later stage.

```flat
use native proc

#main
  p = proc.create()
  proc.setExecutable(p, '/usr/bin/echo')
  proc.setArgs(p, ['hello', 'world'])
  proc.setCwd(p, '/')
  proc.setEnv(p, 'APP_MODE', 'test')
  proc.setStdin(p, 'inherit')
  proc.setStdout(p, 'pipe')
  proc.setStderr(p, 'inherit')
  copy = proc.clone(p)
  a = proc.create()
  b = proc.create()
  c = proc.create()
  pg = proc.pipeTo(a, b)
  proc.addPipeTo(pg, c)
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

All three streams default to `inherit`. Setters replace configuration and return
`true` on success. Unknown IDs, malformed arguments, invalid stream modes, and
allocation failures raise a `proc.*` native error. Process IDs are runtime-local
numeric values, not OS PIDs or special FlatL value types.

`clone()` copies the executable, arguments, working directory, environment
overrides, and stream modes at the moment it is called. Later changes to either
process do not affect the other. The clone is unstarted and receives a new ID.

The executable is configured separately from the argument list. The argument
list contains arguments passed to that executable; it does not include a shell
command string. Shell execution is not implicit.

## Linear pipe groups

`pipeTo(a, b, ...)` creates a runtime-local numeric pipe-group ID and records
the ordered topology `a.stdout -> b.stdin -> ...`. `addPipeTo(pg, c, d, ...)`
appends only new processes to the tail. A group can contain at most 64 processes.
The topology is linear: no branching, fan-out, or process reuse. A process may
belong to only one group. `clone()` never copies group membership.

This stage records and validates topology only. The OS pipes are created and
the group is launched by `proc.runPipe()` in the following implementation
stage. Until then, a process assigned to a group cannot be started with
`proc.run()`; this prevents bypassing the declared pipeline topology. Process
configuration setters remain available until a process is started.

## Build and tests

The module is built into native Linux/Android `flvm` and is declared per source
file with `use native proc`. Run its suite with:

```sh
bin/run_tests proc
```

The first implementation stages deliberately exclude Windows and WASM.
