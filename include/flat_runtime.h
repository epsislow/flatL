#ifndef FLAT_RUNTIME_H
#define FLAT_RUNTIME_H

#include "flat_host_config.h"
#include "flat_virtual_net.h"
#include "vm.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatRuntime FlatRuntime;
struct FlatUibashCore;
/* Internal TCP reactor hook: wake tasks parked by the native TCP I/O bridge. */
int flat_runtime_tcp_notify_io(FlatRuntime *runtime, uint64_t socket_id, unsigned events);
#ifdef FLAT_RUNTIME_TESTING
int flat_runtime_test_tcp_wait_roundtrip(FlatRuntime *runtime, uint64_t socket_id,
                                         unsigned wait_events, unsigned wrong_events);
#endif
typedef struct FlatRuntimeMqTelemetry {
    uint64_t id;
    uint64_t capacity, ready, in_flight, delayed, no_reply, total, available;
    uint64_t delivered, acked, nacked, failed, panicked, cancelled, retried;
    uint64_t retry_scheduled, retry_promoted, retry_exhausted;
    uint64_t dlq_received, dlq_pending, dlq_requeued, dlq_discarded;
    int is_dead_letter_queue;
} FlatRuntimeMqTelemetry;

typedef struct FlatRuntimeTaskTelemetry {
    uint64_t id;
    uint64_t waiting_on;
    uint64_t source_subscription_id;
    int state;
    int cancel_requested;
    int timer_waiting;
    int mq_delivery;
    int event_handler;
    int wait_reason;
} FlatRuntimeTaskTelemetry;

typedef struct FlatRuntimeTaskLifecycleEvent {
    uint64_t elapsed_ms;
    int state;
    int wait_reason;
} FlatRuntimeTaskLifecycleEvent;

typedef struct FlatRuntimeTaskHistoryTelemetry {
    uint64_t id;
    uint64_t duration_ms;
    uint64_t source_subscription_id;
    uint64_t waiting_on;
    int state;
    int wait_reason;
    int termination;
    char diagnostic[256];
    uint32_t event_count;
    uint32_t events_dropped;
    FlatRuntimeTaskLifecycleEvent events[16];
} FlatRuntimeTaskHistoryTelemetry;

typedef struct FlatRuntimeSubscriptionTelemetry {
    uint64_t id;
    uint64_t source_id;
    uint64_t queued;
    uint64_t active_handlers;
    uint64_t max_active;
    uint64_t queue_capacity;
    int cancel_requested;
    int source_closed;
    char source_kind[32];
    char event_name[48];
} FlatRuntimeSubscriptionTelemetry;

typedef struct FlatRuntimeChannelTelemetry {
    uint64_t id;
    uint64_t variables;
    uint64_t participants;
    uint64_t waiting_tasks;
    uint64_t transaction_owner;
    int transaction_locked;
} FlatRuntimeChannelTelemetry;

typedef struct FlatRuntimeTelemetry {
    uint64_t task_count, task_created, task_runnable, task_running, task_waiting;
    uint64_t task_completed, task_failed, task_cancelled;
    uint64_t channel_count, queue_count, subscription_count;
    uint64_t active_runs, schedule_active;
    int lifecycle;
} FlatRuntimeTelemetry;
#ifdef FLAT_WASM_BUILD
typedef struct FlatRuntimeVirtualTcp FlatRuntimeVirtualTcp;
typedef struct FlatRuntimeVirtualUdp FlatRuntimeVirtualUdp;
typedef int (*FlatRuntimeWasmTcpRemoteAttach)(FlatRuntime *runtime,
        FlatRuntimeVirtualTcp *tcp, void *context);
typedef void (*FlatRuntimeWasmTcpRemoteDetach)(FlatRuntime *runtime,
        FlatRuntimeVirtualTcp *tcp, void *context);
typedef int (*FlatRuntimeWasmUdpRemoteAttach)(FlatRuntime *runtime,
        FlatRuntimeVirtualUdp *udp, void *context);
typedef void (*FlatRuntimeWasmUdpRemoteDetach)(FlatRuntime *runtime,
        FlatRuntimeVirtualUdp *udp, void *context);
#endif

/* Runtime admission/shutdown lifecycle. */
typedef enum FlatRuntimeShutdownMode {
    FLAT_RUNTIME_SHUTDOWN_DRAIN = 1,
    FLAT_RUNTIME_SHUTDOWN_CANCEL = 2
} FlatRuntimeShutdownMode;

typedef enum FlatRuntimeLifecycle {
    FLAT_RUNTIME_RUNNING = 1,
    FLAT_RUNTIME_DRAINING = 2,
    FLAT_RUNTIME_CANCELLING = 3,
    FLAT_RUNTIME_STOPPED = 4
} FlatRuntimeLifecycle;

typedef enum FlatRuntimeShutdownStatus {
    FLAT_RUNTIME_SHUTDOWN_IN_PROGRESS = 0,
    FLAT_RUNTIME_SHUTDOWN_BLOCKED = 1,
    FLAT_RUNTIME_SHUTDOWN_COMPLETE = 2
} FlatRuntimeShutdownStatus;

/*
 * Create an independent runtime instance. If config is NULL, the legacy
 * process staging configuration is captured. Otherwise config is deep-copied.
 * The caller may destroy or modify its source config after this call returns.
 */
FlatRuntime *flat_runtime_create(const FlatHostConfig *config);
/* Runtime-owned UIBASH Core; NULL when UIBASH is compiled out. */
struct FlatUibashCore *flat_runtime_uibash_core(FlatRuntime *runtime);

void flat_runtime_scheduler_lock(FlatRuntime *runtime);
void flat_runtime_scheduler_unlock(FlatRuntime *runtime);
void *flat_runtime_topic_registry_ptr(FlatRuntime *runtime);
void flat_runtime_topic_registry_set(FlatRuntime *runtime, void *registry);

/*
 * Execute bytecode using this runtime's immutable host configuration.
 * opts may be NULL. opts->host_config is ignored: runtime configuration is
 * authoritative. All other options, including output pointers, are forwarded.
 * Multiple runs may use one runtime concurrently while it remains alive, but
 * direct runs are rejected while a worker pool is starting or active. Runtime
 * destruction requires the host to prevent new API calls from starting concurrently.
 */
int flat_runtime_run(FlatRuntime *runtime, const FlatBytecode *bc,
                     const FlatVmOptions *opts);

/* One-shot cooperative execution with a scheduler-owned root task. Unlike
 * flat_runtime_run(), this attaches the Task/Channel native bridge, runs the
 * cooperative scheduler until no task is runnable, cancels any stranded
 * waiters, and releases every task and Channel before returning. The runtime
 * is created and destroyed internally. out_result may be NULL. */
int flat_runtime_run_scheduled(const FlatBytecode *bc, const FlatVmOptions *opts,
                               FlatVmResult *out_result);
/* One-shot native worker-pool execution. worker_count must be 1..256. */
int flat_runtime_run_workers(const FlatBytecode *bc, const FlatVmOptions *opts,
                             size_t worker_count, FlatVmResult *out_result);

#ifdef FLAT_WASM_BUILD
/* Queue a browser-originated UIWeb event. JSON bytes are copied into a bounded
 * runtime queue and converted to FlatValues by the cooperative scheduler. */
int flat_runtime_wasm_uiweb_event_enqueue(uint64_t window_id, const char *event_name,
                                          const char *payload_json);
/* Configure the browser-local virtual network. Called by FLEditor before each
 * run; changes replace the idle network and never mutate active connections. */
int flat_runtime_wasm_virtual_net_configure(int enabled, int tcp_enabled, int udp_enabled,
                                            const FlatVirtualNetConfig *config);
int flat_runtime_wasm_set_tcp_remote_hooks(
        FlatRuntimeWasmTcpRemoteAttach attach,
        FlatRuntimeWasmTcpRemoteDetach detach, void *context);
int flat_runtime_wasm_set_udp_remote_hooks(
        FlatRuntimeWasmUdpRemoteAttach attach,
        FlatRuntimeWasmUdpRemoteDetach detach, void *context);
int flat_runtime_wasm_mq_telemetry(FlatRuntimeMqTelemetry *out_items,
                                   size_t capacity, size_t *out_count);
int flat_runtime_wasm_channel_telemetry(FlatRuntimeChannelTelemetry *out_items,
                                        size_t capacity, size_t *out_count);
int flat_runtime_wasm_subscription_telemetry(FlatRuntimeSubscriptionTelemetry *out_items,
                                                size_t capacity, size_t *out_count);
int flat_runtime_wasm_task_history(FlatRuntimeTaskHistoryTelemetry *out_items,
                                   size_t capacity, size_t *out_count, uint64_t *out_dropped);
void flat_runtime_wasm_monitoring_set_enabled(int enabled);
void flat_runtime_wasm_task_history_set_enabled(int enabled);
void flat_runtime_wasm_task_history_reset(void);
int flat_runtime_wasm_runtime_telemetry(FlatRuntimeTelemetry *out_stats,
                                        FlatRuntimeTaskTelemetry *out_tasks,
                                        size_t task_capacity, size_t *out_task_count);
/* Request graceful drain (1) or force cancellation (2) on the active FLEditor run. */
int flat_runtime_wasm_shutdown_request(FlatRuntimeShutdownMode mode);
int flat_runtime_wasm_virtual_net_get_stats(FlatVirtualNetStats *out_stats,
                                            int *out_enabled, int *out_tcp_enabled,
                                            int *out_udp_enabled);
#endif

/* External activity leases keep an unbounded cooperative scheduler alive while
 * native work may still publish events. Acquire before starting that work and
 * release exactly once after its producer is quiescent. DRAIN and CANCEL both
 * keep the runtime from reaching STOPPED, and destroy remains rejected, until
 * every lease is released. On CANCEL, the activity owner must stop/cancel its
 * producer and release only after no further runtime entry is possible. These
 * APIs are thread-safe while runtime lifetime is externally held. */
int flat_runtime_activity_acquire(FlatRuntime *runtime, uint64_t *out_id);
int flat_runtime_activity_release(FlatRuntime *runtime, uint64_t id);
size_t flat_runtime_activity_pending(FlatRuntime *runtime);

/* Stop admitting new task submissions. DRAIN lets started tasks finish and
 * leaves CREATED tasks untouched. CANCEL escalates DRAIN and requests cleanup
 * for every nonterminal task. Repeated requests are idempotent; DRAIN cannot
 * downgrade CANCELLING. Returns 0 on acceptance, -1 for invalid arguments. */
int flat_runtime_shutdown_request(FlatRuntime *runtime, FlatRuntimeShutdownMode mode);

/* Start a fixed worker pool. Each worker owns at most one task quantum at a time;
 * flat_vm_step() always runs outside scheduler_mutex. Startup preflights each VM's
 * optional-native manifest, loads permitted plugins, initializes HTTP when declared,
 * rejects unsupported modules, then freezes capability declarations before creating
 * threads. New tasks are preflighted before publication while worker mode is active.
 * Returns -1 on unsupported platforms, invalid count/quantum, duplicate startup,
 * unsupported native declarations, or partial startup failure. */
int flat_runtime_workers_start(FlatRuntime *runtime, size_t worker_count,
                               uint64_t quantum);
/* Join workers after shutdown reaches STOPPED. DRAIN blocked on unresolved WAITING
 * tasks cannot be joined; escalate to CANCEL or resolve those waits first. A worker
 * error also permits joining after its cancellation request; the host may then use
 * flat_runtime_schedule() to finish cleanup. Returns -1 if incomplete or an error
 * occurred (all successfully joined handles are still released). */
int flat_runtime_workers_join(FlatRuntime *runtime);

/* Inspect shutdown progress. IN_PROGRESS means workers/schedule or CANCEL cleanup
 * may make progress. BLOCKED means DRAIN has no runnable scheduler work and is
 * waiting on unresolved WAITING tasks or external-activity participants/leases.
 * COMPLETE means no started work (DRAIN) or no nonterminal work (CANCEL) remains.
 * COMPLETE is not a worker join. */
FlatRuntimeShutdownStatus flat_runtime_shutdown_status(FlatRuntime *runtime);
FlatRuntimeLifecycle flat_runtime_lifecycle(FlatRuntime *runtime);
/* Internal variant: caller must hold scheduler_mutex. */
FlatRuntimeLifecycle flat_runtime_lifecycle_locked(FlatRuntime *runtime);

/*
 * Destroy an idle runtime with no registered tasks or Channels. Returns 0 on
 * success, -1 for invalid/busy runtime. Every task and Channel must be explicitly
 * destroyed first, and any worker pool must have been joined.
 * The host must prevent new API calls from starting concurrently with destroy.
 */
int flat_runtime_destroy(FlatRuntime *runtime);

#ifdef __cplusplus
}
#endif

#endif
