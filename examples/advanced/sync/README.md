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

## Resource locking

`resource_locking.fl` models two concurrent inventory updates that overlap on
product 102. One worker reserves products `[101, 102]`, while the other needs
`[102, 103]`. `sync.rlLock()` acquires each complete key set atomically, so the
second worker cannot update the shared product until the first worker releases
its reservation. A Channel transaction separately protects the shared stock
values while they are read and committed. The expected final stock is 97 for
product 101, 92 for product 102, and 95 for product 103.

Run with a native worker pool:

```sh
bin/flatl crun -r -t 4 examples/advanced/sync/resource_locking.fl
```

The automated regression is `exs_sync#2`:

```sh
bin/run_tests exs_sync -v -e
```

## Parallel pipeline

`parallel_pipeline.fl` demonstrates a three-stage producer/consumer pipeline.
The main task publishes four OBJECT jobs to a bounded input queue. A prepare
stage adds 10 to each value and forwards it to a second queue; a transform
stage doubles each prepared value and forwards it to the final queue; an
aggregate stage records the completed count atomically and updates the shared
sum in a Channel transaction. Each stage is a separate FlatL task.

A closed `sync.wg*` WaitGroup joins all three stages before the main task reads
the counters and aggregate. The expected output is `stages=3`, four jobs at
each stage, and `total=100`.

Run cooperatively:

```sh
bin/flatl crun -r examples/advanced/sync/parallel_pipeline.fl
```

Run with a native worker pool:

```sh
bin/flatl crun -r -t 4 examples/advanced/sync/parallel_pipeline.fl
```

The automated regression is `exs_sync#3`:

```sh
bin/run_tests exs_sync -v -e
```
