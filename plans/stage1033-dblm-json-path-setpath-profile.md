# Stage1033 — DBLM JSON Path `setPath()` phase profiling

## Goal

Identify which parts of `dblm.setPath()` account for its measured latency before attempting an optimization. Keep normal runtime behavior and output unchanged unless the opt-in profile environment variable is enabled.

## Implementation

- Add opt-in native timing controlled by `FLAT_DBLM_JSON_PATH_PROFILE=1`.
- Aggregate timings per process and print one `DBLM-JSON-PATH-PROFILE` record at process exit, avoiding one diagnostic line per mutation.
- Split successful `setPath()` calls into:
  - `load`: primary-record read plus JSON text parse / FLJ1 decode;
  - `parse`: parse replacement JSON value;
  - `modify`: copy-on-write path mutation;
  - `stringify`: serialize the changed tree to canonical JSON text;
  - `store`: regular `flat_dblm_set()` write path, including format-1 encode, index maintenance, and LMDB commit.
- Report call count, aggregate phase times, aggregate total, average total, and source/replacement byte totals.
- Extend `dblm_json_path_compare.sh` to accept the profile record on stderr only when profiling is explicitly enabled. Other stderr remains a failure.
- Make the benchmark heartbeat loop recognize an exited Linux/Termux zombie child before calling `wait`, preventing `kill -0` from keeping the loop alive after the process has finished.
- No changes to the DBLM API, index semantics, durability, autocommit, or default timing behavior.

## Validation

- Native Clang build: `make -B -j2 CC=clang jwt=0 bin/flvm` passed.
- GCC strict syntax check (`-Wall -Wextra -Werror`) for `src/lib/mod_dblm.c` passed.
- Benchmark shell syntax check passed.
- Linux/Termux profile run with three measured rounds and no warm-up exited successfully; profile summaries were emitted for both formats and the benchmark ended with `correctness=PASS`.
- Focused DBLM regression selection #224–#238: 15 passed, 0 failed.
- Profile smoke: 100 rows, three measured rounds, no warm-up, formats 0 and 1; benchmark ended with `DBLM-JSON-PATH-DONE|correctness=PASS|timing_thresholds=none` and emitted one profile aggregate per process.

## Initial profile observation

On the 100-row smoke, `store` dominated `setPath()` time in both formats (roughly 96–98% of measured phase total). `load`, replacement parsing, copy-on-write modification, and stringify were comparatively small. The `store` phase intentionally includes the regular DBLM write path, so this stage does not yet distinguish binary encoding, secondary-index maintenance, and LMDB commit. Those require a deeper follow-up measurement before choosing an optimization.

The 100-row profile is diagnostic only and is not a representative performance claim. Keep the 2,000-row three-round Termux measurements from Stage1032 as the clean baseline; do not compare instrumented timings directly to them.
