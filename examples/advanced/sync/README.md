# Advanced Sync examples

## Parallel processing

`parallel_processing.fl` splits a batch of twenty work items across four
independent FlatL tasks. Each worker processes five items and yields between
items so other workers can make progress. A runtime-owned atomic counter
aggregates completed items across task VMs, while a `sync.wg*` WaitGroup
registers the task IDs, seals registration and joins all workers before the
main task reads the result. The expected output is `workers=4` and
`processed=20`.

The example uses only public Task and Sync APIs. It can run with the
cooperative scheduler or a native worker pool.

Cooperative runtime:

```sh
bin/flatl crun -r examples/advanced/sync/parallel_processing.fl
```

Native worker pool:

```sh
bin/flatl crun -r -t 4 examples/advanced/sync/parallel_processing.fl
```

Automated CLI regression:

```sh
bin/run_tests exs_sync -v -e
```
