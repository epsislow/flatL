# Native module `math.stats`

Descriptive statistics on **lists of numbers**. **Optional** — declare before use:

```text
use native math.stats with stats
```

For **sum**, **min**, **max**, and **e**, use module **`math`** (`sum`, `min`, `max`, `num_e`). For list helpers, use **`list`**.

## Syntax

Calls use the usual native forms:

| Form | Example |
|------|---------|
| Arrow binding | `stats.mean(xs) -> m` |
| Assignment (alias form) | `m = stats.mean(xs)` |
| Canonical name (without alias declaration) | `math.stats.median(xs) -> med` |
| Alias (with `with stats`) | `stats.var(xs, 3) -> v` |

**Input:** a **LIST** whose elements are **NUMBER**. Empty lists, non-numeric elements, or bad divisors produce I/O error (same family as other natives).

## Functions (one list argument)

| Call | Returns | Description |
|------|---------|-------------|
| `mean(xs)` | NUMBER | Arithmetic mean |
| `median(xs)` | NUMBER | Middle value (sorted; average of two middles if even length) |

### Example

```text
use native math.stats with stats

#main
  xs = [1, 2, 3, 4]
  stats.mean(xs) -> m
  stats.median(xs) -> med
  io.outln(m)
  io.outln(med)
  OK
```

Output:

```text
2.5
2.5
```

## Functions (list + divisor)

| Call | Returns | Description |
|------|---------|-------------|
| `var(xs, n)` | NUMBER | Variance: Σ(xᵢ − mean)² / **n** |
| `stdev(xs, n)` | NUMBER | √(var(xs, n)) |

**`n`** is the **divisor you choose** (must be > 0). The VM does not infer list length.

| Goal | Typical `n` |
|------|-------------|
| Population variance | number of elements |
| Sample variance | number of elements − 1 |

### Example (sample variance, 4 values)

```text
use native math.stats with stats

#main
  xs = [1, 2, 3, 4]
  stats.var(xs, 3) -> v
  stats.stdev(xs, 3) -> s
  io.outln(v)
  io.outln(s)
  OK
```

Runnable example: [`examples/math_stats_summary.fl`](../../examples/math_stats_summary.fl).

## Source layout

| File | Role |
|------|------|
| `src/lib/mod_math_stats.c` | Handlers |
| `src/lib/plugin_math_stats_entry.c` | Plugin entry |
| `include/flat_native.h` | IDs `FLAT_NATIVE_MATH_STATS_*` |

Build: **`bin/libflat_math_stats.so`** on Unix (`make all`); Windows links handlers statically into `flvm` until plugin load is ported.

## Argument validation, limits, and calculation details

All four functions require a non-empty LIST. Every direct list element must be
a NUMBER; nested lists, OBJECTs, STRINGs, and other values are rejected. The
implementation copies the input values into a bounded temporary array, so the
list length cannot exceed `FLAT_LIST_MAX_ELEMS` (1024). The input list is not
modified.

`mean(xs)` sums values in their existing list order using ordinary sequential
floating-point addition, then divides by the element count. `median(xs)` sorts
a private copy in ascending numeric order; the caller's list order is
unchanged. For an even element count, it averages the two central values.

`var(xs, n)` computes the sum of squared deviations from the arithmetic mean
and divides by the supplied positive NUMBER `n`. `stdev(xs, n)` returns the
square root of that variance. The divisor is not inferred, required to be an
integer, or checked against the list length: choosing population (`count`) or
sample (`count - 1`) variance is the caller's responsibility. The handler rejects a divisor when `n <= 0`; it does not separately reject
non-finite numeric values such as NaN or infinity.

The implementation does not add a special NaN/infinity policy. Non-finite
NUMBER inputs or arithmetic overflow therefore follow the runtime's numeric
representation and C floating-point behavior. For ordinary finite data, the
usual population/sample formulas apply.

## Example: population and sample statistics

```text
use native math.stats with stats

#main
  readings = [2, 4, 4, 4, 5, 5, 7, 9]
  stats.mean(readings) -> average
  stats.median(readings) -> middle
  stats.var(readings, 8) -> population_variance
  stats.stdev(readings, 8) -> population_stdev
  stats.var(readings, 7) -> sample_variance
  io.outln(average)
  io.outln(middle)
  io.outln(population_variance)
  io.outln(population_stdev)
  io.outln(sample_variance)
  OK
```

Expected output (the last line is approximately 4.5714285714):

```text
5
4.5
4
2
4.571428571428571
```

The `8` and `7` divisors are explicit choices for population and sample
variance; they are not special modes in the native API.
