# DBLM practical workflow (FLEditor)

Open `21_practical_workflow.fl` in FLEditor and Run it with a WASM build that
includes DBLM (`make -f Makefile.wasm dblm=1`). The project must also contain
`products.jsonl` beside the program, as it does in this example folder.

The program resets its dedicated demo environment so every run is repeatable.
It imports the JSONL fixture, creates and builds `by_status` and `by_category`,
runs a nested AND/OR query, writes the complete `EXPLAIN ANALYZE` result to
`query-analysis.jsonl`, and demonstrates `delWhere`, `delPrefixKeys`, `clear`,
and `reset`.

**WASM storage note:** DBLM uses the same LMDB implementation in WASM, but
FLEditor does not currently persist/export LMDB environment directories as
IndexedDB project assets. Treat this example's LMDB environment as runtime
filesystem data, not as a durable project database. The JSONL input and report
file are ordinary project MEMFS files.

# DBLM query budget options

Open `23_query_budget_options.fl` in FLEditor and run it with a WASM build
that includes DBLM (`make -f Makefile.wasm dblm=1`). It demonstrates the
`queryMaxCandidates` and `queryMaxBytes` options passed to `dblm.open()`. The
example resets its dedicated database before creating the sample records and
secondary indexes, so repeated runs are deterministic.
