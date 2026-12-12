# LMDB runtime probes

These probes are intentionally independent of the FlatL native-module registry. They check the selected real LMDB source against the target runtime/filesystem. The source directory must contain `lmdb.h`, `mdb.c`, `midl.h`, and `midl.c`. Set `LMDB_ROOT=/path/to/liblmdb` when the source is not at `external/lmdb`.

## Run the complete probe set

Run all probes under Emscripten + Node (default):

```sh
LMDB_ROOT="$HOME/lmdb/libraries/liblmdb" sh test/lmdb/run_all_probes.sh wasm
```

Run the same probes natively:

```sh
LMDB_ROOT="$HOME/lmdb/libraries/liblmdb" sh test/lmdb/run_all_probes.sh native
```

The combined runner executes:

1. The Stage 870 consecutive-transaction `MDB_WRITEMAP` regression probe.
2. The Stage 871 advanced probe against both standard and `MDB_WRITEMAP` environments. It covers repeated transaction batches, automatic map growth after `MDB_MAP_FULL`, aborted transaction visibility, `MDB_NOOVERWRITE`/`MDB_KEYEXIST`, reader snapshot stability across a writer commit, updates, deletes, cursor traversal, `mdb_env_sync()`, and close/reopen persistence.
3. The Stage 872 clean-close recovery/durability probe in both standard and `MDB_WRITEMAP` modes. It performs four environment open cycles, verifies committed records after reopen, confirms aborted writes remain absent, and checks committed updates/deletes after another forced sync and reopen.
4. The Stage 873 forced-process-termination probe in standard and `MDB_WRITEMAP` modes. A child process commits and syncs a baseline, leaves a second write transaction uncommitted, and is forcibly killed. A fresh process verifies the committed record survived, the uncommitted record is absent, and the environment accepts and persists a new transaction.
5. The Stage 874 transaction-phase crash matrix in standard and `MDB_WRITEMAP` modes. It forcibly terminates a child before its first write, after several uncommitted writes, immediately after commit, and after commit without an explicit `mdb_env_sync()`. A fresh process verifies the expected transaction state and confirms the environment remains writable.
6. The independent shared-mapping `mmap()`/`msync()` probe.
7. The independent file-locking `fcntl()` probe.

Each probe prints its own `PASS` line. The runner prints a final `PASS` only if every stage succeeds. It removes its test database directories so repeated runs start cleanly.

## Individual probes

```sh
sh test/lmdb/run_probe.sh wasm
sh test/lmdb/run_mmap_probe.sh wasm
sh test/lmdb/run_lock_probe.sh wasm
sh test/lmdb/run_recovery_probe.sh wasm
sh test/lmdb/run_crash_probe.sh wasm
sh test/lmdb/run_crash_phase_probe.sh wasm
```

## Scope and limitations

A successful WASM run proves only the operations exercised by these probes in the selected Emscripten/Node configuration. Stages 873 and 874 simulate abrupt process termination under Node.js; they do not simulate power loss or storage-device failure. Stage 874 covers selected transaction phases, including commit without an explicit environment sync. Browser persistence (IDBFS/WasmFS), browser reload recovery, pthread concurrency, multi-process writer contention, and FlatL runtime lifecycle remain separate tests. Native success is useful for checking the probe logic but does not replace a real Emscripten/WASM run.
