# 113 — FLEditor WASM Tasks and Cancellation Cleanup

## Findings

- The browser WASM runtime is cooperative and single-threaded. `task.spawnFor()` registers a runtime event subscription; it does not create an OS thread. Matching events are converted to ordinary runtime handler tasks.
- Imported blocks invoked with `call` are subroutines and must terminate with `return`. `OK` terminates the current task. Using `OK` in `#srv_start` caused the root task to terminate immediately after starting the listener, leaving the FLEditor event loop alive with subscriptions and making the example appear stuck.
- A global Stop can leave idle `spawnFor` subscriptions in the runtime registry after their handler tasks have been cancelled. `flat_runtime_destroy()` rejects teardown while the registry is non-empty.

## Changes

- Scheduled-run cleanup now removes idle event subscriptions after handler tasks have drained/cancelled. It reports `runtime event subscription cleanup failed` if a subscription still has dispatch or handler ownership.
- TCP server/client `#start` and `#stop` subroutines use `return`; independent event-handler blocks continue to use `OK`.
- The paired example yields briefly after the final response, stops server subscriptions/listener before closing the client, and initializes optional cleanup handles.
- Startup progress output identifies listener creation, source creation, and successful `spawnFor` registration.
- FLEditor examples smoke checks enforce subroutine return semantics and cleanup order.

## Validation

- Compile the imported TCP example and execute it through the native runtime with the in-memory virtual TCP bridge. Expected terminal result: `FLEditor TCP server/client example: PASS`; runtime teardown must succeed.
- Run `bin/run_tests flvm[38-46]` and `flvm[148-160]`, plus docs/editor/examples smoke.
- Actual Emscripten build and browser Run/Stop test remain required when `emcc` is available.
