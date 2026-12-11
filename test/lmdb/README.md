# DBLM Stage855 LMDB probe

This probe is intentionally independent of the FlatL native-module registry. It checks whether the selected real LMDB source can open and use an environment on the target filesystem/runtime.

The upstream source directory must contain `lmdb.h`, `mdb.c`, `midl.h`, and `midl.c`. By default the script expects `external/lmdb`; set `LMDB_ROOT=/path/to/liblmdb` to test another checkout without copying it into the repository.

Run native:

```sh
./test/lmdb/run_probe.sh native
```

Run Emscripten + Node using the default MEMFS:

```sh
./test/lmdb/run_probe.sh wasm
```

A successful WASM run proves only the operations exercised by this probe in the selected Emscripten/Node configuration. Browser persistence, IDBFS/WasmFS behavior, pthread concurrency, and FlatL runtime lifecycle remain separate tests.
