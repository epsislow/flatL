# Native module `clock`

**Monotonic timing for elapsed-time measurements, profiling, and stopwatches.** `clock` is a core native module, always embedded in the runtime. No `use native clock` declaration is required.

Unlike [`date`](./date.md), which represents calendar time and Unix timestamps, `clock` measures elapsed time using a monotonic source. Its origin is unspecified and must not be interpreted as a date or compared with `date.now()`.

## Functions

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `clock.now()` | — | NUMBER (ms, fractional OK) | **`clock.now`** (internal only) |
| `clock.now_us()` | — | NUMBER (µs) | **`clock.now_us`** (internal only) |
| `clock.create()` | — | NUMBER (resource ID) | **`clock.create`** / **`.alloc`** / **`.limit`** |
| `clock.start(id)` | NUMBER id | — | **`clock.start.id`** |
| `clock.stop(id)` | NUMBER id | — | **`clock.stop.id`** |
| `clock.reset(id)` | NUMBER id | — | **`clock.reset.id`** |
| `clock.elapsed(id)` | NUMBER id | NUMBER (ms) | **`clock.elapsed.id`** |
| `clock.running(id)` | NUMBER id | BOOL | **`clock.running.id`** |
| `clock.lap(id)` | NUMBER id | NUMBER (ms) | **`clock.lap.id`** / **`.stopped`** / **`.alloc`** / **`.limit`** |
| `clock.lapCount(id)` | NUMBER id | NUMBER | **`clock.lapCount.id`** |
| `clock.lapLast(id)` | NUMBER id | NUMBER (ms) | **`clock.lapLast.id`** / **`.empty`** |
| `clock.lapGet(id, index)` | NUMBER id, NUMBER index | NUMBER (ms) | **`clock.lapGet.arg`** / **`.id`** / **`.index`** |
| `clock.lapClear(id)` | NUMBER id | — | **`clock.lapClear.id`** |
| `clock.close(id)` | NUMBER id | — | **`clock.close.id`** |

All stopwatch elapsed and lap values use milliseconds and may contain fractional values. Closed or invalid IDs panic with **`clock.<fn>.id`**.

## Stopwatch example

```text
#main
  sw = clock.create()

  clock.start(sw)
  -- Code to measure
  doSomething()
  clock.stop(sw)

  elapsed = clock.elapsed(sw)
  io.outln('Elapsed: ' + elapsed + ' ms')

  clock.reset(sw)
  clock.close(sw)
```

`clock.create()` returns a numeric resource ID. Multiple stopwatches can be active independently:

```text
#main
  first = clock.create()
  second = clock.create()

  clock.start(first)
  clock.start(second)

  -- Work for both measurements

  clock.stop(first)
  clock.stop(second)

  first_ms = clock.elapsed(first)
  second_ms = clock.elapsed(second)

  clock.close(first)
  clock.close(second)
```

## Laps

`clock.lap(id)` records a split while the stopwatch is running. It returns the duration since the previous lap (or since `start` for the first lap). `clock.lapGet(id, index)` returns the cumulative elapsed time from the stopwatch start to that lap.

```text
#main
  sw = clock.create()
  clock.start(sw)

  -- First stage
  clock.lap(sw) -> first_lap

  -- Second stage
  clock.lap(sw) -> second_lap

  -- Third stage
  clock.lap(sw) -> third_lap
  clock.stop(sw)

  count = clock.lapCount(sw)
  last = clock.lapLast(sw)
  first_total = clock.lapGet(sw, 0)

  io.outln('Lap count: ' + count)
  io.outln('Last lap: ' + last + ' ms')
  io.outln('Elapsed at first lap: ' + first_total + ' ms')

  clock.close(sw)
```

Lap indexes are zero-based: `0` is the first lap, `1` the second, and so on. `lapLast()` returns the duration of the latest lap, while `lapGet()` returns the cumulative time at that lap.

## Resource lifecycle and behavior

- `clock.start(id)` starts a stopped stopwatch. Calling it on an already running stopwatch has no effect.
- `clock.stop(id)` accumulates the current interval. Calling it on an already stopped stopwatch has no effect.
- Starting after stopping resumes from the previously accumulated elapsed time; it does not reset the stopwatch or its lap history.
- `clock.reset(id)` clears elapsed time and all laps and leaves the stopwatch stopped.
- `clock.lap(id)` requires a running stopwatch. It records the cumulative elapsed time and returns the duration since the previous lap.
- `clock.lapClear(id)` clears only the lap history. It does not reset elapsed time or change the running state; the next lap duration is measured from the moment `lapClear()` was called.
- `clock.close(id)` releases the resource. It may be called while running; the stopwatch is discarded without needing a prior `stop()`.
- A closed or otherwise invalid ID panics with **`clock.<fn>.id`** (e.g. **`clock.elapsed.id`**). `mem.infoResId(id, 'clock')` returns `unknown` after close and `sw` while the stopwatch is live.
- Stopwatch IDs belong to the current VM execution. All remaining stopwatch resources are discarded when that execution ends.
- Stopwatch slots and lap records grow dynamically as needed. There is no fixed per-execution stopwatch count or fixed per-stopwatch lap count. Growth is limited by available memory and the numeric resource/index representation; allocation failure is reported as **`clock.create.alloc`** or **`clock.lap.alloc`**. A representational limit reports **`.limit`**. Lap on a stopped watch → **`clock.lap.stopped`**.

## Measuring durations directly

The stopwatch API is optional. For a one-off measurement, subtract two readings:

```text
use native math

#main
  start = clock.now()

  -- Code to measure
  doSomething()

  end = clock.now()
  elapsed = math.calc('end - start')
  io.outln(elapsed)
```

For finer reporting, use microseconds:

```text
use native math

#main
  start = clock.now_us()

  -- Code to measure
  doSomething()

  end = clock.now_us()
  elapsed = math.calc('end - start')
  io.outln(elapsed)
```


## Important behavior

- The clock is **monotonic**: it does not follow wall-clock adjustments, daylight-saving changes, or `date.run_offset`.
- The starting value is arbitrary and may differ between processes and machines.
- Only differences between `clock.now()` / `clock.now_us()` readings are meaningful.
- `clock.now()` returns milliseconds as a NUMBER and may contain a fractional part (for example, `12.375`).
- `clock.now_us()` returns microseconds as a NUMBER.
- Microsecond units do not guarantee one-microsecond hardware or operating-system resolution. Actual precision depends on the platform and runtime.

## Platform implementation

| Platform | Source |
|----------|--------|
| Windows | `QueryPerformanceCounter` |
| POSIX platforms | `clock_gettime(CLOCK_MONOTONIC)` |
| WebAssembly | Monotonic source provided by the host runtime where available |

## `date` versus `clock`

| Module | Purpose | Typical use |
|--------|---------|-------------|
| `date` | Calendar time / Unix timestamps | Dates, formatting, parsing, scheduling |
| `clock` | Monotonic elapsed time | Benchmarks, profiling, timeouts, durations, stopwatches |

Do not use `date.now()` to measure short operations: it has second-level granularity. Multiplying a `date` timestamp by 1000 changes the unit, not the precision.

## Source layout

| File | Role |
|------|------|
| `src/common/flat_time.c` | Cross-platform monotonic clock |
| `src/lib/mod_date.c` | Native handlers for `clock.*` and `date.*` |
| `src/lib/native_plugin_host.c` | Embedded native registration |
| `src/common/vm.c` | Per-execution stopwatch resource lifetime |

## Tests

**`test/cases/clock/`** — monotonic readings, unit consistency, stopwatch lifecycle, dynamic growth beyond 64 stopwatches and 256 laps, lap recording, closed-ID (**`clock.elapsed.id`**), lap-on-stopped (**`.stopped`**), empty **`lapLast`**, and out-of-range **`lapGet`**.

## Function behavior in detail

| Function | Exact behavior |
|----------|----------------|
| `now()` | Reads the monotonic source and returns milliseconds as NUMBER. The origin is process/runtime-specific and is not a Unix timestamp. |
| `now_us()` | Reads the same monotonic time base in microseconds. Use differences, not absolute values. |
| `create()` | Allocates the first free stopwatch slot, growing the slot table as needed, and returns its numeric ID. There is no fixed live-stopwatch count. |
| `start(id)` | Starts a stopped watch. If already running, it is a no-op; previously accumulated time and lap history are retained. |
| `stop(id)` | Accumulates the current running interval. If already stopped, it is a no-op. |
| `reset(id)` | Clears accumulated elapsed time and lap history and leaves the watch stopped. |
| `elapsed(id)` | Returns accumulated time plus the current interval if the watch is running. It does not stop the watch. |
| `running(id)` | Reports whether the watch is currently running. |
| `lap(id)` | Requires a running watch. Grows lap storage as needed, stores cumulative elapsed time since the original start/resume timeline, and returns the interval since the preceding lap (or since start / the most recent `lapClear`). |
| `lapCount(id)` | Returns the number of stored lap records. |
| `lapLast(id)` | Returns the most recent lap interval, not the cumulative elapsed time at that lap. It panics with `.empty` when no lap is stored. |
| `lapGet(id, index)` | Returns the cumulative elapsed time recorded at the zero-based lap index. |
| `lapClear(id)` | Drops all lap records without resetting elapsed time or changing running/stopped state. The next lap interval starts at the time `lapClear` is called. |
| `close(id)` | Releases the slot immediately, including when the watch is still running. The ID is no longer valid afterwards. |

Stopwatch IDs must be integral and in the live ID range. Every operation other than `create`, `now`, and `now_us` validates that the referenced slot is currently live. `lapGet` separately validates the lap index against the current lap count. Lap storage grows dynamically as records are added. `lapClear()` releases the stored lap buffer and resets the lap baseline.

## Worked example — pause, resume, and lap reset

```text
#main
  sw = clock.create()
  clock.start(sw)
  -- First measured section
  clock.lap(sw) -> first
  clock.stop(sw)

  -- Work that should not be included in the elapsed measurement

  clock.start(sw)
  clock.lapClear(sw)
  -- Second measured section
  clock.lap(sw) -> second
  clock.stop(sw)

  total = clock.elapsed(sw)
  io.outln(first)
  io.outln(second)
  io.outln(total)
  clock.close(sw)
  OK
```

The stopped interval is excluded from `total`. Because `lapClear` resets the lap baseline at resume time, `second` measures only the interval since the second `start` (up to the second `lap`).
