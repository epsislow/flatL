# Suite `flc_fb_dense`

Regression tests for FB Dense in `.fl` (`&` packets, `@fb:pool` / `@fb:natives` / `@fb:slots` / `@fb:defs`), compiled with `flc` and run with `flvm` or `--dump-ir` as each `case.toml` specifies.

```bash
./bin/run_tests flc_fb_dense -v
```

Cases are numbered **#1–#42** in this suite (formerly under `flc` as #035–#060 for #1–#26). Category **`default`** — included in `make test`.

| # | Topic |
|---|--------|
| 27 | Equiv sparse `program.fl` + `program_dense.fl` (`cmp` on `.fb` + run) |
| 28–29 | `gu !=` / `gu <` at runtime |
| 30 | Guard fail → FAIL |
| 31–33 | Terminals `rt` / `nx` / `fl` in execution |
| 34 | `na` with two operands |
| 35–36 | Bad `p99` / `s99` catalog refs |
| 37 | `.fmod` with `@fb:*` + `&` in export |
| 38–40 | `as s0 s1`, `cb` without `->`, `fc` bad tag |
| 41 | Two linked `.fmod` units retain independent dense catalogs |
| 42 | `--dump-ir` exposes structured `as` / `na` / `gu` operands and literal fallback |
