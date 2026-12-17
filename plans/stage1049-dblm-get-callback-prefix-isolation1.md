# Stage1049 – DBLM GET callback prefix isolation

## Goal

Measure only the validation/initialization prefix in `dblm_get_view_to_json()` and compare it with the same prefix followed by FLJ1 view open/root/close. This follows Stage1048, which established the standalone view setup cost on Termux.

## Scope

- Add `bench-dblm-get-callback-prefix`, a standalone microbenchmark.
- The first path mirrors the callback's state/context pointer checks, stored-length overflow guard, `FlatJsonBinaryDoc`/`FlatJsonBinaryValue` initialization, and output-capacity calculation.
- The second path executes the same prefix plus `flat_json_binary_open_fast()`, `flat_json_binary_root()`, and `flat_json_binary_close()`.
- Both paths are invoked through a volatile indirect function pointer to retain a callback-like call boundary.
- Three measured rounds follow one warm-up; default 200,000 iterations per round.
- No serializer, `malloc`, `strlen`, pool allocation, result installation, LMDB calls, or production callback changes are included.

## Interpretation

`guard_init_avg_ns` measures the validation/initialization prefix as a combined unit. `guard_view_close_avg_ns` measures that same prefix plus FLJ1 view setup/close. Their difference is an approximate cross-check of Stage1048, not an exact accounting identity.

The benchmark deliberately does not claim to measure the entire callback remainder. It isolates the small pre-serialization section that remains after the prior exclusions. It is a standalone microbenchmark, not a substitute for the runtime `callback_ns` measurement.

## Run

```sh
make bench-dblm-get-callback-prefix
```

## Compatibility

No DBLM runtime behavior, public API, FLJ1 format, serializer, transaction behavior, durability, or `jsonFormat:0` behavior is changed.
