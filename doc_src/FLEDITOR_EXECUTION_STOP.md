# FLEditor execution Stop

FLEditor's Run control becomes Stop while an entry is executing. Stop requests cooperative cancellation through the guarded WASM export `flat_wasm_request_cancel()`.

The scheduled runtime observes the request between scheduler quanta and escalates the scheduler-owned runtime to `FLAT_RUNTIME_SHUTDOWN_CANCEL`. This cancels the root task and child/handler tasks. Once handler tasks have reached terminal states, the scheduled-run teardown removes any remaining idle event subscriptions; otherwise `event_subscription_count` would prevent `flat_runtime_destroy()` from succeeding. If a subscription is still dispatching or still owns active handlers, cleanup reports that specific failure instead of silently pretending teardown succeeded.

If the program is waiting for terminal input, the editor wakes that input with `FLAT_IO_PANIC_CANCEL`. The editor remains in the running/stopping state until the WASM call returns and runtime cleanup finishes. It then restores Run and reports `stopped by user` in the terminal.

## WASM task execution model

The FLEditor WASM build uses the cooperative runtime on the browser's JavaScript/WASM thread; it does not create pthread workers. `task.spawnFor()` registers an event subscription. When a matching event arrives, the runtime creates a normal FlatL handler task and schedules it cooperatively. A `parallel` event dispatch mode permits multiple handler tasks to be runnable, but does not mean simultaneous OS-thread execution in this browser build.

## Cooperative boundary

Stop is cooperative. It can be observed while the WASM scheduler yields control to the browser (including its normal Asyncify waits). It cannot forcibly interrupt a synchronous native/WASM call that never yields to the browser event loop. Hard preemption of arbitrary CPU-bound code would require a dedicated Worker that can be terminated and recreated, plus explicit handling for project state and virtual-network resources.

A full Emscripten build and interactive browser test are required to validate the browser integration. They were not performed for this change because `emcc` was unavailable in the build environment.
