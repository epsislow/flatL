#include "flat_runtime.h"
#include "flat_shutdown_coordinator.h"
#include "flat_wait_graph.h"
#include "flat_runtime_barrier.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_runtime_socket.h"
#include "flat_runtime_tcp.h"
#include "flat_io_reactor.h"
#include "flat_runtime_udp.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_runtime_virtual_tcp.h"
#include "flat_native_mods.h"
#if FLAT_WITH_UIBASH
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"
#include "flat_uibash_event.h"
#include "flat_uibash_redraw.h"
#include "flat_uibash_render.h"
#include "flat_uibash_output.h"
#endif
#include "flat_runtime_ws_server.h"
#if FLAT_WITH_TLS
#include "flat_runtime_tls.h"
#endif
#if FLAT_WITH_WS_SERVER
#include "flat_io_service.h"
#include "flat_ws_server_registry.h"
#endif
#if FLAT_WITH_WEBSOCKET
#include "flat_ws_event_client.h"
#endif
#include "flat_vcx.h"
#include "flat_task.h"
#include "flat_task_native.h"
#include "flat_channel_internal.h"
#include "flat_mq.h"
#include "flat_mq_runtime.h"
#include "flat_runtime_topic.h"
#include "flat_vm_internal.h"
#include "flat_runtime_log.h"
#include "flat_number.h"
#include "flat_sync.h"
#include "flat_scheduler_sync.h"
#include "flat_native_plugin.h"
#include "flat_native.h"
#ifndef FLAT_WASM_BUILD
#include "flat_uiweb_native.h"
#endif

#include <stdlib.h>
#include <errno.h>
#include <string.h>

#ifdef FLAT_WASM_BUILD
extern int flat_wasm_uiweb_host_create(void);
extern int flat_wasm_uiweb_host_start(void);
extern int flat_wasm_uiweb_host_html(uint32_t window_id, const char *html);
extern int flat_wasm_uiweb_host_title(uint32_t window_id, const char *title);
extern int flat_wasm_uiweb_host_evaljs(uint32_t window_id, const char *javascript);
extern int flat_wasm_uiweb_host_close(uint32_t window_id);
extern int flat_wasm_uiweb_host_stop(void);
extern int flat_wasm_uiweb_host_state(void);
#endif

#ifdef FLAT_WASM_BUILD
extern void flat_http_wasm_cancel_all(void);
extern int flat_wasm_cancel_requested(void);
#endif
#include <math.h>
#include <inttypes.h>
#include <limits.h>
#include <time.h>
#ifdef FLAT_WASM_BUILD
#include <emscripten.h>
#endif
#include <stdatomic.h>
#ifdef FLAT_RUNTIME_TESTING
#include <time.h>
#endif

#if FLAT_WITH_UIBASH
static atomic_int g_runtime_uibash_debug_state = ATOMIC_VAR_INIT(-1);

static int runtime_uibash_debug_enabled(void) {
    int state = atomic_load_explicit(&g_runtime_uibash_debug_state, memory_order_acquire);
    if (state < 0) {
        const char *env = getenv("FLAT_UIBASH_DEBUG");
        int expected = -1;
        int detected = (env != NULL && env[0] == '1' && env[1] == '\0') ? 1 : 0;
        atomic_compare_exchange_strong_explicit(&g_runtime_uibash_debug_state, &expected, detected,
                                                memory_order_release, memory_order_relaxed);
        state = atomic_load_explicit(&g_runtime_uibash_debug_state, memory_order_acquire);
    }
    return state == 1;
}
#define RUNTIME_UIBASH_DBG(...) do { \
    if (runtime_uibash_debug_enabled()) { \
        fprintf(stderr, "[uibash-debug] " __VA_ARGS__); \
        fflush(stderr); \
    } \
} while (0)
#else
static int runtime_uibash_debug_enabled(void) {
    return 0;
}
#define RUNTIME_UIBASH_DBG(...) ((void)0)
#endif

typedef struct FlatRuntimeActivityLease {
    uint64_t id;
    struct FlatRuntimeActivityLease *next;
} FlatRuntimeActivityLease;

typedef struct FlatRuntimeWorker {
    FlatThread thread;
    struct FlatRuntime *runtime;
    uint64_t quantum;
    int started;
} FlatRuntimeWorker;

#if FLAT_WITH_WEBSOCKET
typedef struct FlatRuntimeSocketEntry {
    uint64_t id;
    FlatWsEventClient *client;
    struct FlatRuntimeSocketEntry *next;
} FlatRuntimeSocketEntry;
#endif

typedef struct FlatRuntimeOpenSocketEvent {
    uint64_t source_id;
    struct FlatRuntimeOpenSocketEvent *next;
} FlatRuntimeOpenSocketEvent;

typedef struct FlatRuntimeMqTaskRef {
    FlatTaskId task_id;
    struct FlatRuntimeMqTaskRef *next;
} FlatRuntimeMqTaskRef;

typedef struct FlatRuntimeUiWebEvent {
    uint64_t window_id;
    char event_name[48];
    char *payload_json;
    size_t payload_length;
    struct FlatRuntimeUiWebEvent *next;
} FlatRuntimeUiWebEvent;

typedef struct FlatRuntimeMqEntry {
    FlatMqId id;
    FlatMqId dead_letter_queue_id;
    FlatMq *queue;
    FlatRuntimeMqTaskRef *users;
    struct FlatRuntimeMqEntry *next;
} FlatRuntimeMqEntry;

typedef struct FlatRuntimeEventNode {
    FlatValue value;
    FlatCollectionPool *coll;
    FlatStringPool *pool;
    uint64_t sequence;
    struct FlatRuntimeEventNode *next;
} FlatRuntimeEventNode;

typedef struct FlatRuntimePendingSocketEvents {
    uint64_t source_id;
    char event_name[48];
    FlatRuntimeEventNode *head;
    FlatRuntimeEventNode *tail;
    size_t count;
    struct FlatRuntimePendingSocketEvents *next;
} FlatRuntimePendingSocketEvents;

typedef struct FlatRuntimeWsPendingPeer {
    uint64_t listener_id;
    uint64_t peer_id;
    uint64_t source_id;
    struct FlatRuntimeWsPendingPeer *next;
} FlatRuntimeWsPendingPeer;

typedef struct FlatRuntimeWsListenerLifecycle {
    uint64_t listener_id;
    uint64_t source_id;
    int closed;
    struct FlatRuntimeWsListenerLifecycle *next;
} FlatRuntimeWsListenerLifecycle;

typedef struct FlatRuntimeWsPendingEvent {
    uint64_t peer_id;
    FlatWsServerFrameEvent event;
    struct FlatRuntimeWsPendingEvent *next;
} FlatRuntimeWsPendingEvent;

typedef enum FlatRuntimeWsBrokerEventKind {
    FLAT_RUNTIME_WS_BROKER_OPEN = 1,
    FLAT_RUNTIME_WS_BROKER_RECEIVE = 2,
    FLAT_RUNTIME_WS_BROKER_CLOSE = 3,
    FLAT_RUNTIME_WS_BROKER_ERROR = 4,
    FLAT_RUNTIME_WS_BROKER_CONNECTION = 5
} FlatRuntimeWsBrokerEventKind;

typedef struct FlatRuntimeWsBrokerEvent {
    uint64_t peer_id;
    uint64_t source_id;
    uint64_t listener_id;
    uint64_t peer_source_id;
    FlatRuntimeWsBrokerEventKind kind;
    FlatWsServerOpcode opcode;
    unsigned char *data;
    size_t length;
    struct FlatRuntimeWsBrokerEvent *next;
} FlatRuntimeWsBrokerEvent;

typedef struct FlatRuntimeWsPeerLifecycle {
    uint64_t peer_id;
    uint64_t source_id;
    int closed;
    struct FlatRuntimeWsPeerLifecycle *next;
} FlatRuntimeWsPeerLifecycle;

typedef struct FlatRuntimeEventSubscription {
    FlatEventSubscriptionId id;
    uint64_t source_id;
    char source_kind[32];
    char event_name[48];
    FlatRuntimeEventNode *head;
    FlatRuntimeEventNode *tail;
    size_t queued;
    int dispatching;
    int handler_dispatching;
    int source_closed;
    int cancel_requested;
    size_t active_handlers;
    uint64_t accepted_sequence;
    uint64_t dispatching_sequence;
    uint64_t started_count;
    uint64_t completed_count;
    uint64_t settled_through;
    uint64_t last_activity_ms;
    size_t waiter_count;
    size_t max_active;
    size_t queue_capacity;
    FlatEventOverflowPolicy overflow_policy;
    FlatEventDispatchMode dispatch_mode;
    const FlatBytecode *handler_bc;
    FlatBytecode handler_bytecode;
    int owns_handler_bytecode;
    char handler_label[FGIR_MAX_LABEL];
    FlatValue *bound_args;
    size_t bound_arg_count;
    FlatCollectionPool *bound_coll;
    FlatStringPool *bound_pool;
    struct FlatRuntimeEventSubscription *next;
} FlatRuntimeEventSubscription;

typedef struct FlatRuntimeMutexWaiter {
    FlatTaskId task_id;
    struct FlatRuntimeMutexWaiter *next;
} FlatRuntimeMutexWaiter;

typedef struct FlatRuntimeMutexRef {
    FlatTaskId task_id;
    struct FlatRuntimeMutexRef *next;
} FlatRuntimeMutexRef;

typedef struct FlatRuntimeMutex {
    uint64_t id;
    FlatTaskId owner_id;
    int poisoned;
    int recovered;
    FlatRuntimeMutexWaiter *waiters_head;
    FlatRuntimeMutexWaiter *waiters_tail;
    FlatRuntimeMutexRef *users;
    struct FlatRuntimeMutex *next;
} FlatRuntimeMutex;

typedef struct FlatRuntimeNamedLock {
    char *name;
    FlatTaskId owner_id;
    FlatRuntimeMutexWaiter *waiters_head;
    FlatRuntimeMutexWaiter *waiters_tail;
    struct FlatRuntimeNamedLock *next;
} FlatRuntimeNamedLock;

typedef struct FlatRuntimeResourceKey {
    char *name_space;
    int type; /* 1 = number, 2 = string */
    double number;
    char *string;
    size_t string_length;
    FlatTaskId owner_id;
    struct FlatRuntimeResourceKey *request_next;
    struct FlatRuntimeResourceKey *owned_next;
} FlatRuntimeResourceKey;

typedef struct FlatRuntimeResourceWaiter {
    FlatTaskId task_id;
    FlatRuntimeResourceKey *keys;
    size_t key_count;
    struct FlatRuntimeResourceWaiter *next;
} FlatRuntimeResourceWaiter;

typedef struct FlatRuntimeResourceLockRef {
    FlatTaskId task_id;
    struct FlatRuntimeResourceLockRef *next;
} FlatRuntimeResourceLockRef;

typedef struct FlatRuntimeResourceLock {
    uint64_t id;
    FlatRuntimeResourceKey *owned;
    FlatRuntimeResourceWaiter *waiters_head;
    FlatRuntimeResourceWaiter *waiters_tail;
    FlatRuntimeResourceLockRef *users;
    struct FlatRuntimeResourceLock *next;
} FlatRuntimeResourceLock;

/* Runtime-owned Read/Write Lock registry. The waiter queue is shared by
 * readers and writers; adjacent readers at its head are granted as a batch. */
typedef struct FlatRuntimeRWLockWaiter {
    FlatTaskId task_id;
    int write_mode;
    struct FlatRuntimeRWLockWaiter *next;
} FlatRuntimeRWLockWaiter;

typedef struct FlatRuntimeRWLockRef {
    FlatTaskId task_id;
    struct FlatRuntimeRWLockRef *next;
} FlatRuntimeRWLockRef;

typedef struct FlatRuntimeRWLockReader {
    FlatTaskId task_id;
    struct FlatRuntimeRWLockReader *next;
} FlatRuntimeRWLockReader;

typedef struct FlatRuntimeRWLock {
    uint64_t id;
    FlatTaskId writer_id;
    FlatRuntimeRWLockReader *readers;
    size_t reader_count;
    int poisoned;
    int recovering;
    FlatRuntimeRWLockWaiter *waiters_head;
    FlatRuntimeRWLockWaiter *waiters_tail;
    FlatRuntimeRWLockRef *users;
    struct FlatRuntimeRWLock *next;
} FlatRuntimeRWLock;

typedef struct FlatRuntimeBarrierRef {
    FlatTaskId task_id;
    struct FlatRuntimeBarrierRef *next;
} FlatRuntimeBarrierRef;

typedef struct FlatRuntimeBarrierEntry {
    uint64_t id;
    FlatRuntimeBarrier *state;
    FlatRuntimeBarrierRef *users;
    struct FlatRuntimeBarrierEntry *next;
} FlatRuntimeBarrierEntry;

typedef struct FlatRuntimeWaitGroupTask {
    FlatTaskId task_id;
    FlatTaskState state;
    int termination;
    int completed;
    struct FlatRuntimeWaitGroupTask *next;
} FlatRuntimeWaitGroupTask;

typedef struct FlatRuntimeWaitGroupWaiter {
    FlatTaskId task_id;
    struct FlatRuntimeWaitGroupWaiter *next;
} FlatRuntimeWaitGroupWaiter;

typedef struct FlatRuntimeWaitGroup {
    uint64_t id;
    int closed;
    size_t task_count;
    size_t remaining;
    size_t completed_count;
    size_t failed_count;
    size_t cancelled_count;
    size_t panicked_count;
    size_t active_waiters;
    FlatRuntimeWaitGroupTask *tasks;
    FlatRuntimeWaitGroupWaiter *waiters_head;
    FlatRuntimeWaitGroupWaiter *waiters_tail;
    struct FlatRuntimeWaitGroup *next;
} FlatRuntimeWaitGroup;

typedef struct FlatRuntimeAtomic {
    uint64_t id;
    int64_t value;
    struct FlatRuntimeAtomic *next;
} FlatRuntimeAtomic;

typedef struct FlatRuntimeOnceWaiter {
    FlatTaskId task_id;
    struct FlatRuntimeOnceWaiter *next;
} FlatRuntimeOnceWaiter;

typedef struct FlatRuntimeOnce {
    uint64_t id;
    int state; /* 0=UNSTARTED, 1=RUNNING, 2=DONE */
    int closed;
    FlatTaskId owner_task_id;
    size_t active_waiters;
    FlatRuntimeOnceWaiter *waiters_head;
    FlatRuntimeOnceWaiter *waiters_tail;
    struct FlatRuntimeOnce *next;
} FlatRuntimeOnce;

typedef struct FlatTaskRecord {
    FlatTaskId id;
    FlatTaskState state;
    int is_ui_task;
    FlatVm *vm;
    FlatVmResult result;
    FlatTaskId waiting_on;
    FlatChannelId waiting_channel_id;
    uint64_t waiting_mutex_id;
    FlatMqId waiting_mq_queue_id;
    uint64_t waiting_mq_order;
    int waiting_mq_send; /* 1=sender waiting for capacity, 2=receiver waiting for READY */
    int waiting_uiweb; /* waiting for uiweb.stop(ui) */
    uint64_t waiting_tcp_socket_id;
    unsigned waiting_tcp_events;
    uint64_t mq_receive_deadline_ms;
    int mq_receive_timed_out;
    uint64_t mutex_handoff_id;
    FlatRuntimeNamedLock *waiting_named_lock;
    FlatRuntimeNamedLock *named_lock_handoff;
    FlatRuntimeResourceLock *waiting_resource_lock;
    FlatRuntimeResourceLock *resource_handoff_lock;
    FlatRuntimeResourceWaiter *resource_handoff;
    FlatRuntimeRWLock *waiting_rw_lock;
    FlatRuntimeRWLock *rw_handoff_lock;
    int rw_handoff_write;
    FlatRuntimeWaitGroup *waiting_wait_group;
    FlatRuntimeBarrierEntry *waiting_barrier;
    FlatRuntimeOnce *waiting_once;
    FlatTaskId *waiting_resource_blockers;
    size_t waiting_resource_blocker_count;
    uint64_t wake_at_ms;
    int timer_waiting;
    int cleanup_owned;
    int cancel_requested;
    FlatEventSubscriptionId event_subscription_id;
    int event_handler_accounted;
    int event_handler_started;
    uint64_t event_delivery_sequence;
    uint64_t waiting_event_subscription_id;
    int waiting_event_kind;
    uint64_t waiting_event_target;
    uint64_t waiting_event_watermark;
    uint64_t waiting_event_idle_ms;
    uint64_t waiting_event_deadline_ms;
    uint64_t waiting_dblm_source_id;
    uint64_t waiting_dblm_resize_id;
    uint64_t waiting_dblm_deadline_ms;
    int waiting_dblm_signalled;
    FlatTaskDblmResizeSnapshot waiting_dblm_snapshot;
    int history_recorded;
#ifdef FLAT_WASM_BUILD
    uint8_t lifecycle_event_count;
    uint8_t lifecycle_event_next;
    uint32_t lifecycle_events_dropped;
    FlatRuntimeTaskLifecycleEvent lifecycle_events[16];
#endif
    uint64_t created_at_ms;
    FlatMqId mq_delivery_queue_id;
    uint64_t mq_delivery_message_id;
    size_t mq_owned_delivery_count;
    FlatTaskDispatchState dispatch;
    struct FlatTaskRecord *next;
} FlatTaskRecord;

#ifdef FLAT_WASM_BUILD
static void runtime_wasm_record_task_history_locked(FlatTaskRecord *task);
#endif

#ifdef FLAT_WASM_BUILD
/* FLEditor's one-shot runs share one in-memory LAN for the lifetime of the
 * loaded WASM module. Each run still owns and closes its own UDP endpoints. */
#define FLAT_WASM_TASK_HISTORY_CAPACITY 500u
static int runtime_wasm_monitoring_enabled = 1;
static int runtime_wasm_task_history_enabled = 1;
static FlatRuntimeTaskHistoryTelemetry runtime_wasm_task_history[FLAT_WASM_TASK_HISTORY_CAPACITY];
static size_t runtime_wasm_task_history_count;
static size_t runtime_wasm_task_history_next;
static uint64_t runtime_wasm_task_history_dropped;

void flat_runtime_wasm_monitoring_set_enabled(int enabled) {
    runtime_wasm_monitoring_enabled = enabled ? 1 : 0;
    runtime_wasm_task_history_enabled = enabled ? 1 : 0;
}

void flat_runtime_wasm_task_history_set_enabled(int enabled) {
    runtime_wasm_task_history_enabled = enabled ? 1 : 0;
}

void flat_runtime_wasm_task_history_reset(void) {
    runtime_wasm_task_history_count = 0;
    runtime_wasm_task_history_next = 0;
    runtime_wasm_task_history_dropped = 0;
}

static FlatVirtualNet *runtime_wasm_virtual_net;
static FlatVirtualNetConfig runtime_wasm_virtual_net_config;
static int runtime_wasm_virtual_net_enabled = 1;
static int runtime_wasm_tcp_enabled = 1;
static int runtime_wasm_udp_enabled = 1;
static FlatRuntimeWasmTcpRemoteAttach runtime_wasm_tcp_remote_attach;
static FlatRuntimeWasmTcpRemoteDetach runtime_wasm_tcp_remote_detach;
static void *runtime_wasm_tcp_remote_context;
static FlatRuntimeWasmUdpRemoteAttach runtime_wasm_udp_remote_attach;
static FlatRuntimeWasmUdpRemoteDetach runtime_wasm_udp_remote_detach;
static void *runtime_wasm_udp_remote_context;

int flat_runtime_wasm_set_tcp_remote_hooks(
        FlatRuntimeWasmTcpRemoteAttach attach,
        FlatRuntimeWasmTcpRemoteDetach detach, void *context) {
    runtime_wasm_tcp_remote_attach = attach;
    runtime_wasm_tcp_remote_detach = detach;
    runtime_wasm_tcp_remote_context = context;
    return 0;
}

int flat_runtime_wasm_set_udp_remote_hooks(
        FlatRuntimeWasmUdpRemoteAttach attach,
        FlatRuntimeWasmUdpRemoteDetach detach, void *context) {
    runtime_wasm_udp_remote_attach = attach;
    runtime_wasm_udp_remote_detach = detach;
    runtime_wasm_udp_remote_context = context;
    return 0;
}

int flat_runtime_wasm_virtual_net_configure(int enabled, int tcp_enabled, int udp_enabled,
                                            const FlatVirtualNetConfig *config) {
    FlatVirtualNet *replacement = NULL;
    if (runtime_wasm_virtual_net) {
        if (flat_virtual_net_destroy(runtime_wasm_virtual_net) != FLAT_VIRTUAL_NET_OK)
            return -1;
        runtime_wasm_virtual_net = NULL;
    }
    memset(&runtime_wasm_virtual_net_config, 0, sizeof runtime_wasm_virtual_net_config);
    if (config) runtime_wasm_virtual_net_config = *config;
    runtime_wasm_virtual_net_enabled = enabled ? 1 : 0;
    runtime_wasm_tcp_enabled = tcp_enabled ? 1 : 0;
    runtime_wasm_udp_enabled = udp_enabled ? 1 : 0;
    if (!runtime_wasm_virtual_net_enabled) return 0;
    replacement = flat_virtual_net_create(&runtime_wasm_virtual_net_config);
    if (!replacement) return -1;
    runtime_wasm_virtual_net = replacement;
    return 0;
}

int flat_runtime_wasm_virtual_net_get_stats(FlatVirtualNetStats *out_stats,
                                            int *out_enabled, int *out_tcp_enabled,
                                            int *out_udp_enabled) {
    if (!out_stats || !out_enabled || !out_tcp_enabled || !out_udp_enabled) return -1;
    memset(out_stats, 0, sizeof *out_stats);
    *out_enabled = runtime_wasm_virtual_net_enabled;
    *out_tcp_enabled = runtime_wasm_tcp_enabled;
    *out_udp_enabled = runtime_wasm_udp_enabled;
    if (!runtime_wasm_virtual_net) return 0;
    return flat_virtual_net_get_stats(runtime_wasm_virtual_net, out_stats) ==
        FLAT_VIRTUAL_NET_OK ? 0 : -1;
}

static FlatVirtualNet *runtime_wasm_virtual_net_get(void) {
    /* A remote-only TCP runtime still needs the virtual TCP adapter object.
     * Its route callback rejects local destinations when the local simulator
     * is disabled; the backing LAN is retained only as the adapter's local
     * backend and is never selected by that policy. */
    if (!runtime_wasm_virtual_net_enabled && !runtime_wasm_tcp_remote_attach &&
        !runtime_wasm_udp_remote_attach) return NULL;
    if (!runtime_wasm_virtual_net)
        runtime_wasm_virtual_net = flat_virtual_net_create(&runtime_wasm_virtual_net_config);
    return runtime_wasm_virtual_net;
}
#endif

#define FLAT_RUNTIME_DBLM_COMPLETION_HISTORY 256u
typedef struct FlatRuntimeDblmCompletion {
    uint64_t source_id;
    FlatTaskDblmResizeSnapshot snapshot;
} FlatRuntimeDblmCompletion;

struct FlatRuntime {
    FlatHostConfig host;
    FlatMutex scheduler_mutex;
    FlatRuntimeDblmCompletion dblm_completions[FLAT_RUNTIME_DBLM_COMPLETION_HISTORY];
    size_t dblm_completion_next;
#if FLAT_WITH_WEBSOCKET
    FlatMutex socket_mutex;
    FlatRuntimeSocketEntry *sockets;
    size_t socket_count;
#endif
    /* Shared by client and server socket adapters so source IDs never collide. */
    uint64_t next_socket_source_id;
    FlatRuntimeTcp *tcp;
    FlatRuntimeUdp *udp;
    FlatRuntimeVirtualUdp *virtual_udp;
    FlatRuntimeVirtualTcp *virtual_tcp;
#if FLAT_WITH_WS_SERVER
    FlatIoService *io_service;
    FlatWsServerRegistry *ws_server_registry;
    int io_service_started;
    FlatRuntimeWsPendingPeer *ws_pending_peers_head;
    FlatRuntimeWsPendingPeer *ws_pending_peers_tail;
    size_t ws_pending_peer_count;
    FlatRuntimeWsPendingEvent *ws_pending_events_head;
    FlatRuntimeWsPendingEvent *ws_pending_events_tail;
    size_t ws_pending_event_count;
    size_t ws_pending_event_bytes;
    FlatRuntimeWsBrokerEvent *ws_broker_events_head;
    FlatRuntimeWsBrokerEvent *ws_broker_events_tail;
    size_t ws_broker_event_count;
    size_t ws_broker_event_bytes;
    int ws_broker_dispatching;
    FlatRuntimeWsPeerLifecycle *ws_peer_lifecycles;
    FlatRuntimeWsListenerLifecycle *ws_listener_lifecycles;
#ifdef FLAT_RUNTIME_TESTING
    uint64_t ws_test_paused_peer_writes[64];
    size_t ws_test_paused_peer_writes_count;
#endif
#endif
    FlatRuntimeUiWebEvent *uiweb_events_head;
    FlatRuntimeUiWebEvent *uiweb_events_tail;
    size_t uiweb_event_count;
    size_t uiweb_event_bytes;
    int uiweb_event_dispatching;
    FlatReadyQueue ready_queue;
    unsigned active_runs;
    unsigned schedule_active;
    FlatRuntimeActivityLease *activity_leases;
    size_t activity_lease_count;
    uint64_t next_activity_lease_id;
    FlatRuntimeWorker *workers;
    size_t worker_count;
    int workers_started;
    int worker_launch;
    int worker_starting;
    int workers_joined;
    int workers_joining;
    int worker_mode_entered;
    int worker_start_failed;
    int worker_stop;
    int worker_error;
    FlatTaskRecord *tasks;
    FlatRuntimeEventSubscription *event_subscriptions;
    FlatRuntimeOpenSocketEvent *open_socket_events;
    FlatRuntimePendingSocketEvents *pending_socket_events;
    size_t pending_socket_event_count;
    size_t event_subscription_count;
    FlatEventSubscriptionId next_event_subscription_id;
    FlatChannel *channels;
    size_t channel_count;
    FlatChannelId next_channel_id;
    FlatRuntimeMqEntry *mq_queues;
    size_t mq_count;
    FlatMqId next_mq_id;
    uint64_t next_mq_wait_order;
    FlatRuntimeMutex *mutexes;
    size_t mutex_count;
    uint64_t next_mutex_id;
    FlatRuntimeNamedLock *named_locks;
    size_t named_lock_count;
    FlatRuntimeResourceLock *resource_locks;
    size_t resource_lock_count;
    FlatRuntimeRWLock *rw_locks;
    size_t rw_lock_count;
    FlatRuntimeWaitGroup *wait_groups;
    size_t wait_group_count;
    FlatRuntimeBarrierEntry *barriers;
    size_t barrier_count;
    FlatRuntimeOnce *once_values;
    size_t once_count;
    FlatRuntimeAtomic *atomic_values;
    size_t atomic_count;
    FlatTaskRecord *tasks_tail;
    size_t task_count;
    FlatTaskId next_task_id;
    FlatTaskId ui_task_id;
    int ui_task_claimed;
    void *topic_registry;
#if FLAT_WITH_UIBASH
    FlatUibashCore *uibash_core;
    int uibash_poll_active; /* scheduler-owned poll gate across worker threads */
    /* A draw event handler runs as a normal FlatL task. Keep its frame claimed
     * until the event broker reports that the published sequence has settled. */
    int uibash_draw_pending;
    uint64_t uibash_draw_subscription_id;
    uint64_t uibash_draw_watermark;
    uint64_t uibash_draw_generation;
#endif
    FlatTaskId last_scheduled_id;
    FlatRuntimeLifecycle lifecycle;
    FlatShutdownCoordinator *shutdown_coordinator;
};

static int runtime_schedule_internal(FlatRuntime *runtime, uint64_t quantum,
                                     uint64_t max_quanta, uint64_t *out_quanta,
                                     int worker_mode);
static void *runtime_worker_main(void *opaque);
static void runtime_lock(FlatRuntime *runtime);
static void runtime_unlock(FlatRuntime *runtime);

#ifdef FLAT_RUNTIME_TESTING
static int runtime_test_create_fail_after = -1;
static int runtime_test_join_fail_after = -1;
static atomic_int runtime_test_join_delay_ms = ATOMIC_VAR_INIT(0);
#if FLAT_WITH_WS_SERVER
static atomic_ullong runtime_test_ws_io_pause_peer = ATOMIC_VAR_INIT(0);
static atomic_int runtime_test_ws_io_pause_enabled = ATOMIC_VAR_INIT(0);
static atomic_int runtime_test_ws_io_pause_entered = ATOMIC_VAR_INIT(0);

void flat_runtime_test_ws_io_pause_peer_callback(uint64_t peer_id, int pause) {
    if (pause) {
        atomic_store(&runtime_test_ws_io_pause_entered, 0);
        atomic_store(&runtime_test_ws_io_pause_peer, (unsigned long long)peer_id);
        atomic_store(&runtime_test_ws_io_pause_enabled, 1);
    } else {
        atomic_store(&runtime_test_ws_io_pause_enabled, 0);
    }
}

int flat_runtime_test_ws_io_peer_callback_entered(void) {
    return atomic_load(&runtime_test_ws_io_pause_entered);
}
#endif

void flat_runtime_test_worker_fail_create_after(int successful_creates) {
    runtime_test_create_fail_after = successful_creates;
}

void flat_runtime_test_worker_fail_join_after(int successful_joins) {
    runtime_test_join_fail_after = successful_joins;
}

void flat_runtime_test_worker_join_delay_ms(int delay_ms) {
    atomic_store(&runtime_test_join_delay_ms, delay_ms > 0 ? delay_ms : 0);
}

#if FLAT_WITH_WS_SERVER
static int runtime_test_ws_peer_writes_paused_locked(const FlatRuntime *runtime,
                                                       uint64_t peer_id) {
    size_t i;
    for (i = 0; i < runtime->ws_test_paused_peer_writes_count; ++i)
        if (runtime->ws_test_paused_peer_writes[i] == peer_id) return 1;
    return 0;
}

void flat_runtime_test_ws_server_pause_peer_writes(FlatRuntime *runtime, uint64_t peer_id) {
    intptr_t descriptor = (intptr_t)-1;
    size_t i;
    if (!runtime || !peer_id || !runtime->ws_server_registry || !runtime->io_service) return;
    runtime_lock(runtime);
    for (i = 0; i < runtime->ws_test_paused_peer_writes_count; ++i)
        if (runtime->ws_test_paused_peer_writes[i] == peer_id) break;
    if (i == runtime->ws_test_paused_peer_writes_count &&
        i < sizeof runtime->ws_test_paused_peer_writes / sizeof runtime->ws_test_paused_peer_writes[0] &&
        flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
            peer_id, &descriptor) == 0) {
        runtime->ws_test_paused_peer_writes[i] = peer_id;
        runtime->ws_test_paused_peer_writes_count++;
        (void)flat_io_service_modify(runtime->io_service, descriptor,
            FLAT_IO_EVENT_READ, (UINT64_C(1) << 63) | peer_id);
    }
    runtime_unlock(runtime);
}

void flat_runtime_test_ws_server_resume_peer_writes(FlatRuntime *runtime, uint64_t peer_id) {
    intptr_t descriptor = (intptr_t)-1;
    size_t i;
    if (!runtime || !peer_id || !runtime->ws_server_registry || !runtime->io_service) return;
    runtime_lock(runtime);
    for (i = 0; i < runtime->ws_test_paused_peer_writes_count; ++i)
        if (runtime->ws_test_paused_peer_writes[i] == peer_id) break;
    if (i < runtime->ws_test_paused_peer_writes_count &&
        flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
            peer_id, &descriptor) == 0) {
        runtime->ws_test_paused_peer_writes[i] =
            runtime->ws_test_paused_peer_writes[runtime->ws_test_paused_peer_writes_count - 1];
        runtime->ws_test_paused_peer_writes_count--;
        (void)flat_io_service_modify(runtime->io_service, descriptor,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE,
            (UINT64_C(1) << 63) | peer_id);
    }
    runtime_unlock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
}
#endif
#endif

static int runtime_worker_thread_create(FlatThread *thread, FlatThreadFn fn, void *arg) {
#ifdef FLAT_RUNTIME_TESTING
    if (runtime_test_create_fail_after >= 0) {
        if (runtime_test_create_fail_after == 0) {
            runtime_test_create_fail_after = -1;
            return -1;
        }
        runtime_test_create_fail_after--;
    }
#endif
    return flat_thread_create(thread, fn, arg);
}

static int runtime_worker_thread_join(FlatThread *thread) {
#ifdef FLAT_RUNTIME_TESTING
    {
        int delay_ms = atomic_exchange(&runtime_test_join_delay_ms, 0);
        if (delay_ms > 0) {
            struct timespec delay;
            delay.tv_sec = delay_ms / 1000;
            delay.tv_nsec = (long)(delay_ms % 1000) * 1000000L;
            (void)nanosleep(&delay, NULL);
        }
    }
    if (runtime_test_join_fail_after >= 0) {
        if (runtime_test_join_fail_after == 0) {
            runtime_test_join_fail_after = -1;
            return -1;
        }
        runtime_test_join_fail_after--;
    }
#endif
    return flat_thread_join(thread);
}

/* Timer deadlines use a monotonic clock so wall-clock adjustments cannot
 * lengthen or shorten task.sleep(). */
static uint64_t runtime_monotonic_ms(void) {
#if defined(_WIN32)
    {
        uint64_t value = (uint64_t)GetTickCount64();
        return value ? value : 1u;
    }
#elif defined(FLAT_WASM_BUILD)
    {
        uint64_t value = (uint64_t)emscripten_get_now();
        return value ? value : 1u;
    }
#else
    struct timespec now;
    uint64_t value;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    value = (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
    return value ? value : 1u;
#endif
}

#ifdef FLAT_WASM_BUILD
static void runtime_wasm_record_task_transition(FlatTaskRecord *task, FlatTaskState state) {
    FlatRuntimeTaskLifecycleEvent *event;
    uint64_t now;
    size_t index;
    if (!runtime_wasm_monitoring_enabled || !task || task->state == state) return;
    now = runtime_monotonic_ms();
    if (task->lifecycle_event_count < 16u) {
        index = (size_t)((task->lifecycle_event_next + task->lifecycle_event_count) % 16u);
        task->lifecycle_event_count++;
    } else {
        index = task->lifecycle_event_next;
        task->lifecycle_event_next = (uint8_t)((task->lifecycle_event_next + 1u) % 16u);
        task->lifecycle_events_dropped++;
    }
    event = &task->lifecycle_events[index];
    event->elapsed_ms = now >= task->created_at_ms ? now - task->created_at_ms : 0;
    event->state = (int)state;
    event->wait_reason = state == FLAT_TASK_WAITING ?
        (task->timer_waiting ? 1 : (task->mq_delivery_queue_id ? 2 :
        (task->event_handler_accounted ? 3 : (task->waiting_on ? 4 : 0)))) : 0;
}
#define RUNTIME_TASK_SET_STATE(task_ptr, next_state) do { \
    FlatTaskRecord *runtime_state_task_ = (task_ptr); \
    if (runtime_state_task_) { \
        runtime_wasm_record_task_transition(runtime_state_task_, (next_state)); \
        runtime_state_task_->state = (next_state); \
    } \
} while (0)
#else
#define RUNTIME_TASK_SET_STATE(task_ptr, next_state) do { (task_ptr)->state = (next_state); } while (0)
#endif

/* Called only when the runtime has no runnable task. A short bounded idle
 * wait lets external queue publications/cancellation be observed promptly,
 * while sleeping tasks remain entirely scheduler-managed (no per-task thread). */
static void runtime_idle_wait_ms(uint64_t delay_ms) {
    if (delay_ms == 0) return;
#if defined(_WIN32)
    Sleep((DWORD)delay_ms);
#elif defined(FLAT_WASM_BUILD)
    emscripten_sleep((unsigned)delay_ms);
#else
    {
        struct timespec delay;
        delay.tv_sec = (time_t)(delay_ms / 1000u);
        delay.tv_nsec = (long)(delay_ms % 1000u) * 1000000L;
        {
            struct timespec remaining;
            while (nanosleep(&delay, &remaining) != 0 && errno == EINTR)
                delay = remaining;
        }
    }
#endif
}
#ifdef FLAT_WASM_BUILD
static FlatRuntime *runtime_wasm_active_mq_runtime;
static FlatRuntime *runtime_wasm_active_uiweb_runtime;
#endif
#ifndef FLAT_WASM_BUILD
static FlatRuntime *runtime_native_active_uiweb_runtime;
#endif
#define FLAT_RUNTIME_UIWEB_EVENT_MAX 256u
#define FLAT_RUNTIME_UIWEB_EVENT_BYTES_MAX (1024u * 1024u)
#define FLAT_RUNTIME_UIWEB_EVENT_PAYLOAD_MAX (64u * 1024u)

static void runtime_uiweb_wake_waiters(FlatRuntime *runtime);

static void runtime_uiweb_event_free(FlatRuntimeUiWebEvent *event) {
    if (!event) return;
    free(event->payload_json);
    free(event);
}

/* Browser and native WebView callbacks only copy bounded JSON bytes;
 * FlatValues are constructed later by the runtime scheduler. */
static int runtime_uiweb_event_enqueue(FlatRuntime *runtime, uint64_t window_id,
                                       const char *event_name, const char *payload_json) {
    FlatRuntimeUiWebEvent *event;
    size_t name_length, payload_length;
    if (!runtime || !window_id || !event_name || !payload_json) return -1;
    name_length = strlen(event_name);
    payload_length = strlen(payload_json);
    if (!name_length || name_length >= sizeof event->event_name ||
        payload_length > FLAT_RUNTIME_UIWEB_EVENT_PAYLOAD_MAX) return -2;
    event = (FlatRuntimeUiWebEvent *)calloc(1, sizeof *event);
    if (!event) return -1;
    event->payload_json = (char *)malloc(payload_length + 1u);
    if (!event->payload_json) { free(event); return -1; }
    memcpy(event->payload_json, payload_json, payload_length + 1u);
    event->payload_length = payload_length;
    event->window_id = window_id;
    memcpy(event->event_name, event_name, name_length + 1u);
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        runtime->uiweb_event_count >= FLAT_RUNTIME_UIWEB_EVENT_MAX ||
        payload_length > FLAT_RUNTIME_UIWEB_EVENT_BYTES_MAX - runtime->uiweb_event_bytes) {
        runtime_unlock(runtime);
        runtime_uiweb_event_free(event);
        return -3;
    }
    if (runtime->uiweb_events_tail) runtime->uiweb_events_tail->next = event;
    else runtime->uiweb_events_head = event;
    runtime->uiweb_events_tail = event;
    runtime->uiweb_event_count++;
    runtime->uiweb_event_bytes += payload_length;
    runtime_unlock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;
}

static int runtime_uiweb_dispatch_event(FlatRuntime *runtime) {
    FlatRuntimeUiWebEvent *event;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, values[2], envelope;
    char keys[2][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    uint32_t object_id = 0;
    int rc = -1;
    if (!runtime) return -1;
    runtime_lock(runtime);
    if (runtime->uiweb_event_dispatching || !runtime->uiweb_events_head) {
        runtime_unlock(runtime);
        return 0;
    }
    runtime->uiweb_event_dispatching = 1;
    event = runtime->uiweb_events_head;
    runtime->uiweb_events_head = event->next;
    if (!runtime->uiweb_events_head) runtime->uiweb_events_tail = NULL;
    event->next = NULL;
    if (runtime->uiweb_event_count) runtime->uiweb_event_count--;
    if (runtime->uiweb_event_bytes >= event->payload_length)
        runtime->uiweb_event_bytes -= event->payload_length;
    runtime_unlock(runtime);

    memset(&payload, 0, sizeof payload);
    memset(values, 0, sizeof values);
    memset(&envelope, 0, sizeof envelope);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (coll && pool && flat_json_parse(event->payload_json, &payload, pool, coll) == 0 &&
        flat_value_set_number(&values[0], (double)event->window_id) == 0) {
        memcpy(keys[0], "windowId", sizeof "windowId");
        memcpy(keys[1], "payload", sizeof "payload");
        values[1] = payload;
        flat_value_retain(coll, pool, &values[1]);
        if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                           values, 2, &object_id) == 0 &&
            flat_value_set_object(&envelope, object_id) == 0) {
            flat_value_retain(coll, pool, &envelope);
            rc = flat_runtime_event_publish(runtime, event->window_id, "uiweb",
                                            event->event_name, &envelope,
                                            coll, pool, NULL);
        }
    }
    flat_value_release(coll, pool, &envelope);
    flat_value_release(coll, pool, &values[1]);
    flat_value_release(coll, pool, &payload);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);

    runtime_lock(runtime);
    runtime->uiweb_event_dispatching = 0;
    if (rc == -2 && runtime->lifecycle == FLAT_RUNTIME_RUNNING) {
        event->next = runtime->uiweb_events_head;
        runtime->uiweb_events_head = event;
        if (!runtime->uiweb_events_tail) runtime->uiweb_events_tail = event;
        runtime->uiweb_event_count++;
        runtime->uiweb_event_bytes += event->payload_length;
        event = NULL;
    }
    runtime_unlock(runtime);
    if (rc >= 0 && strcmp(event ? event->event_name : "", "close") == 0)
        runtime_uiweb_wake_waiters(runtime);
    runtime_uiweb_event_free(event);
    return rc == -2 ? 0 : (rc < 0 ? -1 : 1);
}

#ifdef FLAT_WASM_BUILD
int flat_runtime_wasm_uiweb_event_enqueue(uint64_t window_id, const char *event_name,
                                          const char *payload_json) {
    return runtime_uiweb_event_enqueue(runtime_wasm_active_uiweb_runtime, window_id,
                                       event_name, payload_json);
}
#else
static int runtime_native_uiweb_event_callback(void *user, uint64_t window_id,
                                                const char *event_name,
                                                const char *payload_json) {
    return runtime_uiweb_event_enqueue((FlatRuntime *)user, window_id, event_name,
                                       payload_json);
}
#endif

static FlatRuntimeMqEntry *runtime_mq_find_locked(FlatRuntime *runtime, FlatMqId id);
static int runtime_task_create_internal(FlatRuntime *runtime, const FlatBytecode *bc,
                                        const FlatVmOptions *opts, const char *entry_label,
                                        FlatTaskState initial_state, const FlatValue *args,
                                        size_t arg_count, FlatCollectionPool *source_coll,
                                        FlatStringPool *source_pool, FlatFileTable *source_files,
                                        FlatEventSubscriptionId event_subscription_id,
                                        uint64_t event_delivery_sequence,
                                        int is_ui_task, FlatTaskId *out_id);
static void runtime_event_handler_task_finished_locked(FlatRuntime *runtime,
                                                        FlatTaskRecord *task);
static int runtime_task_native_spawn(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                     const char *entry_label, const FlatValue *args,
                                     size_t arg_count, FlatCollectionPool *source_coll,
                                     FlatStringPool *source_pool, FlatFileTable *source_files,
                                     uint64_t *out_id);
static int runtime_task_native_spawn_ui(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                        const char *entry_label, const FlatValue *args,
                                        size_t arg_count, FlatCollectionPool *source_coll,
                                        FlatStringPool *source_pool, FlatFileTable *source_files,
                                        uint64_t *out_id);
static int runtime_task_native_spawn_for(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                         uint64_t source_id, const char *source_kind,
                                         const char *event_name, const char *handler_label,
                                         const FlatValue *args, size_t arg_count,
                                         FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                                         FlatFileTable *source_files,
                                         const FlatEventSubscriptionOptions *options,
                                         uint64_t *out_subscription_id);
static int runtime_task_native_topic_create(void *user, uint64_t task_id, uint64_t *out_topic_id);
static int runtime_task_native_topic_create_event(void *user, uint64_t task_id, uint64_t topic_id,
                                                  const char *event_name);
static int runtime_task_native_topic_emit(void *user, uint64_t task_id, uint64_t topic_id,
                                          const char *event_name, const FlatValue *value,
                                          FlatCollectionPool *source_coll,
                                          FlatStringPool *source_pool, FlatFileTable *source_files);
static int runtime_task_native_event_publish(void *user, uint64_t task_id, uint64_t source_id,
                                             const char *source_kind, const char *event_name,
                                             const FlatValue *value,
                                             FlatCollectionPool *source_coll,
                                             FlatStringPool *source_pool,
                                             FlatFileTable *source_files);
static int runtime_task_native_topic_close_event(void *user, uint64_t task_id, uint64_t topic_id,
                                                 const char *event_name);
static int runtime_task_native_topic_close_topic(void *user, uint64_t task_id, uint64_t topic_id);
static int runtime_task_native_topic_resource_state(void *user, uint64_t topic_id);
static int runtime_task_native_stop_for(void *user, uint64_t parent_id,
                                        uint64_t subscription_id);
static int runtime_task_native_cancel_for(void *user, uint64_t parent_id,
                                          uint64_t subscription_id);
static int runtime_task_native_cancel_task(void *user, uint64_t parent_id, uint64_t target_id);
static int runtime_task_native_shutdown(void *user, uint64_t parent_id);
static int runtime_task_native_is_cancelled(void *user, uint64_t task_id);
static int runtime_event_cancel_all(FlatRuntime *runtime);
static int runtime_task_native_wait(void *user, uint64_t waiter_id, uint64_t target_id);
static int runtime_task_native_event_wait(void *user, uint64_t task_id,
                                          uint64_t subscription_id, int wait_kind,
                                          uint64_t target, uint64_t idle_ms,
                                          uint64_t timeout_ms);
static int runtime_task_native_dblm_wait_register(void *user, uint64_t task_id,
                                                  uint64_t source_id,
                                                  const FlatTaskDblmResizeSnapshot *initial,
                                                  uint64_t timeout_ms,
                                                  FlatTaskDblmResizeSnapshot *out_completed);
static int runtime_task_native_dblm_wait_take(void *user, uint64_t task_id,
                                              FlatTaskDblmResizeSnapshot *out_result);
static int runtime_task_native_dblm_wait_signal(void *user, uint64_t source_id,
                                                const FlatTaskDblmResizeSnapshot *terminal);
static void runtime_event_wake_waiters_locked(FlatRuntime *runtime,
                                               FlatRuntimeEventSubscription *sub);
static int runtime_task_native_sleep(void *user, uint64_t task_id, uint64_t delay_ms);
static int runtime_task_native_state(void *user, uint64_t task_id, int *out_state);
static int runtime_task_native_result(void *user, uint64_t task_id,
                                      FlatVmResult *out_result, int *out_task_state);
static int runtime_task_native_channel_create(void *user, uint64_t task_id, uint64_t *out_channel_id);
static int runtime_task_is_running(FlatRuntime *runtime, FlatTaskId task_id);
static int runtime_task_wait_mq(FlatRuntime *runtime, FlatTaskId task_id, FlatMqId queue_id, int direction);
static int runtime_task_wait_mq_until(FlatRuntime *runtime, FlatTaskId task_id, FlatMqId queue_id, uint64_t timeout_ms);
static void runtime_task_mq_delivery_adjust(FlatRuntime *runtime, FlatTaskId task_id, int delta);
static int runtime_task_native_mq_create(void *user, uint64_t task_id, size_t capacity, uint64_t *out_queue_id);
static int runtime_task_native_mq_try_send(void *user, uint64_t task_id, uint64_t queue_id, const FlatValue *payload, FlatCollectionPool *source_coll, FlatStringPool *source_pool, FlatFileTable *source_files);
static int runtime_task_native_mq_send(void *user, uint64_t task_id, uint64_t queue_id, const FlatValue *payload, FlatCollectionPool *source_coll, FlatStringPool *source_pool, FlatFileTable *source_files);
static int runtime_task_native_mq_ack(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
static int runtime_task_native_mq_nack(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, int requeue);
static int runtime_task_native_mq_receive_until(void *user, uint64_t task_id, uint64_t queue_id, uint64_t timeout_ms, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, uint64_t *out_message_id, FlatValue *out_payload);
static int runtime_task_native_mq_receive(void *user, uint64_t task_id, uint64_t queue_id,
                                              FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                              FlatFileTable *destination_files, uint64_t *out_message_id,
                                              FlatValue *out_payload);
static int runtime_task_native_mq_try_receive(void *user, uint64_t task_id, uint64_t queue_id,
                                              FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                              FlatFileTable *destination_files, uint64_t *out_message_id,
                                              FlatValue *out_payload);
static int runtime_task_native_mq_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
static int runtime_task_native_mq_drop(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_dropped);
static int runtime_task_native_mq_send_lock(void *user, uint64_t task_id, uint64_t queue_id);
static int runtime_task_native_mq_send_unlock(void *user, uint64_t task_id, uint64_t queue_id);
static int runtime_task_native_mq_close(void *user, uint64_t task_id, uint64_t queue_id);
static int runtime_task_native_mq_no_reply_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
static int runtime_task_native_mq_get_no_reply(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info);
static int runtime_task_native_mq_get_by_id(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, FlatValue *out_payload);
static int runtime_task_native_mq_requeue(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
static int runtime_task_native_mq_discard(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
static int runtime_task_native_mq_set_retry_policy(void *user, uint64_t task_id, uint64_t queue_id, uint64_t max_attempts, uint64_t retry_delay_ms, uint64_t backoff, uint64_t max_retry_delay_ms);
static int runtime_task_native_mq_set_dead_letter_queue(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t dead_letter_queue_id);
static int runtime_task_native_mq_dead_letter(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t message_id);
static int runtime_task_native_mq_dlq_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
static int runtime_task_native_mq_get_dlq(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info);
static int runtime_task_native_mq_get_dlq_by_id(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, FlatValue *out_payload);
static int runtime_task_native_mq_requeue_from_dlq(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id, uint64_t destination_id);
static int runtime_task_native_mq_discard_dlq(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id);
static int runtime_task_native_mq_state(void *user, uint64_t task_id, uint64_t queue_id, FlatMqState *out_state);
static int runtime_task_native_mq_consumer_stats(void *user, uint64_t task_id, uint64_t queue_id, uint64_t consumer_id, FlatMqConsumerStats *out_stats);
static int runtime_task_native_mq_retry_stats(void *user, uint64_t task_id, uint64_t queue_id, FlatMqRetryStats *out_stats);
static int runtime_task_native_mq_dlq_stats(void *user, uint64_t task_id, uint64_t queue_id, FlatMqDlqStats *out_stats);
static int runtime_task_native_channel_set(void *user, uint64_t task_id, uint64_t channel_id,
                                           const char *name, const FlatValue *value,
                                           FlatCollectionPool *source_coll,
                                           FlatStringPool *source_pool,
                                           FlatFileTable *source_files);
static int runtime_task_native_channel_var(void *user, uint64_t task_id, uint64_t channel_id,
                                           const char *name,
                                           FlatCollectionPool *destination_coll,
                                           FlatStringPool *destination_pool,
                                           FlatFileTable *destination_files,
                                           FlatValue *out_value);
static int runtime_task_native_channel_lock(void *user, uint64_t task_id, uint64_t channel_id);
static int runtime_task_native_channel_unlock(void *user, uint64_t task_id, uint64_t channel_id);
static int runtime_task_native_channel_revert(void *user, uint64_t task_id, uint64_t channel_id);
static int runtime_task_native_channel_destroy(void *user, uint64_t task_id, uint64_t channel_id);
static int runtime_task_native_uiweb_create(void *user, uint64_t task_id, uint64_t *out_window_id);
static int runtime_task_native_uiweb_start(void *user, uint64_t task_id, uint64_t *out_ui_id);
static int runtime_task_native_uiweb_html(void *user, uint64_t task_id, uint64_t window_id, const char *html);
static int runtime_task_native_uiweb_title(void *user, uint64_t task_id, uint64_t window_id, const char *title);
static int runtime_task_native_uiweb_evaljs(void *user, uint64_t task_id, uint64_t window_id, const char *javascript);
static int runtime_task_native_uiweb_close(void *user, uint64_t task_id, uint64_t window_id);
static int runtime_task_native_uiweb_stop(void *user, uint64_t task_id, uint64_t ui_id);
static int runtime_task_native_uiweb_wait(void *user, uint64_t task_id, uint64_t ui_id);
static int runtime_task_native_uiweb_state(void *user, uint64_t task_id, uint64_t ui_id, int *out_state);
static int runtime_task_native_socket_supported(void *user);
static int runtime_task_native_socket_connect(void *user, const char *url, long connect_timeout_ms,
                                              size_t max_frame_bytes, uint64_t *out_id);
static int runtime_task_native_socket_send(void *user, uint64_t socket_id, int opcode,
                                           const void *data, size_t length);
static int runtime_task_native_socket_close(void *user, uint64_t socket_id);
static int runtime_task_native_socket_listen(void *user, const char *host, uint16_t port,
                                             int backlog, uint64_t *id, uint16_t *bound);
static int runtime_task_native_wss_listen(void *user, const char *host, uint16_t port,
                                          int backlog, const char *certificate_file,
                                          const char *private_key_file,
                                          uint64_t *listener_id, uint16_t *bound_port);
static int runtime_task_native_socket_stop(void *user, uint64_t listener_id);
static int runtime_task_native_socket_listener_source(void *user, uint64_t listener_id,
                                                      uint64_t *source_id);
static int runtime_task_native_socket_server_send(void *user, uint64_t peer_id, int opcode,
                                                  const void *data, size_t length);
static int runtime_task_native_socket_server_close(void *user, uint64_t peer_id);
static int runtime_task_native_socket_server_close_all(void *user, uint64_t listener_id);
static int runtime_task_native_socket_peer_state(void *user, uint64_t peer_id);
static int runtime_task_native_socket_listener_state(void *user, uint64_t listener_id);
static int runtime_task_native_socket_listener_peers(void *user, uint64_t listener_id, uint64_t **ids, size_t *count);
static int runtime_task_native_tcp_connect(void *user, const char *host, uint16_t port,
                                            uint32_t timeout_ms,
                                            uint64_t *socket_id, uint64_t *source_id);
static int runtime_task_native_tls_connect(void *user, const char *host, uint16_t port,
                                            uint32_t timeout_ms, const char *peer_hostname,
                                            const char *ca_file, uint64_t *socket_id,
                                            uint64_t *source_id);
static int runtime_task_native_tls_listen(void *user, const char *host, uint16_t port,
                                           int backlog, const char *certificate_file,
                                           const char *private_key_file,
                                           uint64_t *listener_id, uint64_t *source_id,
                                           uint16_t *bound_port);
static int runtime_task_native_tcp_peer_source(void *user, uint64_t socket_id, uint64_t *source_id);
static int runtime_task_native_tcp_listen(void *user, const char *host, uint16_t port, int backlog,
                                          uint64_t *listener_id, uint64_t *source_id, uint16_t *bound_port);
static int runtime_task_native_tcp_listener_source(void *user, uint64_t listener_id, uint64_t *source_id);
static int runtime_task_native_tcp_listener_port(void *user, uint64_t listener_id, uint16_t *bound_port);
static int runtime_task_native_tcp_stop(void *user, uint64_t listener_id);
static int runtime_task_native_tcp_send(void *user, uint64_t peer_id, const void *data, size_t length);
static int runtime_task_native_tcp_shutdown_write(void *user, uint64_t peer_id);
static int runtime_task_native_tcp_close(void *user, uint64_t peer_id);
static int runtime_task_native_tcp_peer_state(void *user, uint64_t peer_id);
static int runtime_task_native_tcp_wait_io(void *user, uint64_t task_id,
                                           uint64_t peer_id, unsigned events);
static int runtime_task_native_tcp_listener_state(void *user, uint64_t listener_id);
static int runtime_task_native_udp_bind(void *user, const char *host, uint16_t port, uint64_t *id, uint64_t *source, uint16_t *bound);
static int runtime_task_native_udp_source(void *user, uint64_t id, uint64_t *source);
static int runtime_task_native_udp_bound_port(void *user, uint64_t id, uint16_t *port);
static int runtime_task_native_udp_send_to(void *user, uint64_t id, const char *host, uint16_t port, const void *data, size_t length);
static int runtime_task_native_udp_close(void *user, uint64_t id);
static int runtime_task_native_udp_state(void *user, uint64_t id);
static FlatChannel *runtime_channel_acquire(FlatRuntime *runtime, FlatChannelId id);
static FlatChannel *runtime_channel_acquire_for_owner(FlatRuntime *runtime, FlatChannelId id,
                                                       FlatTaskId owner_id);
static int runtime_task_wait_channel(FlatRuntime *runtime, FlatTaskId task_id,
                                     FlatChannelId channel_id);
static int runtime_task_wait_tcp(FlatRuntime *runtime, FlatTaskId task_id,
                                 uint64_t socket_id, unsigned events);
static int runtime_channel_add_user_locked(FlatChannel *channel, FlatTaskId task_id);
static void runtime_release_task_channel_refs(FlatRuntime *runtime, FlatTaskId task_id);
static void runtime_abort_task_channel_transactions_locked(FlatRuntime *runtime, FlatTaskId task_id);
static void runtime_release_task_channel_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static int runtime_register_task_mq_refs(FlatRuntime *runtime, FlatTaskId task_id,
                                         const FlatValue *args, size_t arg_count);
static void runtime_release_task_mq_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static int runtime_mq_add_user_locked(FlatRuntimeMqEntry *entry, FlatTaskId task_id);
static int runtime_task_native_mq_close_owned(FlatRuntime *runtime, FlatTaskId task_id,
                                              FlatMqId queue_id);
static int runtime_task_is_running(FlatRuntime *runtime, FlatTaskId task_id);
static int runtime_channel_destroy_owned(FlatRuntime *runtime, FlatChannelId id,
                                         FlatTaskId owner_id);
static int runtime_channel_create_owned(FlatRuntime *runtime, FlatTaskId owner_id,
                                        FlatChannelId *out_id);

static void runtime_lock(FlatRuntime *runtime) {
    if (runtime) (void)flat_mutex_lock(&runtime->scheduler_mutex);
}

static void runtime_unlock(FlatRuntime *runtime) {
    if (runtime) (void)flat_mutex_unlock(&runtime->scheduler_mutex);
}

void flat_runtime_scheduler_lock(FlatRuntime *runtime) {
    runtime_lock(runtime);
}

void flat_runtime_scheduler_unlock(FlatRuntime *runtime) {
    runtime_unlock(runtime);
}

void *flat_runtime_topic_registry_ptr(FlatRuntime *runtime) {
    return runtime ? runtime->topic_registry : NULL;
}

void flat_runtime_topic_registry_set(FlatRuntime *runtime, void *registry) {
    if (runtime) runtime->topic_registry = registry;
}

int flat_runtime_allocate_socket_source_id(FlatRuntime *runtime, uint64_t *out_id) {
    uint64_t id;
    if (out_id) *out_id = 0;
    if (!runtime || !out_id) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        runtime->next_socket_source_id == 0 ||
        runtime->next_socket_source_id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime);
        return -1;
    }
    id = runtime->next_socket_source_id++;
    runtime_unlock(runtime);
    *out_id = id;
    return 0;
}

int flat_runtime_virtual_udp_attach(FlatRuntime *runtime, FlatVirtualNet *network) {
    FlatRuntimeVirtualUdp *adapter;
    if (!runtime || !network) return -1;
    adapter = flat_runtime_virtual_udp_create(runtime, network);
    if (!adapter) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->virtual_udp) {
        runtime_unlock(runtime);
        (void)flat_runtime_virtual_udp_destroy(adapter);
        return -1;
    }
    runtime->virtual_udp = adapter;
    runtime_unlock(runtime);
    return 0;
}

FlatRuntimeVirtualUdp *flat_runtime_virtual_udp_get(FlatRuntime *runtime) {
    FlatRuntimeVirtualUdp *adapter;
    if (!runtime) return NULL;
    runtime_lock(runtime);
    adapter = runtime->virtual_udp;
    runtime_unlock(runtime);
    return adapter;
}

int flat_runtime_virtual_tcp_attach(FlatRuntime *runtime, FlatVirtualNet *network) {
    FlatRuntimeVirtualTcp *adapter;
    if (!runtime || !network) return -1;
    adapter = flat_runtime_virtual_tcp_create(runtime, network);
    if (!adapter) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->virtual_tcp) {
        runtime_unlock(runtime);
        (void)flat_runtime_virtual_tcp_destroy(adapter);
        return -1;
    }
    runtime->virtual_tcp = adapter;
    runtime_unlock(runtime);
    return 0;
}

FlatRuntimeVirtualTcp *flat_runtime_virtual_tcp_get(FlatRuntime *runtime) {
    FlatRuntimeVirtualTcp *adapter;
    if (!runtime) return NULL;
    runtime_lock(runtime);
    adapter = runtime->virtual_tcp;
    runtime_unlock(runtime);
    return adapter;
}

FlatRuntimeUdp *flat_runtime_udp_get(FlatRuntime *runtime) {
#ifndef FLAT_WASM_BUILD
    FlatRuntimeUdp *udp = NULL;
    if (!runtime) return NULL;
    runtime_lock(runtime);
    if (!runtime->udp && runtime->lifecycle == FLAT_RUNTIME_RUNNING)
        runtime->udp = flat_runtime_udp_create(runtime);
    udp = runtime->udp;
    runtime_unlock(runtime);
    return udp;
#else
    (void)runtime;
    return NULL;
#endif
}

FlatRuntimeTcp *flat_runtime_tcp_get(FlatRuntime *runtime) {
    if (!runtime) return NULL;
#ifdef FLAT_WASM_BUILD
    return NULL;
#else
    FlatRuntimeTcp *tcp = NULL;
    runtime_lock(runtime);
    if (!runtime->tcp && runtime->lifecycle == FLAT_RUNTIME_RUNNING)
        runtime->tcp = flat_runtime_tcp_create(runtime);
    tcp = runtime->tcp;
    runtime_unlock(runtime);
    return tcp;
#endif
}

#if FLAT_WITH_WS_SERVER
#define FLAT_RUNTIME_WS_PENDING_PEERS_MAX 1024u
#define FLAT_RUNTIME_WS_PENDING_EVENTS_MAX 1024u
#define FLAT_RUNTIME_WS_PENDING_EVENT_BYTES_MAX (16u * 1024u * 1024u)
#define FLAT_RUNTIME_WS_PEER_TOKEN (UINT64_C(1) << 63)

#define FLAT_RUNTIME_WS_BROKER_EVENTS_MAX 2048u
#define FLAT_RUNTIME_WS_BROKER_EVENT_BYTES_MAX (16u * 1024u * 1024u)

static void runtime_ws_broker_event_free(FlatRuntimeWsBrokerEvent *node) {
    if (!node) return;
    free(node->data);
    free(node);
}

static FlatRuntimeWsBrokerEvent *runtime_ws_broker_event_create(
        uint64_t peer_id, uint64_t source_id, FlatRuntimeWsBrokerEventKind kind,
        FlatWsServerOpcode opcode, const void *data, size_t length) {
    FlatRuntimeWsBrokerEvent *node;
    if (!peer_id || (length && !data)) return NULL;
    node = (FlatRuntimeWsBrokerEvent *)calloc(1, sizeof *node);
    if (!node) return NULL;
    node->peer_id = peer_id;
    node->source_id = source_id;
    node->kind = kind;
    node->opcode = opcode;
    node->length = length;
    if (length) {
        node->data = (unsigned char *)malloc(length);
        if (!node->data) { free(node); return NULL; }
        memcpy(node->data, data, length);
    }
    return node;
}

static int runtime_ws_broker_append_locked(FlatRuntime *runtime,
                                           FlatRuntimeWsBrokerEvent *node) {
    if (!runtime || !node || runtime->ws_broker_event_count >=
            FLAT_RUNTIME_WS_BROKER_EVENTS_MAX ||
        node->length > FLAT_RUNTIME_WS_BROKER_EVENT_BYTES_MAX -
                       runtime->ws_broker_event_bytes) return -1;
    if (runtime->ws_broker_events_tail)
        runtime->ws_broker_events_tail->next = node;
    else
        runtime->ws_broker_events_head = node;
    runtime->ws_broker_events_tail = node;
    runtime->ws_broker_event_count++;
    runtime->ws_broker_event_bytes += node->length;
    return 0;
}

static int runtime_ws_broker_append_terminal_locked(FlatRuntime *runtime,
                                                    FlatRuntimeWsBrokerEvent *node) {
    if (!runtime || !node || node->length != 0 ||
        runtime->ws_broker_event_count >=
            FLAT_RUNTIME_WS_BROKER_EVENTS_MAX + FLAT_RUNTIME_WS_PENDING_PEERS_MAX)
        return -1;
    if (runtime->ws_broker_events_tail)
        runtime->ws_broker_events_tail->next = node;
    else
        runtime->ws_broker_events_head = node;
    runtime->ws_broker_events_tail = node;
    runtime->ws_broker_event_count++;
    return 0;
}

static FlatRuntimeWsPeerLifecycle **runtime_ws_peer_lifecycle_link_locked(
        FlatRuntime *runtime, uint64_t peer_id) {
    FlatRuntimeWsPeerLifecycle **link = &runtime->ws_peer_lifecycles;
    while (*link && (*link)->peer_id != peer_id) link = &(*link)->next;
    return link;
}

static FlatRuntimeWsListenerLifecycle **runtime_ws_listener_lifecycle_link_locked(
        FlatRuntime *runtime, uint64_t listener_id) {
    FlatRuntimeWsListenerLifecycle **link = &runtime->ws_listener_lifecycles;
    while (*link && (*link)->listener_id != listener_id) link = &(*link)->next;
    return link;
}

static int runtime_ws_close_registered_peer(FlatRuntime *runtime, uint64_t peer_id) {
    intptr_t descriptor = (intptr_t)-1;
    FlatRuntimeWsPeerLifecycle **state_link;
    FlatRuntimeWsPeerLifecycle *state = NULL;
    FlatRuntimeWsBrokerEvent *close_event = NULL;
    int wake = 0;
    int close_rc = -1;
    if (!runtime || !runtime->ws_server_registry) return -1;
    runtime_lock(runtime);
    if (flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                                                peer_id, &descriptor) == 0) {
        (void)flat_io_service_remove(runtime->io_service, descriptor);
        state_link = runtime_ws_peer_lifecycle_link_locked(runtime, peer_id);
        state = *state_link;
        if (state && !state->closed) {
            close_event = runtime_ws_broker_event_create(peer_id, state->source_id,
                FLAT_RUNTIME_WS_BROKER_CLOSE, FLAT_WS_SERVER_CLOSE, NULL, 0);
            if (close_event && runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
                runtime_ws_broker_append_terminal_locked(runtime, close_event) == 0) {
                close_event = NULL;
                state->closed = 1;
                wake = 1;
            }
        }
        close_rc = flat_ws_server_registry_close_peer(runtime->ws_server_registry, peer_id);
    }
    runtime_unlock(runtime);
    runtime_ws_broker_event_free(close_event);
    if (wake) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return close_rc;
}

static void runtime_ws_queue_peer(FlatRuntime *runtime, uint64_t listener_id,
                                  uint64_t peer_id) {
    FlatRuntimeWsPendingPeer *node = (FlatRuntimeWsPendingPeer *)calloc(1, sizeof *node);
    FlatRuntimeWsPeerLifecycle *state = (FlatRuntimeWsPeerLifecycle *)calloc(1, sizeof *state);
    FlatRuntimeWsBrokerEvent *connection_event = NULL, *open_event = NULL;
    FlatRuntimeWsListenerLifecycle *listener_state;
    uint64_t source_id = 0, listener_source_id = 0;
    int queued = 0;
    if (!node || !state || flat_runtime_allocate_socket_source_id(runtime, &source_id) != 0) goto fail;
    runtime_lock(runtime);
    listener_state = *runtime_ws_listener_lifecycle_link_locked(runtime, listener_id);
    if (listener_state) listener_source_id = listener_state->source_id;
    runtime_unlock(runtime);
    if (!listener_source_id) goto fail;
    connection_event = runtime_ws_broker_event_create(peer_id, listener_source_id,
        FLAT_RUNTIME_WS_BROKER_CONNECTION, FLAT_WS_SERVER_TEXT, NULL, 0);
    open_event = runtime_ws_broker_event_create(peer_id, source_id,
        FLAT_RUNTIME_WS_BROKER_OPEN, FLAT_WS_SERVER_TEXT, NULL, 0);
    if (!connection_event || !open_event) goto fail;
    connection_event->listener_id = listener_id;
    connection_event->peer_source_id = source_id;
    node->listener_id = listener_id;
    node->peer_id = peer_id;
    node->source_id = source_id;
    state->peer_id = peer_id;
    state->source_id = source_id;
    runtime_lock(runtime);
    if (runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
        runtime->ws_pending_peer_count < FLAT_RUNTIME_WS_PENDING_PEERS_MAX &&
        runtime->ws_broker_event_count <= FLAT_RUNTIME_WS_BROKER_EVENTS_MAX - 2u &&
        !*runtime_ws_peer_lifecycle_link_locked(runtime, peer_id) &&
        *runtime_ws_listener_lifecycle_link_locked(runtime, listener_id) &&
        runtime_ws_broker_append_locked(runtime, connection_event) == 0 &&
        runtime_ws_broker_append_locked(runtime, open_event) == 0) {
        state->next = runtime->ws_peer_lifecycles;
        runtime->ws_peer_lifecycles = state;
        state = NULL;
        if (runtime->ws_pending_peers_tail)
            runtime->ws_pending_peers_tail->next = node;
        else
            runtime->ws_pending_peers_head = node;
        runtime->ws_pending_peers_tail = node;
        runtime->ws_pending_peer_count++;
        node = NULL;
        connection_event = NULL;
        open_event = NULL;
        queued = 1;
    }
    runtime_unlock(runtime);
    if (queued) {
        (void)flat_ready_queue_wake_all(&runtime->ready_queue);
        return;
    }
fail:
    free(node);
    free(state);
    runtime_ws_broker_event_free(connection_event);
    runtime_ws_broker_event_free(open_event);
    runtime_ws_close_registered_peer(runtime, peer_id);
}

static int runtime_ws_queue_control_response(FlatRuntime *runtime, uint64_t peer_id,
                                             FlatWsServerOpcode opcode,
                                             const void *data, unsigned long length) {
    intptr_t descriptor = (intptr_t)-1;
    int rc;
    if (!runtime || !runtime->ws_server_registry || !runtime->io_service) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                                                peer_id, &descriptor) != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    if (opcode == FLAT_WS_SERVER_CLOSE) {
        rc = flat_ws_server_registry_send_close_enqueue(runtime->ws_server_registry,
            peer_id, data, length, NULL, 0);
    } else {
        rc = flat_ws_server_registry_send_enqueue(runtime->ws_server_registry,
            peer_id, opcode, data, length, NULL, 0);
    }
    if (rc == 0
#ifdef FLAT_RUNTIME_TESTING
        && !runtime_test_ws_peer_writes_paused_locked(runtime, peer_id)
#endif
        && flat_io_service_modify(runtime->io_service, descriptor,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE,
            FLAT_RUNTIME_WS_PEER_TOKEN | peer_id) != 0) {
        (void)flat_io_service_remove(runtime->io_service, descriptor);
        rc = -1;
    }
    runtime_unlock(runtime);
    return rc;
}

static int runtime_ws_queue_frame_event(FlatRuntime *runtime, uint64_t peer_id,
                                        FlatWsServerFrameEvent *event) {
    FlatRuntimeWsPendingEvent *node;
    FlatRuntimeWsBrokerEvent *broker_event = NULL;
    uint64_t source_id = 0;
    int is_data;
    int queued = 0;
    if (!runtime || !event) return -1;
    node = (FlatRuntimeWsPendingEvent *)calloc(1, sizeof *node);
    if (!node) {
        flat_ws_server_frame_event_free(event);
        return -1;
    }
    node->peer_id = peer_id;
    node->event = *event;
    memset(event, 0, sizeof *event);
    is_data = node->event.opcode == FLAT_WS_SERVER_TEXT ||
              node->event.opcode == FLAT_WS_SERVER_BINARY;
    if (is_data) {
        FlatRuntimeWsPeerLifecycle *state;
        runtime_lock(runtime);
        state = *runtime_ws_peer_lifecycle_link_locked(runtime, peer_id);
        if (state && !state->closed) source_id = state->source_id;
        runtime_unlock(runtime);
        if (!source_id) goto fail;
        broker_event = runtime_ws_broker_event_create(peer_id, source_id,
            FLAT_RUNTIME_WS_BROKER_RECEIVE, node->event.opcode,
            node->event.data, (size_t)node->event.length);
        if (!broker_event) goto fail;
    }
    runtime_lock(runtime);
    if (runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
        runtime->ws_pending_event_count < FLAT_RUNTIME_WS_PENDING_EVENTS_MAX &&
        node->event.length <= FLAT_RUNTIME_WS_PENDING_EVENT_BYTES_MAX -
                         runtime->ws_pending_event_bytes &&
        (!is_data || ((*runtime_ws_peer_lifecycle_link_locked(runtime, peer_id)) &&
          !(*runtime_ws_peer_lifecycle_link_locked(runtime, peer_id))->closed &&
          (*runtime_ws_peer_lifecycle_link_locked(runtime, peer_id))->source_id == source_id &&
          runtime_ws_broker_append_locked(runtime, broker_event) == 0))) {
        if (runtime->ws_pending_events_tail)
            runtime->ws_pending_events_tail->next = node;
        else
            runtime->ws_pending_events_head = node;
        runtime->ws_pending_events_tail = node;
        runtime->ws_pending_event_count++;
        runtime->ws_pending_event_bytes += (size_t)node->event.length;
        node = NULL;
        if (broker_event) broker_event = NULL;
        queued = 1;
    }
    runtime_unlock(runtime);
    if (queued) {
        (void)flat_ready_queue_wake_all(&runtime->ready_queue);
        return 0;
    }
fail:
    if (node) { flat_ws_server_frame_event_free(&node->event); free(node); }
    runtime_ws_broker_event_free(broker_event);
    return -1;
}

static int runtime_ws_publish_broker_event(FlatRuntime *runtime,
                                           FlatRuntimeWsBrokerEvent *node) {
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, values[3];
    char keys[3][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    uint32_t data_id = 0, object_id = 0;
    FlatSocketEvent event;
    int rc = -1;
    memset(&payload, 0, sizeof payload);
    memset(values, 0, sizeof values);
    if (!runtime || !node) return -1;
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!coll || !pool) goto done;
    switch (node->kind) {
        case FLAT_RUNTIME_WS_BROKER_OPEN:
            event = FLAT_SOCKET_EVENT_OPEN;
            if (flat_value_set_null(&payload) != 0) goto done;
            break;
        case FLAT_RUNTIME_WS_BROKER_CLOSE:
            event = FLAT_SOCKET_EVENT_CLOSE;
            if (flat_value_set_null(&payload) != 0) goto done;
            break;
        case FLAT_RUNTIME_WS_BROKER_ERROR:
            event = FLAT_SOCKET_EVENT_ERROR;
            if (flat_pool_alloc_copy(pool, node->data, node->length, &data_id) != 0 ||
                flat_value_set_str_ref(&payload, data_id) != 0) goto done;
            flat_value_retain(coll, pool, &payload);
            break;
        case FLAT_RUNTIME_WS_BROKER_RECEIVE:
            event = FLAT_SOCKET_EVENT_RECEIVE;
            memcpy(keys[0], "opcode", sizeof "opcode");
            memcpy(keys[1], "data", sizeof "data");
            if (flat_value_set_number(&values[0], (double)node->opcode) != 0 ||
                flat_pool_alloc_copy(pool, node->data, node->length, &data_id) != 0 ||
                flat_value_set_str_ref(&values[1], data_id) != 0) goto done;
            flat_value_retain(coll, pool, &values[1]);
            if (flat_obj_build(coll, pool,
                    (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 2,
                    &object_id) != 0 || flat_value_set_object(&payload, object_id) != 0)
                goto done;
            flat_value_retain(coll, pool, &payload);
            break;
        case FLAT_RUNTIME_WS_BROKER_CONNECTION:
            event = FLAT_SOCKET_EVENT_CONNECTION;
            memcpy(keys[0], "listenerId", sizeof "listenerId");
            memcpy(keys[1], "peerId", sizeof "peerId");
            memcpy(keys[2], "sourceId", sizeof "sourceId");
            if (flat_value_set_number(&values[0], (double)node->listener_id) != 0 ||
                flat_value_set_number(&values[1], (double)node->peer_id) != 0 ||
                flat_value_set_number(&values[2], (double)node->peer_source_id) != 0 ||
                flat_obj_build(coll, pool,
                    (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 3,
                    &object_id) != 0 || flat_value_set_object(&payload, object_id) != 0)
                goto done;
            flat_value_retain(coll, pool, &payload);
            break;
        default:
            goto done;
    }
    rc = flat_runtime_socket_event_publish(runtime, node->source_id, event,
                                            &payload, coll, pool, NULL);
done:
    flat_value_release(coll, pool, &payload);
    flat_value_release(coll, pool, &values[1]);
    flat_value_release(coll, pool, &values[2]);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

/* Scheduler-side bridge: the I/O callback only queues native bytes. FlatValues
 * are constructed and published here, never from the reactor thread. */
static int runtime_ws_dispatch_broker_event(FlatRuntime *runtime) {
    FlatRuntimeWsBrokerEvent *node;
    int rc;
    if (!runtime) return -1;
    runtime_lock(runtime);
    if (runtime->ws_broker_dispatching || !runtime->ws_broker_events_head) {
        runtime_unlock(runtime);
        return 0;
    }
    runtime->ws_broker_dispatching = 1;
    node = runtime->ws_broker_events_head;
    runtime->ws_broker_events_head = node->next;
    if (!runtime->ws_broker_events_head) runtime->ws_broker_events_tail = NULL;
    node->next = NULL;
    if (runtime->ws_broker_event_count) runtime->ws_broker_event_count--;
    if (runtime->ws_broker_event_bytes >= node->length)
        runtime->ws_broker_event_bytes -= node->length;
    else runtime->ws_broker_event_bytes = 0;
    runtime_unlock(runtime);

    rc = runtime_ws_publish_broker_event(runtime, node);
    runtime_lock(runtime);
    runtime->ws_broker_dispatching = 0;
    if (rc == -2 && runtime->lifecycle == FLAT_RUNTIME_RUNNING) {
        node->next = runtime->ws_broker_events_head;
        runtime->ws_broker_events_head = node;
        if (!runtime->ws_broker_events_tail) runtime->ws_broker_events_tail = node;
        runtime->ws_broker_event_count++;
        runtime->ws_broker_event_bytes += node->length;
        node = NULL;
    }
    if (node && node->kind == FLAT_RUNTIME_WS_BROKER_CLOSE && rc != -2) {
        FlatRuntimeWsPeerLifecycle **state_link = runtime_ws_peer_lifecycle_link_locked(runtime, node->peer_id);
        FlatRuntimeWsPeerLifecycle *state = *state_link;
        if (state && state->closed) {
            *state_link = state->next;
            free(state);
        }
    }
    runtime_unlock(runtime);
    if (rc == -3) {
        uint64_t peer_id = node->peer_id;
        runtime_ws_broker_event_free(node);
        /* A subscriber selected hard overflow. Close the source rather than
         * silently continuing to deliver later messages on that peer. */
        runtime_ws_close_registered_peer(runtime, peer_id);
        return 1;
    }
    runtime_ws_broker_event_free(node);
    if (rc == -2) return 2; /* subscription queue backpressure; retry next scheduler turn */
    return rc < 0 ? -1 : 1;
}

static int runtime_ws_queue_broker_error(FlatRuntime *runtime, uint64_t peer_id,
                                         const char *message) {
    FlatRuntimeWsBrokerEvent *node;
    int queued = 0;
    size_t length;
    if (!runtime || !message) return -1;
    length = strlen(message);
    node = NULL;
    runtime_lock(runtime);
    {
        FlatRuntimeWsPeerLifecycle *state = *runtime_ws_peer_lifecycle_link_locked(runtime, peer_id);
        if (runtime->lifecycle == FLAT_RUNTIME_RUNNING && state && !state->closed) {
            node = runtime_ws_broker_event_create(peer_id, state->source_id,
                FLAT_RUNTIME_WS_BROKER_ERROR, FLAT_WS_SERVER_TEXT, message, length);
        }
    }
    if (node && runtime_ws_broker_append_locked(runtime, node) == 0) {
        node = NULL;
        queued = 1;
    }
    runtime_unlock(runtime);
    runtime_ws_broker_event_free(node);
    if (queued) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return queued ? 0 : -1;
}

/* The I/O thread owns readiness progression only. It never executes VM code or
 * publishes FlatValues. Listener tokens use the low ID namespace; peer tokens
 * set the high bit, which registry IDs deliberately never allocate. */
static void runtime_ws_io_callback(void *context, const FlatIoEvent *event) {
    FlatRuntime *runtime = (FlatRuntime *)context;
    if (!runtime || !event) return;

#ifdef FLAT_RUNTIME_TESTING
    if (event->token & FLAT_RUNTIME_WS_PEER_TOKEN) {
        uint64_t test_peer_id = event->token & ~FLAT_RUNTIME_WS_PEER_TOKEN;
        if (atomic_load(&runtime_test_ws_io_pause_enabled) &&
            atomic_load(&runtime_test_ws_io_pause_peer) ==
                (unsigned long long)test_peer_id) {
            struct timespec delay;
            delay.tv_sec = 0;
            delay.tv_nsec = 1000000L;
            atomic_store(&runtime_test_ws_io_pause_entered, 1);
            while (atomic_load(&runtime_test_ws_io_pause_enabled))
                (void)nanosleep(&delay, NULL);
        }
    }
#endif

    if (event->token & FLAT_RUNTIME_WS_PEER_TOKEN) {
        uint64_t peer_id = event->token & ~FLAT_RUNTIME_WS_PEER_TOKEN;
        unsigned transport_wanted = FLAT_IO_EVENT_READ;
        unsigned transport_readiness = event->events;
        int peer_state;
        int transport_rc = 1;
        if (event->events & (FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP))
            transport_readiness |= FLAT_IO_EVENT_READ;
        runtime_lock(runtime);
        peer_state = flat_ws_server_registry_peer_state(runtime->ws_server_registry,
                                                        peer_id);
        if (peer_state == 2) {
            transport_rc = flat_ws_server_registry_peer_transport_step_io(
                runtime->ws_server_registry, peer_id, transport_readiness,
                &transport_wanted, NULL, 0);
        }
        runtime_unlock(runtime);
        if (peer_state == 0 || peer_state >= 4 || transport_rc < 0) {
            runtime_ws_queue_broker_error(runtime, peer_id,
                "WebSocket peer transport failed");
            runtime_ws_close_registered_peer(runtime, peer_id);
            return;
        }
        if (peer_state == 3 && (event->events & (FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP))) {
            runtime_ws_close_registered_peer(runtime, peer_id);
            return; /* the peer disappeared before graceful output could drain */
        }
        if (peer_state == 3 && !(event->events & FLAT_IO_EVENT_WRITE))
            return; /* graceful CLOSE/TLS shutdown is output-driven */
        if (event->events & FLAT_IO_EVENT_WRITE) {
            intptr_t write_descriptor = (intptr_t)-1;
            int pending = 0;
            int close_after_flush = 0;
            int flush_rc;
            runtime_lock(runtime);
            if (flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                    peer_id, &write_descriptor) != 0) {
                runtime_unlock(runtime);
                return;
            }
            flush_rc = flat_ws_server_registry_send_flush(
                runtime->ws_server_registry, peer_id, &pending, &close_after_flush,
                NULL, 0);
            if (flush_rc >= 0 && (peer_state == 2 || peer_state == 3)) {
                unsigned flushed_wanted = FLAT_IO_EVENT_READ;
                int io_rc = flat_ws_server_registry_peer_transport_step_io(
                    runtime->ws_server_registry, peer_id, FLAT_IO_EVENT_WRITE,
                    &flushed_wanted, NULL, 0);
                if (io_rc < 0) flush_rc = -1;
                else transport_wanted |= flushed_wanted;
            }
            if (flush_rc < 0) {
                (void)flat_io_service_remove(runtime->io_service, write_descriptor);
                runtime_unlock(runtime);
                runtime_ws_queue_broker_error(runtime, peer_id,
                    "WebSocket peer send failed");
                runtime_ws_close_registered_peer(runtime, peer_id);
                return;
            }
            if (close_after_flush) {
                runtime_unlock(runtime);
                runtime_ws_close_registered_peer(runtime, peer_id);
                return;
            }
            (void)flat_io_service_modify(runtime->io_service, write_descriptor,
                FLAT_IO_EVENT_READ | ((pending || (transport_wanted & FLAT_IO_EVENT_WRITE))
                    ? FLAT_IO_EVENT_WRITE : 0), event->token);
            runtime_unlock(runtime);
            if (!(event->events & FLAT_IO_EVENT_READ) &&
                flat_ws_server_registry_peer_state(runtime->ws_server_registry,
                    peer_id) != 1) return;
        }
        if (peer_state == 3) return; /* CLOSE is queued; only drain output/TLS shutdown. */
        for (;;) {
            intptr_t descriptor = (intptr_t)-1;
            unsigned wanted = 0;
            uint64_t listener_id = 0;
            FlatWsServerFrameEvent frame_event;
            int rc;
            memset(&frame_event, 0, sizeof frame_event);
            runtime_lock(runtime);
            if (flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                                                         peer_id, &descriptor) != 0) {
                runtime_unlock(runtime);
                return; /* peer was concurrently closed */
            }
            rc = flat_ws_server_registry_frame_read(runtime->ws_server_registry,
                peer_id, &frame_event, NULL, 0);
            if (rc == -2) {
                /* The peer is still in HTTP Upgrade. Advance that state machine. */
                rc = flat_ws_server_registry_upgrade_step_io(runtime->ws_server_registry,
                    peer_id, event->events, &wanted, NULL, 0);
                if (rc == 0) {
                    (void)flat_io_service_modify(runtime->io_service, descriptor,
                                                 wanted, event->token);
                    runtime_unlock(runtime);
                    return;
                }
                if (rc == 1) {
                    if (flat_ws_server_registry_frame_start(runtime->ws_server_registry,
                                                            peer_id) == 0) {
                        (void)flat_io_service_modify(runtime->io_service, descriptor,
                            FLAT_IO_EVENT_READ, event->token);
                        (void)flat_ws_server_registry_peer_listener(
                            runtime->ws_server_registry, peer_id, &listener_id);
                        runtime_unlock(runtime);
                        runtime_ws_queue_peer(runtime, listener_id, peer_id);
                        return;
                    }
                    rc = -1;
                }
            }
            if (rc < 0) {
                (void)flat_io_service_remove(runtime->io_service, descriptor);
                runtime_unlock(runtime);
                flat_ws_server_frame_event_free(&frame_event);
                runtime_ws_queue_broker_error(runtime, peer_id,
                    "WebSocket peer transport or protocol error");
                runtime_ws_close_registered_peer(runtime, peer_id);
                return;
            }
            if (rc == 0) {
                (void)flat_io_service_modify(runtime->io_service, descriptor,
                    FLAT_IO_EVENT_READ | ((transport_wanted & FLAT_IO_EVENT_WRITE)
                        ? FLAT_IO_EVENT_WRITE : 0), event->token);
            }
            runtime_unlock(runtime);
            if (rc == 0) return; /* plaintext queue drained; preserve TLS WRITE interest */
            if (frame_event.opcode == FLAT_WS_SERVER_PING) {
                if (runtime_ws_queue_control_response(runtime, peer_id,
                        FLAT_WS_SERVER_PONG, frame_event.data,
                        (unsigned long)frame_event.length) != 0) {
                    flat_ws_server_frame_event_free(&frame_event);
                    runtime_ws_queue_broker_error(runtime, peer_id,
                        "WebSocket PONG queue failed");
                    runtime_ws_close_registered_peer(runtime, peer_id);
                    return;
                }
                /* The queue helper enables WRITE readiness, but the next
                 * frame_read() may drain to EAGAIN and rewrite the interest
                 * mask. Preserve the newly queued control frame's WRITE need. */
                transport_wanted |= FLAT_IO_EVENT_WRITE;
            } else if (frame_event.opcode == FLAT_WS_SERVER_CLOSE) {
                if (runtime_ws_queue_control_response(runtime, peer_id,
                        FLAT_WS_SERVER_CLOSE, frame_event.data,
                        (unsigned long)frame_event.length) != 0) {
                    flat_ws_server_frame_event_free(&frame_event);
                    runtime_ws_queue_broker_error(runtime, peer_id,
                        "WebSocket CLOSE queue failed");
                    runtime_ws_close_registered_peer(runtime, peer_id);
                    return;
                }
                transport_wanted |= FLAT_IO_EVENT_WRITE;
            }
            {
                int close_received = frame_event.opcode == FLAT_WS_SERVER_CLOSE;
                if (runtime_ws_queue_frame_event(runtime, peer_id, &frame_event) != 0) {
                    runtime_ws_queue_broker_error(runtime, peer_id,
                        "WebSocket receive event queue is full");
                    runtime_ws_close_registered_peer(runtime, peer_id);
                    return;
                }
                if (close_received) return; /* CLOSE response drains before descriptor close. */
            }
        }
        return;
    }

    if (!(event->events & FLAT_IO_EVENT_READ)) return;
    {
        unsigned accepted = 0;
        while (accepted < 32) {
            uint64_t peer_id = 0;
            intptr_t peer_descriptor = (intptr_t)-1;
            unsigned wanted = 0;
            int rc = flat_ws_server_registry_accept(runtime->ws_server_registry,
                                                    event->token, 0, &peer_id,
                                                    NULL, 0);
            if (rc != 0) break; /* nonblocking accept queue drained */
            if (flat_ws_server_registry_upgrade_begin(runtime->ws_server_registry,
                    peer_id, &peer_descriptor, &wanted, NULL, 0) != 0 ||
                flat_io_service_add(runtime->io_service, peer_descriptor, wanted,
                    FLAT_RUNTIME_WS_PEER_TOKEN | peer_id) != 0) {
                (void)flat_ws_server_registry_close_peer(runtime->ws_server_registry,
                                                          peer_id);
                accepted++;
                continue;
            }
            accepted++;
        }
    }
}
#endif

/* Dispatch publication is serialized by scheduler_mutex. Queue consumers
 * release the queue mutex before acquiring scheduler_mutex. */
static int runtime_dispatch_enqueue_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    int rc;
    if (!runtime || !task) return -1;
    rc = flat_task_dispatch_enqueue(&task->dispatch);
    if (rc <= 0) return rc;
    if (flat_ready_queue_push(&runtime->ready_queue, task->id) != 0) {
        task->dispatch.queued = 0;
        return -1;
    }
    return 1;
}

static int runtime_dispatch_wake_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    int rc;
    if (!runtime || !task) return -1;
    rc = flat_task_dispatch_wake(&task->dispatch);
    if (rc <= 0) return rc;
    if (flat_ready_queue_push(&runtime->ready_queue, task->id) != 0) {
        task->dispatch.queued = 0;
        return -1;
    }
    return 1;
}

static void runtime_uiweb_wake_waiters(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    int state = -1;
    int woke = 0;
    if (!runtime) return;
#ifdef FLAT_WASM_BUILD
    state = flat_wasm_uiweb_host_state();
#else
    (void)flat_uiweb_native_state(&state);
#endif
    if (state != 2) return;
    runtime_lock(runtime);
    for (task = runtime->tasks; task; task = task->next) {
        if (task->waiting_uiweb && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned && !task->dispatch.worker_owned) {
            task->waiting_uiweb = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
            woke = 1;
        }
    }
    runtime_unlock(runtime);
    if (woke) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
}

static void runtime_dispatch_dequeue_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    if (!runtime || !task) return;
    if (task->dispatch.queued)
        (void)flat_ready_queue_remove(&runtime->ready_queue, task->id);
    task->dispatch.queued = 0;
}

static FlatTaskRecord *runtime_find_task(const FlatRuntime *runtime, FlatTaskId id);
static int runtime_task_is_terminal(const FlatTaskRecord *task);
static int runtime_wait_would_cycle(const FlatRuntime *runtime, FlatTaskId waiter_id,
                                    FlatTaskId target_id);
static int runtime_wait_mq_would_cycle_locked(const FlatRuntime *runtime, FlatTaskId waiter_id,
                                               FlatMqId queue_id, int direction);
static int runtime_task_owns_channel_transaction(FlatRuntime *runtime, FlatTaskId task_id);

static void runtime_mutex_task_cleanup_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static void runtime_release_task_mutex_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static void runtime_resource_task_cleanup_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static void runtime_release_task_resource_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static void runtime_release_task_rw_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static FlatRuntimeBarrierEntry *runtime_find_barrier_locked(FlatRuntime *runtime, uint64_t id);
static int runtime_barrier_add_user_locked(FlatRuntimeBarrierEntry *barrier, FlatTaskId task_id);
static void runtime_barrier_release_task_refs_locked(FlatRuntime *runtime, FlatTaskId task_id);
static void runtime_release_task_sync_refs(FlatRuntime *runtime, FlatTaskId task_id);
static int runtime_register_task_resource_refs(FlatRuntime *runtime, FlatTaskId task_id, const FlatValue *args, size_t arg_count);
static int runtime_register_task_mutex_refs(FlatRuntime *runtime, FlatTaskId task_id, const FlatValue *args, size_t arg_count);
static int runtime_mutex_close_internal(FlatRuntime *runtime, FlatTaskId task_id, uint64_t mutex_id);
static int runtime_task_native_sync_mx_create(void *user, uint64_t task_id, uint64_t *out_mutex_id);
static int runtime_task_native_sync_mx_lock(void *user, uint64_t task_id, uint64_t mutex_id);
static int runtime_task_native_sync_mx_unlock(void *user, uint64_t task_id, uint64_t mutex_id);
static int runtime_task_native_sync_mx_close(void *user, uint64_t task_id, uint64_t mutex_id);
static int runtime_task_native_sync_mx_state(void *user, uint64_t task_id, uint64_t mutex_id, int *out_state);
static int runtime_task_native_sync_mx_recover(void *user, uint64_t task_id, uint64_t mutex_id);
static int runtime_task_native_sync_nl_lock(void *user, uint64_t task_id, const char *name);
static int runtime_task_native_sync_nl_try_lock(void *user, uint64_t task_id, const char *name);
static int runtime_task_native_sync_nl_unlock(void *user, uint64_t task_id, const char *name);
static int runtime_atomic_task_valid_locked(FlatRuntime *runtime, uint64_t task_id);
static void runtime_rw_lock_free(FlatRuntimeRWLock *lock);
static int runtime_task_native_sync_rw_create(void *user, uint64_t task_id, uint64_t *out_lock_id);
static int runtime_task_native_sync_rw_read_lock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_try_read_lock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_read_unlock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_write_lock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_try_write_lock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_write_unlock(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_state(void *user, uint64_t task_id, uint64_t lock_id, int *out_state);
static int runtime_task_native_sync_rw_recover(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rw_close(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rl_create(void *user, uint64_t task_id, uint64_t *out_lock_id);
static int runtime_task_native_sync_rl_lock(void *user, uint64_t task_id, uint64_t lock_id,
                                            const char *name_space, const FlatSyncKey *keys, size_t key_count);
static int runtime_task_native_sync_rl_try_lock(void *user, uint64_t task_id, uint64_t lock_id,
                                                const char *name_space, const FlatSyncKey *keys, size_t key_count);
static int runtime_task_native_sync_rl_unlock(void *user, uint64_t task_id, uint64_t lock_id,
                                              const char *name_space, const FlatSyncKey *keys, size_t key_count);
static int runtime_task_native_sync_rl_close(void *user, uint64_t task_id, uint64_t lock_id);
static int runtime_task_native_sync_rl_is_locked(void *user, uint64_t task_id, uint64_t lock_id,
                                                  const char *name_space, const FlatSyncKey *key,
                                                  int *out_locked);
static int runtime_task_native_sync_rl_has_lock(void *user, uint64_t task_id, uint64_t lock_id,
                                                 const char *name_space, const FlatSyncKey *key,
                                                 int *out_locked);
static int runtime_task_native_sync_wg_create(void *user, uint64_t task_id, uint64_t *out_id);
static int runtime_task_native_sync_wg_add(void *user, uint64_t task_id, uint64_t wait_group_id,
                                            const uint64_t *task_ids, size_t task_count);
static int runtime_task_native_sync_wg_close(void *user, uint64_t task_id, uint64_t wait_group_id);
static int runtime_task_native_sync_wg_wait(void *user, uint64_t task_id, uint64_t wait_group_id,
                                             FlatSyncWaitGroupResult *out_result);
static int runtime_task_native_sync_br_create(void *user, uint64_t task_id,
                                              const uint64_t *participant_ids,
                                              size_t participant_count,
                                              uint64_t *out_barrier_id);
static int runtime_task_native_sync_br_wait(void *user, uint64_t task_id, uint64_t barrier_id);
static int runtime_task_native_sync_br_gen(void *user, uint64_t task_id, uint64_t barrier_id, uint64_t *out_generation);
static int runtime_task_native_sync_br_state(void *user, uint64_t task_id, uint64_t barrier_id, int *out_state);
static int runtime_task_native_sync_br_close(void *user, uint64_t task_id, uint64_t barrier_id);
static void runtime_barrier_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static int runtime_task_native_sync_oc_create(void *user, uint64_t task_id, uint64_t *out_id);
static int runtime_task_native_sync_oc_enter(void *user, uint64_t task_id, uint64_t once_id);
static int runtime_task_native_sync_oc_complete(void *user, uint64_t task_id, uint64_t once_id);
static int runtime_task_native_sync_oc_close(void *user, uint64_t task_id, uint64_t once_id);
static int runtime_task_native_sync_at_create(void *user, uint64_t task_id, int64_t initial, uint64_t *out_id);
static int runtime_task_native_sync_at_load(void *user, uint64_t task_id, uint64_t id, int64_t *out_value);
static int runtime_task_native_sync_at_store(void *user, uint64_t task_id, uint64_t id, int64_t value);
static int runtime_task_native_sync_at_add(void *user, uint64_t task_id, uint64_t id, int64_t delta, int64_t *out_value);
static int runtime_task_native_sync_at_swap(void *user, uint64_t task_id, uint64_t id, int64_t value, int64_t *out_previous);
static int runtime_task_native_sync_at_swap_if(void *user, uint64_t task_id, uint64_t id, int64_t expected, int64_t desired, int *out_exchanged);
static int runtime_task_native_sync_at_close(void *user, uint64_t task_id, uint64_t id);
static void runtime_waitgroup_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static void runtime_once_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static void runtime_once_remove_waiter_locked(FlatRuntime *runtime, FlatTaskRecord *task);
static void runtime_waitgroup_remove_waiter_locked(FlatRuntime *runtime, FlatTaskRecord *task);

/* Caller holds scheduler_mutex. CREATED records are deliberately ignored by
 * DRAIN, but are included by CANCEL because CANCEL requests their cleanup. */
static void runtime_refresh_lifecycle_locked(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    int runnable = 0, waiting = 0, owned = 0, pending_cancel = 0;
    if (!runtime || runtime->lifecycle == FLAT_RUNTIME_RUNNING ||
        runtime->lifecycle == FLAT_RUNTIME_STOPPED || runtime->schedule_active) return;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->dispatch.worker_owned || task->cleanup_owned) owned = 1;
        if (runtime_task_is_terminal(task)) continue;
        if (runtime->lifecycle == FLAT_RUNTIME_CANCELLING) {
            pending_cancel = 1;
            continue;
        }
        if (task->state == FLAT_TASK_RUNNABLE || task->state == FLAT_TASK_RUNNING) runnable = 1;
        else if (task->state == FLAT_TASK_WAITING) waiting = 1;
        /* CREATED tasks are not part of the accepted DRAIN workload. */
    }
    if (owned || runnable || pending_cancel) return;
    /* External activity owns resources and may still enter runtime-facing
     * completion paths. Neither graceful nor forced shutdown may publish
     * STOPPED (or permit destroy) until every lease owner has quiesced. */
    if (runtime->activity_lease_count != 0) return;
    if (runtime->shutdown_coordinator &&
        !flat_shutdown_coordinator_complete(runtime->shutdown_coordinator)) return;
    if (runtime->lifecycle == FLAT_RUNTIME_DRAINING && waiting) return;
    if (runtime->lifecycle != FLAT_RUNTIME_STOPPED) {
        runtime->lifecycle = FLAT_RUNTIME_STOPPED;
        /* Wake idle workers so they can observe STOPPED and exit. */
        (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    }
}

static int runtime_has_waiters(const FlatRuntime *runtime, FlatTaskId id) {
    const FlatTaskRecord *task;
    for (task = runtime ? runtime->tasks : NULL; task; task = task->next) {
        if (task->state == FLAT_TASK_WAITING && task->waiting_on == id) return 1;
    }
    return 0;
}

/* Caller holds scheduler_mutex. */
static void runtime_wake_waiters_locked(FlatRuntime *runtime, FlatTaskId target_id) {
    FlatTaskRecord *task;
    for (task = runtime->tasks; task; task = task->next) {
        if (!task->cleanup_owned && task->state == FLAT_TASK_WAITING &&
            task->waiting_mutex_id == 0 && task->waiting_named_lock == NULL &&
            task->waiting_rw_lock == NULL && task->waiting_resource_lock == NULL &&
            task->waiting_wait_group == NULL && task->waiting_on == target_id) {
            task->waiting_on = 0;
            task->waiting_channel_id = 0;
            task->waiting_mq_queue_id = 0; task->waiting_mq_order = 0; task->waiting_mq_send = 0; task->mq_receive_deadline_ms = 0; task->mq_receive_timed_out = 0;
            task->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
        }
    }
}

/* Caller holds scheduler_mutex. Timers are ordinary WAITING task records;
 * the scheduler changes them back to RUNNABLE when their monotonic deadline
 * expires. A dispatch-owned task is left untouched until its VM turn returns. */
static void runtime_wake_sleepers_locked(FlatRuntime *runtime, uint64_t now_ms) {
    FlatTaskRecord *task;
    if (!runtime || now_ms == 0) return;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->timer_waiting && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned && !task->dispatch.worker_owned &&
            task->wake_at_ms <= now_ms) {
            task->timer_waiting = 0;
            task->wake_at_ms = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
        }
        if (task->mq_receive_deadline_ms && !task->mq_receive_timed_out &&
            task->state == FLAT_TASK_WAITING && !task->cleanup_owned &&
            !task->dispatch.worker_owned && task->mq_receive_deadline_ms <= now_ms) {
            /* Timeout wins under scheduler_mutex: unlink the MQ waiter before
             * publishing RUNNABLE, so a later send cannot wake this receive. */
            task->waiting_mq_queue_id = 0;
            task->waiting_mq_order = 0;
            task->waiting_mq_send = 0;
            task->mq_receive_deadline_ms = 0;
            task->mq_receive_timed_out = 1;
            task->waiting_on = 0;
            task->waiting_channel_id = 0;
            task->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
        }
    }
}

/* Caller holds scheduler_mutex. Returns UINT64_MAX when no timer is pending. */
static uint64_t runtime_next_sleep_delay_locked(const FlatRuntime *runtime,
                                                uint64_t now_ms) {
    const FlatTaskRecord *task;
    uint64_t nearest = UINT64_MAX;
    if (!runtime) return nearest;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->timer_waiting && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned) {
            uint64_t remaining = task->wake_at_ms > now_ms ? task->wake_at_ms - now_ms : 0;
            if (remaining < nearest) nearest = remaining;
        }
        if (task->mq_receive_deadline_ms && !task->mq_receive_timed_out &&
            !task->cleanup_owned && task->state == FLAT_TASK_WAITING) {
            uint64_t remaining = task->mq_receive_deadline_ms > now_ms ?
                                 task->mq_receive_deadline_ms - now_ms : 0;
            if (remaining < nearest) nearest = remaining;
        }
    }
    {
        const FlatRuntimeEventSubscription *sub;
        for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
            FlatRuntimeMqEntry *entry;
            uint64_t remaining;
            if (!sub->handler_bc || strcmp(sub->source_kind, "mq") != 0 ||
                strcmp(sub->event_name, "message") != 0 || sub->dispatching ||
                sub->handler_dispatching || sub->active_handlers >= sub->max_active)
                continue;
            entry = runtime_mq_find_locked((FlatRuntime *)runtime, sub->source_id);
            if (!entry) continue;
            remaining = flat_mq_next_retry_delay(entry->queue, now_ms);
            if (remaining < nearest) nearest = remaining;
        }
    }
    return nearest;
}

/* MQ blocking operations use the same native retry/yield contract as Channel
 * contention. Waiter ordering is recorded on task records and protected by
 * scheduler_mutex; no native worker thread is blocked. */
static int runtime_task_wait_mq(FlatRuntime *runtime, FlatTaskId task_id,
                                FlatMqId queue_id, int direction) {
    FlatTaskRecord *task;
    FlatRuntimeMqEntry *entry;
    FlatMqState state;
    int should_wait = 0;
    if (!runtime || !task_id || !queue_id || (direction != 1 && direction != 2)) return -1;
    runtime_lock(runtime);
    if (runtime_task_owns_channel_transaction(runtime, task_id)) {
        runtime_unlock(runtime);
        return -10; /* mq.wait.channel-transaction */
    }
    task = runtime_find_task(runtime, task_id);
    entry = runtime_mq_find_locked(runtime, queue_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING || !entry ||
        flat_mq_state(entry->queue, &state) != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    if ((direction == 1 && (state.send_locked || state.available > 0)) ||
        (direction == 2 && state.ready > 0)) {
        runtime_unlock(runtime);
        return 0; /* Condition changed between operation and waiter registration. */
    }
    if (!task->waiting_mq_queue_id &&
        runtime_wait_mq_would_cycle_locked(runtime, task_id, queue_id, direction)) {
        runtime_unlock(runtime);
        return -11; /* mq.deadlock */
    }
    if (task->waiting_mq_queue_id &&
        (task->waiting_mq_queue_id != queue_id || task->waiting_mq_send != direction)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (!task->waiting_mq_queue_id) {
        if (runtime->next_mq_wait_order == UINT64_MAX) {
            runtime_unlock(runtime);
            return -1;
        }
        task->waiting_mq_queue_id = queue_id;
        task->waiting_mq_send = direction;
        task->waiting_mq_order = ++runtime->next_mq_wait_order;
    }
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    should_wait = 1;
    runtime_unlock(runtime);
    return should_wait;
}

/* Timed MQ receive shares the same FIFO waiter list as mq.receive(). The
 * deadline is retained across spurious wakes and is arbitrated under the same
 * scheduler mutex as message arrival. */
static int runtime_task_wait_mq_until(FlatRuntime *runtime, FlatTaskId task_id,
                                      FlatMqId queue_id, uint64_t timeout_ms) {
    FlatTaskRecord *task;
    FlatRuntimeMqEntry *entry;
    FlatMqState state;
    uint64_t now = runtime_monotonic_ms();
    if (!runtime || !task_id || !queue_id || now == 0 || timeout_ms > UINT64_MAX - now)
        return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    entry = runtime_mq_find_locked(runtime, queue_id);
    if (!task || task->cleanup_owned ||
        task->state != FLAT_TASK_RUNNING || !entry ||
        runtime_task_owns_channel_transaction(runtime, task_id) ||
        flat_mq_state(entry->queue, &state) != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    if (task->mq_receive_timed_out) {
        task->mq_receive_timed_out = 0;
        runtime_unlock(runtime);
        return 2;
    }
    if (!task->mq_receive_deadline_ms) task->mq_receive_deadline_ms = now + timeout_ms;
    if (task->mq_receive_deadline_ms <= now) {
        task->mq_receive_deadline_ms = 0;
        task->mq_receive_timed_out = 1;
        runtime_unlock(runtime);
        return 2;
    }
    if (state.ready > 0) {
        runtime_unlock(runtime);
        return 0; /* Message arrived between receive and waiter registration. */
    }
    if (!task->waiting_mq_queue_id &&
        runtime_wait_mq_would_cycle_locked(runtime, task_id, queue_id, 2)) {
        task->mq_receive_deadline_ms = 0;
        runtime_unlock(runtime);
        return -11;
    }
    if (task->waiting_mq_queue_id &&
        (task->waiting_mq_queue_id != queue_id || task->waiting_mq_send != 2)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (!task->waiting_mq_queue_id) {
        if (runtime->next_mq_wait_order == UINT64_MAX) {
            task->mq_receive_deadline_ms = 0;
            runtime_unlock(runtime);
            return -1;
        }
        task->waiting_mq_queue_id = queue_id;
        task->waiting_mq_send = 2;
        task->waiting_mq_order = ++runtime->next_mq_wait_order;
    }
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

/* Caller holds scheduler_mutex. Wake the oldest eligible waiter. A send-lock
 * transition wakes all senders so their retry observes mq.send-locked. */
static void runtime_wake_mq_waiters_locked(FlatRuntime *runtime, FlatMqId queue_id,
                                           int direction, int wake_all) {
    FlatRuntimeMqEntry *entry;
    FlatMqState state;
    FlatTaskRecord *task, *best;
    if (!runtime || !queue_id || !direction) return;
    entry = runtime_mq_find_locked(runtime, queue_id);
    if (!entry || flat_mq_state(entry->queue, &state) != 0) return;
    for (;;) {
        best = NULL;
        for (task = runtime->tasks; task; task = task->next) {
            if (task->cleanup_owned || task->state != FLAT_TASK_WAITING ||
                task->waiting_mq_queue_id != queue_id || task->waiting_mq_send != direction)
                continue;
            if (!best || task->waiting_mq_order < best->waiting_mq_order) best = task;
        }
        if (!best) break;
        if (direction == 2 && best->mq_receive_deadline_ms &&
            runtime_monotonic_ms() >= best->mq_receive_deadline_ms) {
            best->waiting_mq_queue_id = 0;
            best->waiting_mq_order = 0;
            best->waiting_mq_send = 0;
            best->mq_receive_deadline_ms = 0;
            best->mq_receive_timed_out = 1;
            best->waiting_on = 0;
            best->waiting_channel_id = 0;
            best->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(best, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, best);
            continue;
        }
        if (direction == 1 && !state.send_locked && state.available == 0) break;
        if (direction == 2 && state.ready == 0) break;
        best->waiting_mq_queue_id = 0;
        best->waiting_mq_order = 0;
        best->waiting_mq_send = 0;
        best->mq_receive_timed_out = 0;
        best->waiting_on = 0;
        best->waiting_channel_id = 0;
        best->waiting_mutex_id = 0;
        RUNTIME_TASK_SET_STATE(best, FLAT_TASK_RUNNABLE);
        (void)runtime_dispatch_wake_locked(runtime, best);
        if (!wake_all) break;
        if (direction == 1) {
            if (state.send_locked) {
                if (!wake_all) break;
            } else if (state.available) state.available--;
            else break;
        } else {
            if (state.ready) state.ready--;
            else break;
        }
    }
}

static void runtime_wake_mq_waiters(FlatRuntime *runtime, FlatMqId queue_id,
                                    int direction, int wake_all) {
    if (!runtime || !queue_id) return;
    runtime_lock(runtime);
    runtime_wake_mq_waiters_locked(runtime, queue_id, direction, wake_all);
    runtime_unlock(runtime);
}

/* Caller holds scheduler_mutex. */
static void runtime_wake_channel_waiters_locked(FlatRuntime *runtime, FlatChannelId channel_id) {
    FlatTaskRecord *task;
    if (!runtime || channel_id == 0) return;
    for (task = runtime->tasks; task; task = task->next) {
        if (!task->cleanup_owned && task->state == FLAT_TASK_WAITING &&
            task->waiting_channel_id == channel_id) {
            task->waiting_on = 0;
            task->waiting_channel_id = 0;
            task->waiting_mq_queue_id = 0; task->waiting_mq_order = 0; task->waiting_mq_send = 0; task->mq_receive_deadline_ms = 0; task->mq_receive_timed_out = 0;
            task->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
        }
    }
}

static void runtime_wake_channel_waiters(FlatRuntime *runtime, FlatChannelId channel_id) {
    if (!runtime || channel_id == 0) return;
    runtime_lock(runtime);
    runtime_wake_channel_waiters_locked(runtime, channel_id);
    runtime_unlock(runtime);
}

/* Add the scheduler's current dependencies to a typed wait graph. Caller holds
 * scheduler_mutex. MQ uses two resource vertices per queue: capacity and READY
 * message availability. A capacity vertex points to tasks owning IN_FLIGHT
 * deliveries; a message vertex points to blocked senders only when the queue is
 * both full and has no READY message. That latter condition is what prevents a
 * normal empty-queue producer/consumer rendezvous from becoming a false cycle. */
static int runtime_wait_graph_add_dependencies_locked(const FlatRuntime *runtime,
                                                       FlatWaitGraph *graph) {
    const FlatTaskRecord *task;
    FlatRuntimeBarrierEntry *barrier;
    FlatRuntimeMqEntry *mq;
    int has_mq_waiters = 0;
    if (!runtime || !graph) return -1;

    for (task = runtime->tasks; task; task = task->next) {
        if (task->state == FLAT_TASK_WAITING && task->waiting_mq_queue_id) {
            has_mq_waiters = 1;
            break;
        }
    }
    for (task = runtime->tasks; task; task = task->next) {
        if (flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_TASK, task->id) != 0)
            return -1;
    }
    for (task = runtime->tasks; task; task = task->next) {
        size_t edge_index;
        if (task->state != FLAT_TASK_WAITING) continue;
        for (edge_index = 0; edge_index <= task->waiting_resource_blocker_count; ++edge_index) {
            FlatTaskId edge = edge_index == 0 ? task->waiting_on :
                              task->waiting_resource_blockers[edge_index - 1];
            if (edge && flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, task->id,
                                                  FLAT_WAIT_VERTEX_TASK, edge) != 0)
                return -1;
        }
    }

    for (barrier = runtime->barriers; barrier; barrier = barrier->next) {
        size_t i, n;
        uint64_t vertex;
        if (flat_runtime_barrier_state(barrier->state) != FLAT_RUNTIME_BARRIER_ACTIVE) continue;
        vertex = flat_runtime_barrier_generation_vertex(barrier->state);
        if (flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_BARRIER_GENERATION,
                                       vertex) != 0) return -1;
        n = flat_runtime_barrier_participant_count(barrier->state);
        for (i = 0; i < n; ++i) {
            uint64_t participant = flat_runtime_barrier_participant_id(barrier->state, i);
            int arrived = flat_runtime_barrier_participant_arrived(barrier->state, participant);
            if (arrived) {
                if (flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, participant,
                        FLAT_WAIT_VERTEX_BARRIER_GENERATION, vertex) != 0) return -1;
            } else if (flat_wait_graph_add_edge(graph,
                        FLAT_WAIT_VERTEX_BARRIER_GENERATION, vertex,
                        FLAT_WAIT_VERTEX_TASK, participant) != 0) return -1;
        }
    }

    /* With no parked MQ task there is no path into or out of an MQ resource;
     * avoid scanning every queue and delivery owner for unrelated sync waits. */
    if (!has_mq_waiters) return 0;
    for (mq = runtime->mq_queues; mq; mq = mq->next) {
        FlatMqState state;
        if (flat_mq_state(mq->queue, &state) != 0) return -1;
        if (flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_MQ_CAPACITY, mq->id) != 0 ||
            flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_MQ_MESSAGES, mq->id) != 0)
            return -1;

        for (task = runtime->tasks; task; task = task->next) {
            if (task->state == FLAT_TASK_WAITING && task->waiting_mq_queue_id == mq->id) {
                FlatWaitVertexKind target_kind = task->waiting_mq_send == 1 ?
                    FLAT_WAIT_VERTEX_MQ_CAPACITY : FLAT_WAIT_VERTEX_MQ_MESSAGES;
                if (flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, task->id,
                                             target_kind, mq->id) != 0) return -1;
                /* A sender waiting on a completely full queue can produce the
                 * next READY message only after some in-flight owner releases
                 * capacity. Do not add this edge for an ordinary empty queue. */
                if (task->waiting_mq_send == 1 && state.ready == 0 && state.available == 0 &&
                    flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_MQ_MESSAGES, mq->id,
                                             FLAT_WAIT_VERTEX_TASK, task->id) != 0)
                    return -1;
            }

            if (!runtime_task_is_terminal(task)) {
                uint64_t *message_ids = NULL;
                size_t message_count = 0;
                int rc = flat_mq_inflight_ids(mq->queue, task->id,
                                              &message_ids, &message_count);
                free(message_ids);
                if (rc != 0) return -1;
                if (message_count && flat_wait_graph_add_edge(graph,
                        FLAT_WAIT_VERTEX_MQ_CAPACITY, mq->id,
                        FLAT_WAIT_VERTEX_TASK, task->id) != 0) return -1;
            }
        }
    }
    return 0;
}

/* Build a typed wait graph from task, Barrier and MQ dependencies. Existing
 * Mutex/Named Lock/Resource Lock/RWLock callers continue to propose task->task
 * edges; MQ callers propose task->typed-queue-resource edges. */
static int runtime_wait_would_cycle(const FlatRuntime *runtime, FlatTaskId waiter_id,
                                    FlatTaskId target_id) {
    FlatWaitGraph *graph;
    int result;
    if (!runtime || waiter_id == 0 || target_id == 0) return 0;
    graph = flat_wait_graph_create();
    if (!graph) return 1; /* Fail closed: never admit a possibly deadlocking wait. */
    if (runtime_wait_graph_add_dependencies_locked(runtime, graph) != 0) {
        flat_wait_graph_destroy(graph);
        return 1;
    }
    result = flat_wait_graph_would_cycle(graph, FLAT_WAIT_VERTEX_TASK, waiter_id,
                                         FLAT_WAIT_VERTEX_TASK, target_id);
    flat_wait_graph_destroy(graph);
    return result < 0 ? 1 : result;
}

static int runtime_wait_mq_would_cycle_locked(const FlatRuntime *runtime, FlatTaskId waiter_id,
                                               FlatMqId queue_id, int direction) {
    FlatWaitGraph *graph;
    FlatWaitVertexKind target_kind;
    int result;
    if (!runtime || !waiter_id || !queue_id || (direction != 1 && direction != 2)) return 1;
    target_kind = direction == 1 ? FLAT_WAIT_VERTEX_MQ_CAPACITY : FLAT_WAIT_VERTEX_MQ_MESSAGES;
    graph = flat_wait_graph_create();
    if (!graph) return 1;
    if (runtime_wait_graph_add_dependencies_locked(runtime, graph) != 0 ||
        flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_MQ_CAPACITY, queue_id) != 0 ||
        flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_MQ_MESSAGES, queue_id) != 0) {
        flat_wait_graph_destroy(graph);
        return 1;
    }
    /* A newly blocked sender is also a potential producer for a receiver
     * waiting on this queue, once capacity becomes available. Publish that
     * resource-to-task edge before probing the proposed task-to-capacity edge. */
    if (direction == 1) {
        FlatRuntimeMqEntry *entry = runtime_mq_find_locked((FlatRuntime *)runtime, queue_id);
        FlatMqState state;
        if (!entry || flat_mq_state(entry->queue, &state) != 0) {
            flat_wait_graph_destroy(graph);
            return 1;
        }
        if (state.ready == 0 && state.available == 0 &&
            flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_MQ_MESSAGES, queue_id,
                                     FLAT_WAIT_VERTEX_TASK, waiter_id) != 0) {
            flat_wait_graph_destroy(graph);
            return 1;
        }
    }
    result = flat_wait_graph_would_cycle(graph, FLAT_WAIT_VERTEX_TASK, waiter_id,
                                         target_kind, queue_id);
    flat_wait_graph_destroy(graph);
    return result < 0 ? 1 : result;
}

static void runtime_log_channel(FlatTaskId task_id, FlatChannelId channel_id,
                                const char *event, const char *name,
                                const char *value_type, const char *action,
                                const char *reason) {
    FlatRuntimeLogEvent log_event;
    if (!flat_runtime_log_enabled(FLAT_RUNTIME_LOG_CHANNELS)) return;
    memset(&log_event, 0, sizeof log_event);
    log_event.category = FLAT_RUNTIME_LOG_CHANNELS;
    log_event.task_id = task_id && task_id <= INT64_MAX ? (int64_t)task_id : -1;
    log_event.channel_id = channel_id && channel_id <= INT64_MAX ? (int64_t)channel_id : -1;
    log_event.event = event;
    log_event.name = name;
    log_event.value_type = value_type;
    log_event.action = action;
    log_event.reason = reason;
    flat_runtime_log_emit(&log_event);
}

static const char *runtime_value_type_name(const FlatValue *value) {
    if (!value) return "unknown";
    switch (value->tag) {
        case VAL_BOOL: return "bool";
        case VAL_NUMBER: return "number";
        case VAL_STR_INLINE:
        case VAL_STR_REF: return "string";
        case VAL_LIST: return "list";
        case VAL_OBJECT: return "object";
        case VAL_FILE: return "file";
        case VAL_NULL: return "null";
        default: return "empty";
    }
}

/* A task holding an explicit Channel transaction keeps cooperative priority until
 * it commits or reverts. This makes a multi-instruction transaction atomic with
 * respect to other scheduler tasks, even when the VM quantum is very small. */
static int runtime_task_owns_channel_transaction(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatChannel *channel;
    if (!runtime || task_id == 0) return 0;
    for (channel = runtime->channels; channel; channel = channel->next) {
        int owns;
        flat_channel_lock(channel);
        owns = channel->transaction_locked && channel->transaction_owner == task_id;
        flat_channel_unlock(channel);
        if (owns) return 1;
    }
    return 0;
}

/* Caller holds scheduler_mutex. */
static void runtime_abort_task_channel_transactions_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatChannel *channel;
    if (!runtime || task_id == 0) return;
    for (channel = runtime->channels; channel; channel = channel->next) {
        int aborted = 0;
        FlatChannelId channel_id = channel->id;
        flat_channel_lock(channel);
        if (channel->transaction_locked && channel->transaction_owner == task_id)
            aborted = flat_channel_tx_abort(channel, task_id) == 0;
        flat_channel_unlock(channel);
        if (aborted) runtime_wake_channel_waiters_locked(runtime, channel_id);
    }
}

static FlatTaskRecord *runtime_find_task(const FlatRuntime *runtime, FlatTaskId id) {
    FlatTaskRecord *task;
    if (!runtime || id == 0) return NULL;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->id == id) return task;
    }
    return NULL;
}

static FlatChannel *runtime_find_channel(const FlatRuntime *runtime, FlatChannelId id) {
    FlatChannel *channel;
    if (!runtime || id == 0) return NULL;
    for (channel = runtime->channels; channel; channel = channel->next) {
        if (channel->id == id) return channel;
    }
    return NULL;
}


static void runtime_event_node_destroy(FlatRuntimeEventNode *node) {
    if (!node) return;
    if (node->coll && node->pool) flat_value_release(node->coll, node->pool, &node->value);
    if (node->coll) flat_coll_destroy(node->coll);
    if (node->pool) flat_pool_destroy(node->pool);
    free(node);
}

static void runtime_event_discard_queue_locked(FlatRuntimeEventSubscription *sub) {
    FlatRuntimeEventNode *node;
    if (!sub) return;
    node = sub->head;
    sub->head = sub->tail = NULL;
    sub->queued = 0;
    while (node) {
        FlatRuntimeEventNode *next = node->next;
        runtime_event_node_destroy(node);
        node = next;
    }
}

/* Caller holds scheduler_mutex. A sequence is settled when it is no longer
 * queued, being transferred to a handler task, or owned by a non-terminal task.
 * Scanning the retained task records avoids allocating completion records and
 * correctly handles parallel handlers that finish out of order. */
static void runtime_event_advance_settled_locked(FlatRuntime *runtime,
                                                  FlatRuntimeEventSubscription *sub) {
    if (!runtime || !sub) return;
    while (sub->settled_through < sub->accepted_sequence) {
        uint64_t next_sequence = sub->settled_through + 1;
        FlatRuntimeEventNode *node;
        FlatTaskRecord *task;
        int outstanding = 0;
        if (sub->dispatching && sub->dispatching_sequence == next_sequence)
            outstanding = 1;
        for (node = sub->head; !outstanding && node; node = node->next)
            if (node->sequence == next_sequence) outstanding = 1;
        for (task = runtime->tasks; !outstanding && task; task = task->next) {
            if (task->event_subscription_id == sub->id &&
                task->event_delivery_sequence == next_sequence &&
                !runtime_task_is_terminal(task)) outstanding = 1;
        }
        if (outstanding) break;
        sub->settled_through = next_sequence;
    }
}

/* Caller holds scheduler_mutex. Wake event waiters without discarding their
 * wait descriptor; the native instruction retries and re-evaluates its exact
 * predicate under this same lock. */
static void runtime_event_wake_waiters_locked(FlatRuntime *runtime,
                                               FlatRuntimeEventSubscription *sub) {
    FlatTaskRecord *task;
    if (!runtime || !sub) return;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->state != FLAT_TASK_WAITING || task->cleanup_owned ||
            task->waiting_event_subscription_id != sub->id) continue;
        task->timer_waiting = 0;
        task->wake_at_ms = 0;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        (void)runtime_dispatch_wake_locked(runtime, task);
    }
}

static void runtime_event_wait_clear_locked(FlatRuntimeEventSubscription *sub,
                                             FlatTaskRecord *task) {
    if (!task) return;
    if (sub && task->waiting_event_subscription_id == sub->id && sub->waiter_count)
        sub->waiter_count--;
    task->waiting_event_subscription_id = 0;
    task->waiting_event_kind = 0;
    task->waiting_event_target = 0;
    task->waiting_event_watermark = 0;
    task->waiting_event_idle_ms = 0;
    task->waiting_event_deadline_ms = 0;
    task->timer_waiting = 0;
    task->wake_at_ms = 0;
}

/* DBLM resize waiters are keyed by the process-wide environment source and
 * resize generation. The descriptor remains attached while RUNNABLE so the
 * retried native instruction can distinguish a signal from a fresh wait. */
static void runtime_dblm_wait_clear_locked(FlatTaskRecord *task) {
    if (!task) return;
    task->waiting_dblm_source_id = 0;
    task->waiting_dblm_resize_id = 0;
    task->waiting_dblm_deadline_ms = 0;
    task->waiting_dblm_signalled = 0;
    memset(&task->waiting_dblm_snapshot, 0, sizeof task->waiting_dblm_snapshot);
    task->timer_waiting = 0;
    task->wake_at_ms = 0;
}

/* Retain recent terminal snapshots so a waiter that read an active generation
 * just before completion can still register after a subsequent resize starts. */
static int runtime_dblm_completion_find_locked(const FlatRuntime *runtime,
                                                uint64_t source_id,
                                                uint64_t resize_id,
                                                FlatTaskDblmResizeSnapshot *out) {
    size_t i;
    if (!runtime || !source_id || !resize_id || !out) return 0;
    for (i = 0; i < FLAT_RUNTIME_DBLM_COMPLETION_HISTORY; ++i) {
        const FlatRuntimeDblmCompletion *item = &runtime->dblm_completions[i];
        if (item->source_id == source_id && item->snapshot.resize_id == resize_id) {
            *out = item->snapshot;
            return 1;
        }
    }
    return 0;
}

static void runtime_dblm_wake_waiters_locked(FlatRuntime *runtime,
                                              uint64_t source_id,
                                              const FlatTaskDblmResizeSnapshot *terminal) {
    FlatTaskRecord *task;
    uint64_t now = runtime_monotonic_ms();
    size_t slot;
    if (!runtime || !source_id || !terminal || !terminal->resize_id) return;
    slot = runtime->dblm_completion_next++ % FLAT_RUNTIME_DBLM_COMPLETION_HISTORY;
    runtime->dblm_completions[slot].source_id = source_id;
    runtime->dblm_completions[slot].snapshot = *terminal;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->cleanup_owned || task->waiting_dblm_source_id != source_id ||
            task->waiting_dblm_resize_id != terminal->resize_id) continue;
        if (!task->waiting_dblm_deadline_ms || now < task->waiting_dblm_deadline_ms) {
            task->waiting_dblm_snapshot = *terminal;
            task->waiting_dblm_signalled = 1;
        }
        if (task->state != FLAT_TASK_WAITING) continue;
        task->timer_waiting = 0;
        task->wake_at_ms = 0;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        (void)runtime_dispatch_wake_locked(runtime, task);
    }
}

static void runtime_event_forget_open_locked(FlatRuntime *runtime, uint64_t source_id);

/* WebSocket connections are created before FlatL can subscribe with
 * task.spawnFor. Retain the one-shot open notification so a subscription
 * registered immediately after wsConnect receives it exactly once. */
static int runtime_event_queue_open_replay_locked(FlatRuntime *runtime,
                                                   FlatRuntimeEventSubscription *sub) {
    FlatRuntimeOpenSocketEvent *open_event;
    FlatRuntimeEventNode *node;
    if (!runtime || !sub || strcmp(sub->source_kind, "socket") != 0 ||
        strcmp(sub->event_name, "open") != 0) return 0;
    for (open_event = runtime->open_socket_events; open_event; open_event = open_event->next)
        if (open_event->source_id == sub->source_id) break;
    if (!open_event) return 0;
    node = (FlatRuntimeEventNode *)calloc(1, sizeof *node);
    if (!node) return -1;
    node->coll = flat_coll_create();
    node->pool = flat_pool_create();
    if (!node->coll || !node->pool || flat_value_set_null(&node->value) != 0) {
        runtime_event_node_destroy(node);
        return -1;
    }
    if (sub->accepted_sequence == UINT64_MAX) {
        runtime_event_node_destroy(node);
        return -1;
    }
    node->sequence = ++sub->accepted_sequence;
    sub->head = sub->tail = node;
    sub->queued = 1;
    sub->last_activity_ms = runtime_monotonic_ms();
    runtime_event_forget_open_locked(runtime, sub->source_id);
    return 0;
}

static int runtime_event_remember_open_locked(FlatRuntime *runtime, uint64_t source_id) {
    FlatRuntimeOpenSocketEvent *entry;
    for (entry = runtime->open_socket_events; entry; entry = entry->next)
        if (entry->source_id == source_id) return 0;
    entry = (FlatRuntimeOpenSocketEvent *)calloc(1, sizeof *entry);
    if (!entry) return -1;
    entry->source_id = source_id;
    entry->next = runtime->open_socket_events;
    runtime->open_socket_events = entry;
    return 0;
}

static void runtime_event_forget_open_locked(FlatRuntime *runtime, uint64_t source_id) {
    FlatRuntimeOpenSocketEvent **link, *entry;
    for (link = &runtime->open_socket_events; *link; link = &(*link)->next) {
        if ((*link)->source_id != source_id) continue;
        entry = *link;
        *link = entry->next;
        free(entry);
        return;
    }
}

#define FLAT_RUNTIME_SOCKET_PRE_SUBSCRIBE_CAPACITY 256
#define FLAT_RUNTIME_SOCKET_PRE_SUBSCRIBE_TOTAL_CAPACITY 4096

static FlatRuntimePendingSocketEvents *runtime_find_pending_socket_events_locked(
        FlatRuntime *runtime, uint64_t source_id, const char *event_name) {
    FlatRuntimePendingSocketEvents *entry;
    if (!runtime || !event_name) return NULL;
    for (entry = runtime->pending_socket_events; entry; entry = entry->next)
        if (entry->source_id == source_id &&
            strcmp(entry->event_name, event_name) == 0) return entry;
    return NULL;
}

static int runtime_event_queue_pending_socket_replay_locked(FlatRuntime *runtime,
                                                       FlatRuntimeEventSubscription *sub) {
    FlatRuntimePendingSocketEvents **link, *entry;
    FlatRuntimeEventNode *node;
    size_t keep, skip = 0, i;
    if (!runtime || !sub || strcmp(sub->source_kind, "socket") != 0 ||
        (strcmp(sub->event_name, "receive") != 0 &&
         strcmp(sub->event_name, "connection") != 0 &&
         strcmp(sub->event_name, "error") != 0 &&
         strcmp(sub->event_name, "close") != 0)) return 0;
    for (link = &runtime->pending_socket_events; *link; link = &(*link)->next)
        if ((*link)->source_id == sub->source_id &&
            strcmp((*link)->event_name, sub->event_name) == 0) break;
    if (!*link) return 0;
    entry = *link;
    if (entry->count > sub->queue_capacity) {
        if (sub->overflow_policy == FLAT_EVENT_OVERFLOW_WAIT ||
            sub->overflow_policy == FLAT_EVENT_OVERFLOW_ERROR) return -1;
        if (sub->overflow_policy == FLAT_EVENT_OVERFLOW_DROP_OLDEST)
            skip = entry->count - sub->queue_capacity;
        keep = sub->queue_capacity;
    } else {
        keep = entry->count;
    }
    node = entry->head;
    for (i = 0; i < skip && node; ++i) {
        FlatRuntimeEventNode *next = node->next;
        runtime_event_node_destroy(node);
        node = next;
    }
    if (sub->overflow_policy == FLAT_EVENT_OVERFLOW_DROP_NEWEST &&
        entry->count > sub->queue_capacity) {
        FlatRuntimeEventNode *tail = node;
        for (i = 1; i < keep && tail; ++i) tail = tail->next;
        if (tail) {
            FlatRuntimeEventNode *discard = tail->next;
            tail->next = NULL;
            while (discard) {
                FlatRuntimeEventNode *next = discard->next;
                runtime_event_node_destroy(discard);
                discard = next;
            }
            sub->tail = tail;
        }
    } else {
        sub->tail = entry->tail;
    }
    sub->head = node;
    sub->queued = keep;
    for (node = sub->head; node; node = node->next) {
        if (sub->accepted_sequence == UINT64_MAX) return -1;
        node->sequence = ++sub->accepted_sequence;
    }
    if (keep) sub->last_activity_ms = runtime_monotonic_ms();
    if (strcmp(sub->event_name, "close") == 0) sub->source_closed = 1;
    if (runtime->pending_socket_event_count >= entry->count)
        runtime->pending_socket_event_count -= entry->count;
    else
        runtime->pending_socket_event_count = 0;
    *link = entry->next;
    free(entry);
    return 0;
}

static int runtime_event_remember_socket_event_locked(FlatRuntime *runtime, uint64_t source_id,
                                                  const char *event_name,
                                                  const FlatValue *value,
                                                  FlatCollectionPool *source_coll,
                                                  FlatStringPool *source_pool,
                                                  FlatFileTable *source_files) {
    FlatRuntimePendingSocketEvents *entry;
    FlatRuntimeEventNode *node;
    if (!runtime || !event_name || !value || !source_coll || !source_pool ||
        strlen(event_name) >= sizeof entry->event_name) return -1;
    entry = runtime_find_pending_socket_events_locked(runtime, source_id, event_name);
    if ((entry && entry->count >= FLAT_RUNTIME_SOCKET_PRE_SUBSCRIBE_CAPACITY) ||
        runtime->pending_socket_event_count >= FLAT_RUNTIME_SOCKET_PRE_SUBSCRIBE_TOTAL_CAPACITY)
        return -3;
    node = (FlatRuntimeEventNode *)calloc(1, sizeof *node);
    if (!node) return -1;
    node->coll = flat_coll_create();
    node->pool = flat_pool_create();
    if (!node->coll || !node->pool ||
        flat_value_deep_copy_between(value, &node->value, source_coll, source_pool,
                                     source_files, node->coll, node->pool, NULL) != 0) {
        runtime_event_node_destroy(node);
        return -1;
    }
    flat_value_retain(node->coll, node->pool, &node->value);
    if (!entry) {
        entry = (FlatRuntimePendingSocketEvents *)calloc(1, sizeof *entry);
        if (!entry) { runtime_event_node_destroy(node); return -1; }
        entry->source_id = source_id;
        snprintf(entry->event_name, sizeof entry->event_name, "%s", event_name);
        entry->next = runtime->pending_socket_events;
        runtime->pending_socket_events = entry;
    }
    if (entry->tail) entry->tail->next = node;
    else entry->head = node;
    entry->tail = node;
    entry->count++;
    runtime->pending_socket_event_count++;
    return 0;
}

static void runtime_event_subscription_destroy(FlatRuntimeEventSubscription *sub) {
    FlatRuntimeEventNode *node;
    if (!sub) return;
    node = sub->head;
    while (node) {
        FlatRuntimeEventNode *next = node->next;
        runtime_event_node_destroy(node);
        node = next;
    }
    if (sub->bound_args && sub->bound_coll && sub->bound_pool) {
        size_t i;
        for (i = 0; i < sub->bound_arg_count; ++i)
            flat_value_release(sub->bound_coll, sub->bound_pool, &sub->bound_args[i]);
    }
    free(sub->bound_args);
    if (sub->bound_coll) flat_coll_destroy(sub->bound_coll);
    if (sub->bound_pool) flat_pool_destroy(sub->bound_pool);
    if (sub->owns_handler_bytecode) flat_fb_free(&sub->handler_bytecode);
    free(sub);
}

/* A scheduled run owns every event subscription it created. On final teardown
 * (including user cancellation), discard subscriptions only after the
 * scheduler has drained/cancelled their handler tasks. Keeping these entries
 * alive makes flat_runtime_destroy() correctly reject teardown, but there is
 * no caller left that could unsubscribe them once the root VM has stopped. */
static int runtime_event_unsubscribe_all_idle(FlatRuntime *runtime) {
    if (!runtime) return -1;
    for (;;) {
        FlatRuntimeEventSubscription *sub;
        runtime_lock(runtime);
        sub = runtime->event_subscriptions;
        if (!sub) {
            runtime_unlock(runtime);
            return 0;
        }
        if (sub->dispatching || sub->handler_dispatching || sub->active_handlers != 0) {
            runtime_unlock(runtime);
            return -1;
        }
        runtime->event_subscriptions = sub->next;
        if (runtime->event_subscription_count > 0) runtime->event_subscription_count--;
        runtime_unlock(runtime);
        runtime_event_subscription_destroy(sub);
    }
}

static int runtime_event_name_valid(const char *s, size_t max_len) {
    size_t n;
    if (!s || !s[0]) return 0;
    n = strlen(s);
    return n < max_len;
}

int flat_runtime_event_subscribe(FlatRuntime *runtime, uint64_t source_id,
                                 const char *source_kind, const char *event_name,
                                 FlatEventSubscriptionId *out_subscription_id) {
    FlatRuntimeEventSubscription *sub;
    if (!runtime || source_id == 0 || !out_subscription_id ||
        !runtime_event_name_valid(source_kind, sizeof sub->source_kind) ||
        !runtime_event_name_valid(event_name, sizeof sub->event_name)) return -1;
    sub = (FlatRuntimeEventSubscription *)calloc(1, sizeof *sub);
    if (!sub) return -1;
    sub->source_id = source_id;
    sub->last_activity_ms = runtime_monotonic_ms();
    sub->queue_capacity = FLAT_EVENT_DEFAULT_QUEUE_CAPACITY;
    sub->overflow_policy = FLAT_EVENT_OVERFLOW_WAIT;
    snprintf(sub->source_kind, sizeof sub->source_kind, "%s", source_kind);
    snprintf(sub->event_name, sizeof sub->event_name, "%s", event_name);
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->next_event_subscription_id == 0) {
        runtime_unlock(runtime);
        free(sub);
        return -1;
    }
    sub->id = runtime->next_event_subscription_id++;
    sub->next = runtime->event_subscriptions;
    runtime->event_subscriptions = sub;
    if (runtime_event_queue_open_replay_locked(runtime, sub) != 0 ||
        runtime_event_queue_pending_socket_replay_locked(runtime, sub) != 0) {
        runtime->event_subscriptions = sub->next;
        runtime_unlock(runtime);
        runtime_event_subscription_destroy(sub);
        return -1;
    }
    runtime->event_subscription_count++;
    *out_subscription_id = sub->id;
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_event_subscribe_handler_config(FlatRuntime *runtime, uint64_t source_id,
                                                 const char *source_kind, const char *event_name,
                                         const FlatBytecode *bc, const char *handler_label,
                                         const FlatValue *bound_args, size_t bound_arg_count,
                                         FlatCollectionPool *source_coll,
                                         FlatStringPool *source_pool,
                                         FlatFileTable *source_files,
                                         const FlatEventSubscriptionOptions *options,
                                         FlatEventSubscriptionId *out_subscription_id) {
    FlatRuntimeEventSubscription *sub;
    FlatCollectionPool *copy_coll = NULL;
    FlatStringPool *copy_pool = NULL;
    FlatValue *copies = NULL;
    size_t bi, i, expected = 0;
    FlatEventSubscriptionOptions defaults;
    if (!options) {
        defaults.mode = FLAT_EVENT_DISPATCH_PARALLEL;
        defaults.max_active = SIZE_MAX;
        defaults.queue_capacity = FLAT_EVENT_DEFAULT_QUEUE_CAPACITY;
        defaults.overflow = FLAT_EVENT_OVERFLOW_WAIT;
        options = &defaults;
    }
    if (!runtime || source_id == 0 || !bc || !handler_label || handler_label[0] != '#' ||
        !out_subscription_id || (bound_arg_count && (!bound_args || !source_coll || !source_pool)) ||
        bound_arg_count >= FGIR_MAX_PARAMS ||
        (options->mode != FLAT_EVENT_DISPATCH_PARALLEL && options->mode != FLAT_EVENT_DISPATCH_SERIAL) ||
        options->max_active == 0 || options->queue_capacity == 0 ||
        (options->overflow != FLAT_EVENT_OVERFLOW_WAIT &&
         options->overflow != FLAT_EVENT_OVERFLOW_DROP_OLDEST &&
         options->overflow != FLAT_EVENT_OVERFLOW_DROP_NEWEST &&
         options->overflow != FLAT_EVENT_OVERFLOW_ERROR)) return -1;
    for (bi = 0; bi < bc->block_count; ++bi) {
        if (bc->block_labels && strcmp(bc->block_labels[bi], handler_label) == 0) {
            expected = bc->block_params ? bc->block_params[bi].param_count : 0;
            break;
        }
    }
    if (bi >= bc->block_count || expected != bound_arg_count + 1 ||
        strlen(handler_label) >= sizeof sub->handler_label) return -2;
    /* FlatBytecode is a large structure (currently ~1.8 MiB). Subscriptions
     * may be created by pthread-backed runtime workers whose stacks are much
     * smaller than the main thread stack, so never place a FlatBytecode value
     * on this function's stack. The subscription itself is heap allocated. */
    sub = (FlatRuntimeEventSubscription *)calloc(1, sizeof *sub);
    if (!sub) return -1;
    if (!bc->data || bc->size == 0 || flat_fb_duplicate(bc, &sub->handler_bytecode) != 0) {
        free(sub);
        return -1;
    }
    sub->owns_handler_bytecode = 1;
    sub->handler_bc = &sub->handler_bytecode;
    if (bound_arg_count) {
        copy_coll = flat_coll_create();
        copy_pool = flat_pool_create();
        copies = (FlatValue *)calloc(bound_arg_count, sizeof *copies);
        if (!copy_coll || !copy_pool || !copies) goto fail;
        for (i = 0; i < bound_arg_count; ++i) {
            if (flat_value_deep_copy_between(&bound_args[i], &copies[i], source_coll,
                                             source_pool, source_files, copy_coll,
                                             copy_pool, NULL) != 0) goto fail;
        }
    }
    if (!runtime_event_name_valid(source_kind, sizeof sub->source_kind) ||
        !runtime_event_name_valid(event_name, sizeof sub->event_name)) goto fail;
    sub->source_id = source_id;
    sub->last_activity_ms = runtime_monotonic_ms();
    sub->dispatch_mode = options->mode;
    sub->max_active = options->mode == FLAT_EVENT_DISPATCH_SERIAL ? 1 : options->max_active;
    sub->queue_capacity = options->queue_capacity;
    sub->overflow_policy = options->overflow;
    snprintf(sub->source_kind, sizeof sub->source_kind, "%s", source_kind);
    snprintf(sub->event_name, sizeof sub->event_name, "%s", event_name);
    snprintf(sub->handler_label, sizeof sub->handler_label, "%s", handler_label);
    sub->bound_args = copies;
    sub->bound_arg_count = bound_arg_count;
    sub->bound_coll = copy_coll;
    sub->bound_pool = copy_pool;
    copies = NULL; copy_coll = NULL; copy_pool = NULL;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->next_event_subscription_id == 0) {
        runtime_unlock(runtime);
        goto fail_sub;
    }
    /* Topic validation and broker insertion share scheduler_mutex. This makes
     * spawnFor linearizable with closeEvent/closeTopic: either the subscription
     * is visible before close (and is cancelled by it), or it is rejected. */
    if (strcmp(source_kind, FLAT_RUNTIME_TOPIC_KIND) == 0) {
        int topic_status = flat_runtime_topic_validate_subscribe_locked(runtime, source_id,
                                                                        event_name);
        if (topic_status != FLAT_RUNTIME_TOPIC_OK) {
            runtime_unlock(runtime);
            runtime_event_subscription_destroy(sub);
            return FLAT_RUNTIME_TOPIC_BROKER_ERROR(topic_status);
        }
    }
    /* MQ is a queue-backed event source, not a generic publish/copy source.
     * V1 admits exactly one message subscription per queue so delivery
     * ownership remains unambiguous while ACK/NACK is tied to one consumer. */
    if (strcmp(source_kind, "mq") == 0) {
        FlatRuntimeEventSubscription *existing;
        if (strcmp(event_name, "message") != 0 || !runtime_mq_find_locked(runtime, source_id)) {
            runtime_unlock(runtime);
            goto fail_sub;
        }
        for (existing = runtime->event_subscriptions; existing; existing = existing->next) {
            if (existing->source_id == source_id && strcmp(existing->source_kind, "mq") == 0) {
                runtime_unlock(runtime);
                goto fail_sub;
            }
        }
    }
    sub->id = runtime->next_event_subscription_id++;
    sub->next = runtime->event_subscriptions;
    runtime->event_subscriptions = sub;
    if (runtime_event_queue_open_replay_locked(runtime, sub) != 0 ||
        runtime_event_queue_pending_socket_replay_locked(runtime, sub) != 0) {
        runtime->event_subscriptions = sub->next;
        runtime_unlock(runtime);
        runtime_event_subscription_destroy(sub);
        return -1;
    }
    runtime->event_subscription_count++;
    *out_subscription_id = sub->id;
    runtime_unlock(runtime);
    /* A handler subscription may have received replayed open/receive events.
     * Wake worker-mode schedulers after releasing the runtime lock. */
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;
fail_sub:
    runtime_event_subscription_destroy(sub);
    return -1;
fail:
    if (sub) runtime_event_subscription_destroy(sub);
    if (copies) for (i = 0; i < bound_arg_count; ++i)
        flat_value_release(copy_coll, copy_pool, &copies[i]);
    free(copies);
    if (copy_coll) flat_coll_destroy(copy_coll);
    if (copy_pool) flat_pool_destroy(copy_pool);
    return -1;
}

int flat_runtime_event_subscribe_handler_mode(FlatRuntime *runtime, uint64_t source_id,
                                              const char *source_kind, const char *event_name,
                                              const FlatBytecode *bc, const char *handler_label,
                                              const FlatValue *bound_args, size_t bound_arg_count,
                                              FlatCollectionPool *source_coll,
                                              FlatStringPool *source_pool,
                                              FlatFileTable *source_files,
                                              FlatEventDispatchMode mode,
                                              FlatEventSubscriptionId *out_subscription_id) {
    return flat_runtime_event_subscribe_handler_config(runtime, source_id, source_kind, event_name,
        bc, handler_label, bound_args, bound_arg_count, source_coll, source_pool, source_files,
        &(FlatEventSubscriptionOptions){ mode, SIZE_MAX, FLAT_EVENT_DEFAULT_QUEUE_CAPACITY, FLAT_EVENT_OVERFLOW_WAIT }, out_subscription_id);
}

int flat_runtime_event_subscribe_handler(FlatRuntime *runtime, uint64_t source_id,
                                         const char *source_kind, const char *event_name,
                                         const FlatBytecode *bc, const char *handler_label,
                                         const FlatValue *bound_args, size_t bound_arg_count,
                                         FlatCollectionPool *source_coll,
                                         FlatStringPool *source_pool,
                                         FlatFileTable *source_files,
                                         FlatEventSubscriptionId *out_subscription_id) {
    return flat_runtime_event_subscribe_handler_config(runtime, source_id, source_kind, event_name,
        bc, handler_label, bound_args, bound_arg_count, source_coll, source_pool, source_files,
        &(FlatEventSubscriptionOptions){ FLAT_EVENT_DISPATCH_PARALLEL, SIZE_MAX, FLAT_EVENT_DEFAULT_QUEUE_CAPACITY, FLAT_EVENT_OVERFLOW_WAIT }, out_subscription_id);
}

int flat_runtime_event_subscribe_handler_options(FlatRuntime *runtime, uint64_t source_id,
                                                 const char *source_kind, const char *event_name,
                                                 const FlatBytecode *bc, const char *handler_label,
                                                 const FlatValue *bound_args, size_t bound_arg_count,
                                                 FlatCollectionPool *source_coll,
                                                 FlatStringPool *source_pool,
                                                 FlatFileTable *source_files,
                                                 FlatEventDispatchMode mode, size_t max_active,
                                                 FlatEventSubscriptionId *out_subscription_id) {
    FlatEventSubscriptionOptions options;
    options.mode = mode;
    options.max_active = max_active;
    options.queue_capacity = FLAT_EVENT_DEFAULT_QUEUE_CAPACITY;
    options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    return flat_runtime_event_subscribe_handler_config(runtime, source_id, source_kind, event_name,
        bc, handler_label, bound_args, bound_arg_count, source_coll, source_pool, source_files,
        &options, out_subscription_id);
}

int flat_runtime_event_unsubscribe(FlatRuntime *runtime,
                                   FlatEventSubscriptionId subscription_id) {
    FlatRuntimeEventSubscription **link, *sub;
    if (!runtime || subscription_id == 0) return -1;
    runtime_lock(runtime);
    for (link = &runtime->event_subscriptions; *link; link = &(*link)->next) {
        if ((*link)->id == subscription_id) break;
    }
    sub = *link;
    if (!sub || sub->dispatching || sub->handler_dispatching || sub->active_handlers != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    *link = sub->next;
    if (runtime->event_subscription_count) runtime->event_subscription_count--;
    runtime_unlock(runtime);
    runtime_event_subscription_destroy(sub);
    return 0;
}

/* Graceful unsubscribe: stop accepting events immediately, discard queued
 * events, and let already-dispatched handler tasks finish normally. The
 * scheduler reclaims the subscription as soon as its final handler drains. */
size_t flat_runtime_event_count_subscriptions(FlatRuntime *runtime, uint64_t source_id,
                                              const char *source_kind, const char *event_name) {
    FlatRuntimeEventSubscription *sub;
    size_t count = 0;
    if (!runtime || source_id == 0 || !source_kind || !event_name) return 0;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (sub->cancel_requested || sub->source_id != source_id ||
            strcmp(sub->source_kind, source_kind) != 0 ||
            strcmp(sub->event_name, event_name) != 0)
            continue;
        count++;
    }
    runtime_unlock(runtime);
    return count;
}

int flat_runtime_event_cancel_matching_locked(FlatRuntime *runtime, uint64_t source_id,
                                              const char *source_kind,
                                              const char *event_name) {
    FlatRuntimeEventSubscription *sub;
    if (!runtime || source_id == 0 || !source_kind) return -1;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (sub->source_id != source_id || strcmp(sub->source_kind, source_kind) != 0)
            continue;
        if (event_name && strcmp(sub->event_name, event_name) != 0) continue;
        sub->cancel_requested = 1;
        if (!sub->dispatching && !sub->handler_dispatching)
            runtime_event_discard_queue_locked(sub);
        sub->last_activity_ms = runtime_monotonic_ms();
        runtime_event_advance_settled_locked(runtime, sub);
        runtime_event_wake_waiters_locked(runtime, sub);
    }
    return 0;
}

void flat_runtime_event_wake_scheduler(FlatRuntime *runtime) {
    if (runtime) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
}

int flat_runtime_event_cancel_matching(FlatRuntime *runtime, uint64_t source_id,
                                       const char *source_kind, const char *event_name) {
    FlatEventSubscriptionId *ids = NULL;
    size_t count = 0;
    size_t cap = 0;
    FlatRuntimeEventSubscription *sub;
    size_t i;
    if (!runtime || source_id == 0 || !source_kind) return -1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (sub->cancel_requested || sub->source_id != source_id ||
            strcmp(sub->source_kind, source_kind) != 0)
            continue;
        if (event_name && strcmp(sub->event_name, event_name) != 0) continue;
        if (count == cap) {
            size_t new_cap = cap ? cap * 2 : 8;
            FlatEventSubscriptionId *grown =
                realloc(ids, new_cap * sizeof(FlatEventSubscriptionId));
            if (!grown) {
                runtime_unlock(runtime);
                free(ids);
                return -1;
            }
            ids = grown;
            cap = new_cap;
        }
        ids[count++] = sub->id;
    }
    runtime_unlock(runtime);
    for (i = 0; i < count; i++) {
        if (flat_runtime_event_cancel(runtime, ids[i]) != 0) {
            free(ids);
            return -1;
        }
    }
    free(ids);
    return 0;
}

int flat_runtime_event_cancel(FlatRuntime *runtime, FlatEventSubscriptionId subscription_id) {
    FlatRuntimeEventSubscription *sub;
    FlatRuntimeEventNode *node;
    if (!runtime || subscription_id == 0) return -1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub) { runtime_unlock(runtime); return -1; }
    sub->cancel_requested = 1;
    /* A dispatcher may temporarily hold the head node outside the lock while
     * constructing its handler task. Leave the queue intact until that claim
     * finishes; the cancelled-subscription reaper will discard it safely. */
    if (!sub->dispatching && !sub->handler_dispatching) {
        node = sub->head; sub->head = sub->tail = NULL; sub->queued = 0;
    } else {
        node = NULL;
    }
    sub->last_activity_ms = runtime_monotonic_ms();
    runtime_event_advance_settled_locked(runtime, sub);
    runtime_event_wake_waiters_locked(runtime, sub);
    runtime_unlock(runtime);
    while (node) {
        FlatRuntimeEventNode *next = node->next;
        runtime_event_node_destroy(node);
        node = next;
    }
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;
}

/* Cancel every event subscription at an explicit graceful shutdown boundary.
 * Shutdown has already stopped native task admission, so the set can only shrink. */
static int runtime_event_cancel_all(FlatRuntime *runtime) {
    for (;;) {
        FlatRuntimeEventSubscription *sub;
        FlatEventSubscriptionId id = 0;
        runtime_lock(runtime);
        for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
            if (!sub->cancel_requested) { id = sub->id; break; }
        }
        runtime_unlock(runtime);
        if (id == 0) return 0;
        if (flat_runtime_event_cancel(runtime, id) != 0) return -1;
    }
}

/* Remove cancelled subscriptions only after dispatch and all active handlers
 * have released their references. Destruction happens outside scheduler_mutex. */
static int runtime_event_prune_cancelled(FlatRuntime *runtime) {
    for (;;) {
        FlatRuntimeEventSubscription **link, *sub = NULL;
        runtime_lock(runtime);
        for (link = &runtime->event_subscriptions; *link; link = &(*link)->next) {
            FlatRuntimeEventSubscription *candidate = *link;
            if (candidate->cancel_requested && !candidate->dispatching &&
                !candidate->handler_dispatching && candidate->active_handlers == 0 &&
                candidate->waiter_count == 0) {
                *link = candidate->next;
                if (runtime->event_subscription_count) runtime->event_subscription_count--;
                candidate->next = NULL;
                sub = candidate;
                break;
            }
        }
        runtime_unlock(runtime);
        if (!sub) return 0;
        runtime_event_subscription_destroy(sub);
    }
}

int flat_runtime_event_publish(FlatRuntime *runtime, uint64_t source_id,
                               const char *source_kind, const char *event_name,
                               const FlatValue *value,
                               FlatCollectionPool *source_coll,
                               FlatStringPool *source_pool,
                               FlatFileTable *source_files) {
    FlatRuntimeEventSubscription *sub;
    FlatRuntimeEventNode **prepared = NULL;
    size_t prepared_count = 0;
    size_t matched = 0;
    if (!runtime || source_id == 0 || !source_kind || !event_name || !value ||
        !source_coll || !source_pool) return -1;
    runtime_lock(runtime);
    /* Terminal close notifications are part of resource teardown, not new
     * application work. They must remain publishable while CANCEL/normal
     * shutdown is closing runtime-owned transports; all other events remain
     * rejected once the runtime leaves RUNNING. */
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING &&
        !((strcmp(source_kind, "socket") == 0 || strcmp(source_kind, "uiweb") == 0) &&
          strcmp(event_name, "close") == 0)) {
        runtime_unlock(runtime);
        return -1;
    }
    /* task.topic lifecycle validation and fan-out are one critical section.
     * A close cannot slip between validation and queue publication. */
    if (strcmp(source_kind, FLAT_RUNTIME_TOPIC_KIND) == 0) {
        int topic_status = flat_runtime_topic_validate_subscribe_locked(runtime, source_id,
                                                                        event_name);
        if (topic_status != FLAT_RUNTIME_TOPIC_OK) {
            runtime_unlock(runtime);
            return FLAT_RUNTIME_TOPIC_BROKER_ERROR(topic_status);
        }
    }
    if ((strcmp(source_kind, "socket") == 0 || strcmp(source_kind, "uiweb") == 0) &&
        strcmp(event_name, "close") == 0) {
        if (strcmp(source_kind, "socket") == 0)
            runtime_event_forget_open_locked(runtime, source_id);
        /* A closed source can no longer produce events. Keep its subscriptions
         * until queued close notifications and already-started handlers drain. */
        for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
            if (sub->source_id == source_id && strcmp(sub->source_kind, source_kind) == 0)
                sub->source_closed = 1;
        }
    }
    /* Preflight all matching subscriptions before allocating or mutating any
     * queue. WAIT/ERROR preserve atomic fan-out; DROP_NEWEST skips only the
     * overflowing subscriber; DROP_OLDEST replaces its oldest queued item. */
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (sub->cancel_requested || sub->source_id != source_id ||
            strcmp(sub->source_kind, source_kind) != 0 ||
            strcmp(sub->event_name, event_name) != 0) continue;
        matched++;
        if (sub->accepted_sequence == UINT64_MAX) {
            runtime_unlock(runtime);
            return -1;
        }
        if (sub->queued >= sub->queue_capacity &&
            (sub->overflow_policy == FLAT_EVENT_OVERFLOW_WAIT ||
             sub->overflow_policy == FLAT_EVENT_OVERFLOW_ERROR)) {
            int overflow_rc = sub->overflow_policy == FLAT_EVENT_OVERFLOW_WAIT ? -2 : -3;
            runtime_unlock(runtime);
            return overflow_rc;
        }
        if (sub->queued < sub->queue_capacity ||
            sub->overflow_policy != FLAT_EVENT_OVERFLOW_DROP_NEWEST) prepared_count++;
    }
    if (matched == 0) {
        if (strcmp(source_kind, "socket") == 0 && strcmp(event_name, "open") == 0 &&
            runtime_event_remember_open_locked(runtime, source_id) != 0) {
            runtime_unlock(runtime);
            return -1;
        }
        if (strcmp(source_kind, "socket") == 0 &&
            (strcmp(event_name, "receive") == 0 ||
             strcmp(event_name, "connection") == 0 ||
             strcmp(event_name, "error") == 0 ||
             strcmp(event_name, "close") == 0)) {
            int remember_rc = runtime_event_remember_socket_event_locked(runtime, source_id,
                                                                    event_name, value,
                                                                    source_coll, source_pool,
                                                                    source_files);
            runtime_unlock(runtime);
            return remember_rc;
        }
        runtime_unlock(runtime);
        return 0;
    }
    if (prepared_count) {
        prepared = (FlatRuntimeEventNode **)calloc(prepared_count, sizeof *prepared);
        if (!prepared) {
            runtime_unlock(runtime);
            return -1;
        }
    }
    prepared_count = 0;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        FlatRuntimeEventNode *node;
        if (sub->cancel_requested || sub->source_id != source_id ||
            strcmp(sub->source_kind, source_kind) != 0 ||
            strcmp(sub->event_name, event_name) != 0 ||
            (sub->queued >= sub->queue_capacity &&
             sub->overflow_policy == FLAT_EVENT_OVERFLOW_DROP_NEWEST)) continue;
        node = (FlatRuntimeEventNode *)calloc(1, sizeof *node);
        if (!node) goto publish_fail;
        node->coll = flat_coll_create();
        node->pool = flat_pool_create();
        if (!node->coll || !node->pool ||
            flat_value_deep_copy_between(value, &node->value, source_coll, source_pool,
                                         source_files, node->coll, node->pool, NULL) != 0) {
            runtime_event_node_destroy(node);
            goto publish_fail;
        }
        flat_value_retain(node->coll, node->pool, &node->value);
        prepared[prepared_count++] = node;
    }
    prepared_count = 0;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        FlatRuntimeEventNode *node;
        if (sub->cancel_requested || sub->source_id != source_id ||
            strcmp(sub->source_kind, source_kind) != 0 ||
            strcmp(sub->event_name, event_name) != 0 ||
            (sub->queued >= sub->queue_capacity &&
             sub->overflow_policy == FLAT_EVENT_OVERFLOW_DROP_NEWEST)) continue;
        node = prepared[prepared_count];
        prepared[prepared_count++] = NULL;
        if (sub->queued >= sub->queue_capacity &&
            sub->overflow_policy == FLAT_EVENT_OVERFLOW_DROP_OLDEST) {
            FlatRuntimeEventNode *oldest = sub->head;
            if (oldest) {
                sub->head = oldest->next;
                if (!sub->head) sub->tail = NULL;
                if (sub->queued) sub->queued--;
                runtime_event_node_destroy(oldest);
            }
        }
        if (sub->accepted_sequence == UINT64_MAX) goto publish_fail;
        node->sequence = ++sub->accepted_sequence;
        if (sub->tail) sub->tail->next = node;
        else sub->head = node;
        sub->tail = node;
        sub->queued++;
        sub->last_activity_ms = runtime_monotonic_ms();
        runtime_event_advance_settled_locked(runtime, sub);
        runtime_event_wake_waiters_locked(runtime, sub);
    }
    free(prepared);
    runtime_unlock(runtime);
    /* External producers (network reactors, host callbacks) can publish while
     * worker threads are asleep. The event broker is scheduler input, so make
     * the worker condition observable only after the queue mutation is visible. */
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return (int)matched;
publish_fail:
    runtime_unlock(runtime);
    if (prepared) {
        size_t i;
        for (i = 0; i < prepared_count; ++i) runtime_event_node_destroy(prepared[i]);
    }
    free(prepared);
    return -1;
}

int flat_runtime_event_pending(FlatRuntime *runtime,
                               FlatEventSubscriptionId subscription_id) {
    FlatRuntimeEventSubscription *sub;
    int queued;
    if (!runtime || subscription_id == 0) return -1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub) {
        runtime_unlock(runtime);
        return -1;
    }
    queued = sub->queued > (size_t)INT_MAX ? INT_MAX : (int)sub->queued;
    runtime_unlock(runtime);
    return queued;
}

int flat_runtime_event_next(FlatRuntime *runtime,
                            FlatEventSubscriptionId subscription_id,
                            FlatCollectionPool *destination_coll,
                            FlatStringPool *destination_pool,
                            FlatFileTable *destination_files,
                            FlatValue *out_value) {
    FlatRuntimeEventSubscription *sub;
    FlatRuntimeEventNode *node;
#ifndef FLAT_WASM_BUILD
    FlatRuntimeTcp *tcp = NULL;
    FlatRuntimeUdp *udp = NULL;
#endif
    FlatRuntimeVirtualUdp *virtual_udp = NULL;
    FlatRuntimeVirtualTcp *virtual_tcp = NULL;
    uint64_t source_id = 0;
    int resume_tcp = 0;
    int rc;
    if (!runtime || subscription_id == 0 || !destination_coll || !destination_pool || !out_value)
        return -1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub) {
        runtime_unlock(runtime);
        return -1;
    }
    node = sub->head;
    if (!node) {
        runtime_unlock(runtime);
        return 0;
    }
    source_id = sub->source_id;
    resume_tcp = strcmp(sub->source_kind, "socket") == 0 &&
                 strcmp(sub->event_name, "receive") == 0;
#ifndef FLAT_WASM_BUILD
    tcp = runtime->tcp;
    udp = runtime->udp;
#endif
    virtual_udp = runtime->virtual_udp;
    virtual_tcp = runtime->virtual_tcp;
    rc = flat_value_deep_copy_between(&node->value, out_value, node->coll, node->pool, NULL,
                                      destination_coll, destination_pool, destination_files);
    if (rc != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    sub->head = node->next;
    if (!sub->head) sub->tail = NULL;
    if (sub->queued) sub->queued--;
    runtime_unlock(runtime);
    runtime_event_node_destroy(node);
    /* Freeing a bounded subscriber slot may unblock a native producer that
     * retained a socket event under WAIT backpressure. */
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
#ifndef FLAT_WASM_BUILD
    if (resume_tcp && tcp) flat_runtime_tcp_event_consumed(tcp, source_id);
    if (resume_tcp && udp) flat_runtime_udp_event_consumed(udp, source_id);
#endif
    if (resume_tcp && virtual_udp)
        flat_runtime_virtual_udp_event_consumed(virtual_udp, source_id);
    if (resume_tcp && virtual_tcp)
        flat_runtime_virtual_tcp_event_consumed(virtual_tcp, source_id);
    return 1;
}

#if FLAT_WITH_WEBSOCKET
static int runtime_ws_close_all_clients(FlatRuntime *runtime);
#endif

static int runtime_shutdown_raw_transport_drain(void *context) {
    /* DRAIN has already closed runtime admission. Existing transports remain
     * alive so accepted operations can finish naturally. */
    (void)context;
    return 0;
}

static int runtime_shutdown_raw_transport_request(void *context) {
    FlatRuntime *runtime = (FlatRuntime *)context;
    int tcp_rc = flat_runtime_tcp_close_all(runtime);
    int udp_rc = flat_runtime_udp_close_all(runtime);
#if FLAT_WITH_WEBSOCKET
    int ws_rc = runtime_ws_close_all_clients(runtime);
    return (tcp_rc == 0 && udp_rc == 0 && ws_rc == 0) ? 0 : -1;
#else
    return (tcp_rc == 0 && udp_rc == 0) ? 0 : -1;
#endif
}

static int runtime_shutdown_raw_transport_poll(void *context) {
    (void)context;
    return 0;
}

static int runtime_shutdown_http_drain(void *context) {
    /* Let accepted requests finish; task/runtime lifecycle tracks them. */
    (void)context;
    return 0;
}

static int runtime_shutdown_http_request(void *context) {
    (void)context;
#ifdef FLAT_WASM_BUILD
    /* Browser Fetch requests are process-hosted rather than runtime-owned C
     * handles. Abort the active Fetch set after task cancellation is marked. */
    flat_http_wasm_cancel_all();
#endif
    /* Native libcurl requests observe their owning task's cancel_requested
     * flag through FlatTaskNativeBridge::is_cancelled and the transfer
     * progress callback. No global curl handle registry is required. */
    return 0;
}

static int runtime_shutdown_http_poll(void *context) {
    (void)context;
    /* The transport abort is synchronous; native requests finish their own
     * cleanup on the cancelling worker before their task becomes terminal. */
    return 0;
}

/* Generic external activity (including ffi.start workers) is a runtime-owned
 * shutdown obligation. Admission is closed by changing lifecycle before the
 * coordinator is entered. Neither DRAIN nor CANCEL may pretend it can
 * interrupt arbitrary native code; both modes wait for the lease owner to
 * report completion through flat_runtime_activity_release(). */
static int runtime_shutdown_activity_drain(void *context) {
    (void)context;
    return 0;
}

static int runtime_shutdown_activity_cancel(void *context) {
    (void)context;
    return 0;
}

static int runtime_shutdown_activity_poll(void *context) {
    FlatRuntime *runtime = (FlatRuntime *)context;
    size_t pending;
    if (!runtime) return -1;
    runtime_lock(runtime);
    pending = runtime->activity_lease_count;
    runtime_unlock(runtime);
    return pending ? 1 : 0;
}

FlatRuntime *flat_runtime_create(const FlatHostConfig *config) {
    FlatRuntime *runtime = (FlatRuntime *)calloc(1, sizeof *runtime);
    if (!runtime) return NULL;
    if (flat_mutex_init(&runtime->scheduler_mutex) != 0) {
        free(runtime);
        return NULL;
    }
#if FLAT_WITH_WEBSOCKET
    if (flat_mutex_init(&runtime->socket_mutex) != 0) {
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
#endif
#if FLAT_WITH_WS_SERVER
    runtime->io_service = flat_io_service_create(runtime_ws_io_callback, runtime);
    if (!runtime->io_service) {
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
    runtime->ws_server_registry = flat_ws_server_registry_create();
    if (!runtime->ws_server_registry) {
        (void)flat_io_service_destroy(runtime->io_service);
        runtime->io_service = NULL;
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
#endif
    if (flat_ready_queue_init(&runtime->ready_queue, 16) != 0) {
#if FLAT_WITH_WS_SERVER
        (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
        (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
    runtime->next_task_id = 1;
    runtime->next_activity_lease_id = 1;
    runtime->next_event_subscription_id = 1;
    runtime->lifecycle = FLAT_RUNTIME_RUNNING;
    runtime->next_channel_id = 1;
    runtime->next_mq_id = 1;
    runtime->next_mutex_id = 1;
    runtime->next_socket_source_id = 1;

    if (config) {
        if (flat_env_context_clone(&runtime->host.env, &config->env) != 0) {
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
        runtime->host.path = config->path;
        if (runtime->host.path.sep != '/' && runtime->host.path.sep != '\\') {
            flat_host_config_destroy(&runtime->host);
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
    } else if (flat_host_config_capture_staging(&runtime->host) != 0) {
        flat_host_config_destroy(&runtime->host);
        (void)flat_ready_queue_close(&runtime->ready_queue);
        (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
        (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
        (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
    runtime->shutdown_coordinator = flat_shutdown_coordinator_create();
    if (!runtime->shutdown_coordinator) {
        flat_host_config_destroy(&runtime->host);
        (void)flat_ready_queue_close(&runtime->ready_queue);
        (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
        (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
        (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
    {
        static const FlatShutdownParticipantOps raw_ops = {
            NULL, runtime_shutdown_raw_transport_poll,
            runtime_shutdown_raw_transport_drain,
            runtime_shutdown_raw_transport_request
        };
        if (flat_shutdown_coordinator_register(runtime->shutdown_coordinator,
                "raw-transport", 10, &raw_ops, runtime) != 0) {
            flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
            runtime->shutdown_coordinator = NULL;
            flat_host_config_destroy(&runtime->host);
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
    }
    {
        static const FlatShutdownParticipantOps http_ops = {
            NULL, runtime_shutdown_http_poll,
            runtime_shutdown_http_drain,
            runtime_shutdown_http_request
        };
        if (flat_shutdown_coordinator_register(runtime->shutdown_coordinator,
                "http", 20, &http_ops, runtime) != 0) {
            flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
            runtime->shutdown_coordinator = NULL;
            flat_host_config_destroy(&runtime->host);
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
    }
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
    {
        static const FlatShutdownParticipantOps proc_ops = {
            NULL, flat_native_proc_runtime_poll,
            flat_native_proc_runtime_drain,
            flat_native_proc_runtime_cancel
        };
        if (flat_shutdown_coordinator_register(runtime->shutdown_coordinator,
                "proc", 25, &proc_ops, runtime) != 0) {
            flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
            runtime->shutdown_coordinator = NULL;
            flat_host_config_destroy(&runtime->host);
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
    }
#endif
    {
        static const FlatShutdownParticipantOps activity_ops = {
            NULL, runtime_shutdown_activity_poll,
            runtime_shutdown_activity_drain,
            runtime_shutdown_activity_cancel
        };
        if (flat_shutdown_coordinator_register(runtime->shutdown_coordinator,
                "external-activity", 30, &activity_ops, runtime) != 0) {
            flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
            runtime->shutdown_coordinator = NULL;
            flat_host_config_destroy(&runtime->host);
            (void)flat_ready_queue_close(&runtime->ready_queue);
            (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
            (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
            (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
            (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
            (void)flat_mutex_destroy(&runtime->scheduler_mutex);
            free(runtime);
            return NULL;
        }
    }
    runtime->topic_registry = flat_runtime_topic_registry_create();
    if (!runtime->topic_registry) {
        flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
        runtime->shutdown_coordinator = NULL;
        flat_host_config_destroy(&runtime->host);
        (void)flat_ready_queue_close(&runtime->ready_queue);
        (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
        (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
        (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
#if FLAT_WITH_UIBASH
    runtime->uibash_core = flat_uibash_core_create();
    if (!runtime->uibash_core) {
        flat_runtime_topic_destroy_all(runtime);
        runtime->topic_registry = NULL;
        flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
        runtime->shutdown_coordinator = NULL;
        flat_host_config_destroy(&runtime->host);
        (void)flat_ready_queue_close(&runtime->ready_queue);
        (void)flat_ready_queue_destroy(&runtime->ready_queue);
#if FLAT_WITH_WS_SERVER
        (void)flat_ws_server_registry_destroy(runtime->ws_server_registry);
        (void)flat_io_service_destroy(runtime->io_service);
#endif
#if FLAT_WITH_WEBSOCKET
        (void)flat_mutex_destroy(&runtime->socket_mutex);
#endif
        (void)flat_mutex_destroy(&runtime->scheduler_mutex);
        free(runtime);
        return NULL;
    }
#endif
    return runtime;
}

struct FlatUibashCore *flat_runtime_uibash_core(FlatRuntime *runtime) {
    if (!runtime) return NULL;
#if FLAT_WITH_UIBASH
    return runtime->uibash_core;
#else
    return NULL;
#endif
}

int flat_runtime_activity_acquire(FlatRuntime *runtime, uint64_t *out_id) {
    FlatRuntimeActivityLease *lease;
    if (!runtime || !out_id) return -1;
    lease = (FlatRuntimeActivityLease *)calloc(1, sizeof *lease);
    if (!lease) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        runtime->next_activity_lease_id == 0 || runtime->activity_lease_count == SIZE_MAX) {
        runtime_unlock(runtime);
        free(lease);
        return -1;
    }
    lease->id = runtime->next_activity_lease_id++;
    lease->next = runtime->activity_leases;
    runtime->activity_leases = lease;
    runtime->activity_lease_count++;
    *out_id = lease->id;
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_activity_release(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeActivityLease **link, *lease;
    if (!runtime || id == 0) return -1;
    runtime_lock(runtime);
    for (link = &runtime->activity_leases; *link && (*link)->id != id;
         link = &(*link)->next) {}
    if (!*link) { runtime_unlock(runtime); return -1; }
    lease = *link;
    *link = lease->next;
    if (runtime->activity_lease_count) runtime->activity_lease_count--;
    free(lease);
    runtime_refresh_lifecycle_locked(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    runtime_unlock(runtime);
    return 0;
}

size_t flat_runtime_activity_pending(FlatRuntime *runtime) {
    size_t count;
    if (!runtime) return 0;
    runtime_lock(runtime);
    count = runtime->activity_lease_count;
    runtime_unlock(runtime);
    return count;
}

int flat_runtime_shutdown_request(FlatRuntime *runtime, FlatRuntimeShutdownMode mode) {
    FlatTaskRecord *task;
    if (!runtime || (mode != FLAT_RUNTIME_SHUTDOWN_DRAIN &&
                     mode != FLAT_RUNTIME_SHUTDOWN_CANCEL)) return -1;
    runtime_lock(runtime);
    if (runtime->worker_starting) {
        runtime_unlock(runtime);
        return -1;
    }
    /* CANCEL is terminal with respect to shutdown mode. A later DRAIN request
     * is an idempotent no-op, not an error and never a downgrade. Keep the
     * coordinator's stricter mode-transition contract unchanged. */
    if (runtime->lifecycle == FLAT_RUNTIME_CANCELLING &&
        mode == FLAT_RUNTIME_SHUTDOWN_DRAIN) {
        runtime_unlock(runtime);
        return 0;
    }
    if (runtime->lifecycle == FLAT_RUNTIME_STOPPED && mode == FLAT_RUNTIME_SHUTDOWN_DRAIN) {
        runtime_unlock(runtime);
        return 0;
    }
    if (mode == FLAT_RUNTIME_SHUTDOWN_CANCEL) {
        int has_nonterminal = 0;
        for (task = runtime->tasks; task; task = task->next) {
            if (!runtime_task_is_terminal(task)) {
                task->cancel_requested = 1;
                has_nonterminal = 1;
            }
        }
        runtime->lifecycle = FLAT_RUNTIME_CANCELLING;
        (void)has_nonterminal;
    } else if (runtime->lifecycle == FLAT_RUNTIME_RUNNING) {
        runtime->lifecycle = FLAT_RUNTIME_DRAINING;
    }
    runtime_refresh_lifecycle_locked(runtime);
    runtime_unlock(runtime);

    /* Participants receive both lifecycle modes. DRAIN stops admission while
     * preserving accepted work; CANCEL escalates pending participants and
     * releases transport waits. Callbacks run outside scheduler_mutex because
     * they may publish socket terminal events back into this runtime. */
    if (runtime->shutdown_coordinator) {
        FlatShutdownCoordinatorMode coordinator_mode =
            mode == FLAT_RUNTIME_SHUTDOWN_CANCEL
                ? FLAT_SHUTDOWN_COORDINATOR_CANCEL
                : FLAT_SHUTDOWN_COORDINATOR_DRAIN;
        if (flat_shutdown_coordinator_begin(runtime->shutdown_coordinator,
                coordinator_mode) != 0) return -1;
        (void)flat_shutdown_coordinator_poll(runtime->shutdown_coordinator);
    }

    runtime_lock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    runtime_unlock(runtime);
    return 0;
}

FlatRuntimeShutdownStatus flat_runtime_shutdown_status(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    int runnable = 0, waiting = 0, owned = 0, pending = 0;
    FlatRuntimeShutdownStatus status;
    int coordinator_pending = 0;
    if (!runtime) return FLAT_RUNTIME_SHUTDOWN_BLOCKED;
    /* Repeated polling is required for asynchronous native participants. */
    if (runtime->shutdown_coordinator)
        coordinator_pending = flat_shutdown_coordinator_poll(runtime->shutdown_coordinator) > 0;
    runtime_lock(runtime);
    runtime_refresh_lifecycle_locked(runtime);
    if (runtime->lifecycle == FLAT_RUNTIME_RUNNING) {
        status = FLAT_RUNTIME_SHUTDOWN_IN_PROGRESS;
    } else if (runtime->lifecycle == FLAT_RUNTIME_STOPPED) {
        status = FLAT_RUNTIME_SHUTDOWN_COMPLETE;
    } else {
        for (task = runtime->tasks; task; task = task->next) {
            if (task->dispatch.worker_owned || task->cleanup_owned) owned = 1;
            if (runtime_task_is_terminal(task)) continue;
            if (runtime->lifecycle == FLAT_RUNTIME_CANCELLING) pending = 1;
            else if (task->state == FLAT_TASK_RUNNABLE || task->state == FLAT_TASK_RUNNING) runnable = 1;
            else if (task->state == FLAT_TASK_WAITING) waiting = 1;
        }
        if (owned || runnable || pending || runtime->schedule_active ||
            (runtime->lifecycle == FLAT_RUNTIME_CANCELLING &&
             (runtime->activity_lease_count != 0 || coordinator_pending)))
            status = FLAT_RUNTIME_SHUTDOWN_IN_PROGRESS;
        else if (runtime->lifecycle == FLAT_RUNTIME_DRAINING &&
                 (waiting || runtime->activity_lease_count != 0 || coordinator_pending ||
                  !flat_shutdown_coordinator_complete(runtime->shutdown_coordinator)))
            status = FLAT_RUNTIME_SHUTDOWN_BLOCKED;
        else
            status = FLAT_RUNTIME_SHUTDOWN_COMPLETE;
    }
    runtime_unlock(runtime);
    return status;
}

FlatRuntimeLifecycle flat_runtime_lifecycle(FlatRuntime *runtime) {
    FlatRuntimeLifecycle state;
    if (!runtime) return (FlatRuntimeLifecycle)0;
    runtime_lock(runtime);
    runtime_refresh_lifecycle_locked(runtime);
    state = runtime->lifecycle;
    runtime_unlock(runtime);
    return state;
}

FlatRuntimeLifecycle flat_runtime_lifecycle_locked(FlatRuntime *runtime) {
    if (!runtime) return (FlatRuntimeLifecycle)0;
    runtime_refresh_lifecycle_locked(runtime);
    return runtime->lifecycle;
}

int flat_runtime_run(FlatRuntime *runtime, const FlatBytecode *bc,
                     const FlatVmOptions *opts) {
    FlatVmOptions run_opts;
    int rc;
    if (!runtime || !bc) return 1;

    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->worker_starting ||
        runtime->workers_started) {
        runtime_unlock(runtime);
        return 1;
    }
    runtime->active_runs++;
    runtime_unlock(runtime);

    if (opts) run_opts = *opts;
    else memset(&run_opts, 0, sizeof run_opts);
    run_opts.host_config = &runtime->host;
    run_opts.runtime_context = runtime;
    rc = flat_vm_run_opts(bc, &run_opts);

    runtime_lock(runtime);
    if (runtime->active_runs > 0) runtime->active_runs--;
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_create_internal(FlatRuntime *runtime, const FlatBytecode *bc,
                                        const FlatVmOptions *opts, const char *entry_label,
                                        FlatTaskState initial_state, const FlatValue *args,
                                        size_t arg_count, FlatCollectionPool *source_coll,
                                        FlatStringPool *source_pool, FlatFileTable *source_files,
                                        FlatEventSubscriptionId event_subscription_id,
                                        uint64_t event_delivery_sequence,
                                        int is_ui_task, FlatTaskId *out_id) {
    FlatTaskRecord *task;
    FlatVmOptions task_opts;
    FlatTaskNativeBridge bridge;
    FlatTaskId id;
    int worker_mode;
    char preflight_error[256];
    if (!runtime || !bc || !out_id) return -1;

    task = (FlatTaskRecord *)calloc(1, sizeof *task);
    if (!task) return -1;
    if (opts) task_opts = *opts;
    else memset(&task_opts, 0, sizeof task_opts);
    task_opts.host_config = &runtime->host;
    task_opts.runtime_context = runtime;
    task->vm = entry_label ? flat_vm_create_at_label(bc, &task_opts, entry_label)
                           : flat_vm_create(bc, &task_opts);
    if (!task->vm) {
        free(task);
        return -1;
    }
    if (flat_vm_set_initial_args(task->vm, args, arg_count, source_coll, source_pool,
                                 source_files) != 0) {
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }

    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->worker_starting ||
        runtime->next_task_id == 0) {
        runtime_unlock(runtime);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    worker_mode = runtime->workers_started;
    id = runtime->next_task_id++;
    runtime_unlock(runtime);
    if (worker_mode && flat_vm_worker_preflight(task->vm, preflight_error,
                                                 sizeof preflight_error) != 0) {
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    task->id = id;
    task->is_ui_task = is_ui_task ? 1 : 0;
    task->event_delivery_sequence = event_delivery_sequence;
    task->created_at_ms = runtime_monotonic_ms();
    RUNTIME_TASK_SET_STATE(task, initial_state);
    flat_task_dispatch_init(&task->dispatch);
    /* Mark the new task as queued before publication; the queue item itself is
     * pushed later under scheduler_mutex together with registry insertion. */
    if (initial_state == FLAT_TASK_RUNNABLE)
        (void)flat_task_dispatch_enqueue(&task->dispatch);
    task->result.state = FLAT_VM_READY;
    memset(&bridge, 0, sizeof bridge);
    bridge.user = runtime;
    bridge.task_id = id;
    bridge.is_cancelled = runtime_task_native_is_cancelled;
    bridge.spawn = runtime_task_native_spawn;
    bridge.spawn_ui = runtime_task_native_spawn_ui;
    bridge.spawn_for = runtime_task_native_spawn_for;
    bridge.event_publish = runtime_task_native_event_publish;
    bridge.topic_create = runtime_task_native_topic_create;
    bridge.topic_create_event = runtime_task_native_topic_create_event;
    bridge.topic_emit = runtime_task_native_topic_emit;
    bridge.topic_close_event = runtime_task_native_topic_close_event;
    bridge.topic_close_topic = runtime_task_native_topic_close_topic;
    bridge.topic_resource_state = runtime_task_native_topic_resource_state;
    bridge.stop_for = runtime_task_native_stop_for;
    bridge.cancel_for = runtime_task_native_cancel_for;
    bridge.cancel_task = runtime_task_native_cancel_task;
    bridge.shutdown = runtime_task_native_shutdown;
    bridge.wait = runtime_task_native_wait;
    bridge.event_wait = runtime_task_native_event_wait;
    bridge.dblm_wait_register = runtime_task_native_dblm_wait_register;
    bridge.dblm_wait_take = runtime_task_native_dblm_wait_take;
    bridge.dblm_wait_signal = runtime_task_native_dblm_wait_signal;
    bridge.sleep = runtime_task_native_sleep;
    bridge.state = runtime_task_native_state;
    bridge.result = runtime_task_native_result;
    bridge.channel_create = runtime_task_native_channel_create;
    bridge.channel_set = runtime_task_native_channel_set;
    bridge.channel_var = runtime_task_native_channel_var;
    bridge.channel_lock = runtime_task_native_channel_lock;
    bridge.channel_unlock = runtime_task_native_channel_unlock;
    bridge.channel_revert = runtime_task_native_channel_revert;
    bridge.channel_destroy = runtime_task_native_channel_destroy;
    bridge.mq_create = runtime_task_native_mq_create;
    bridge.mq_try_send = runtime_task_native_mq_try_send;
    bridge.mq_send = runtime_task_native_mq_send;
    bridge.mq_try_receive = runtime_task_native_mq_try_receive;
    bridge.mq_receive = runtime_task_native_mq_receive;
    bridge.mq_receive_until = runtime_task_native_mq_receive_until;
    bridge.mq_ack = runtime_task_native_mq_ack;
    bridge.mq_nack = runtime_task_native_mq_nack;
    bridge.mq_count = runtime_task_native_mq_count;
    bridge.mq_drop = runtime_task_native_mq_drop;
    bridge.mq_send_lock = runtime_task_native_mq_send_lock;
    bridge.mq_send_unlock = runtime_task_native_mq_send_unlock;
    bridge.mq_close = runtime_task_native_mq_close;
    bridge.mq_no_reply_count = runtime_task_native_mq_no_reply_count;
    bridge.mq_get_no_reply = runtime_task_native_mq_get_no_reply;
    bridge.mq_get_by_id = runtime_task_native_mq_get_by_id;
    bridge.mq_requeue = runtime_task_native_mq_requeue;
    bridge.mq_discard = runtime_task_native_mq_discard;
    bridge.mq_set_retry_policy = runtime_task_native_mq_set_retry_policy;
    bridge.mq_set_dead_letter_queue = runtime_task_native_mq_set_dead_letter_queue;
    bridge.mq_dead_letter = runtime_task_native_mq_dead_letter;
    bridge.mq_dlq_count = runtime_task_native_mq_dlq_count;
    bridge.mq_get_dlq = runtime_task_native_mq_get_dlq;
    bridge.mq_get_dlq_by_id = runtime_task_native_mq_get_dlq_by_id;
    bridge.mq_requeue_from_dlq = runtime_task_native_mq_requeue_from_dlq;
    bridge.mq_discard_dlq = runtime_task_native_mq_discard_dlq;
    bridge.mq_state = runtime_task_native_mq_state;
    bridge.mq_consumer_stats = runtime_task_native_mq_consumer_stats;
    bridge.mq_retry_stats = runtime_task_native_mq_retry_stats;
    bridge.mq_dlq_stats = runtime_task_native_mq_dlq_stats;
    bridge.sync_mx_create = runtime_task_native_sync_mx_create;
    bridge.sync_mx_lock = runtime_task_native_sync_mx_lock;
    bridge.sync_mx_unlock = runtime_task_native_sync_mx_unlock;
    bridge.sync_mx_close = runtime_task_native_sync_mx_close;
    bridge.sync_mx_state = runtime_task_native_sync_mx_state;
    bridge.sync_mx_recover = runtime_task_native_sync_mx_recover;
    bridge.sync_nl_lock = runtime_task_native_sync_nl_lock;
    bridge.sync_nl_try_lock = runtime_task_native_sync_nl_try_lock;
    bridge.sync_nl_unlock = runtime_task_native_sync_nl_unlock;
    bridge.sync_rw_create = runtime_task_native_sync_rw_create;
    bridge.sync_rw_read_lock = runtime_task_native_sync_rw_read_lock;
    bridge.sync_rw_try_read_lock = runtime_task_native_sync_rw_try_read_lock;
    bridge.sync_rw_read_unlock = runtime_task_native_sync_rw_read_unlock;
    bridge.sync_rw_write_lock = runtime_task_native_sync_rw_write_lock;
    bridge.sync_rw_try_write_lock = runtime_task_native_sync_rw_try_write_lock;
    bridge.sync_rw_write_unlock = runtime_task_native_sync_rw_write_unlock;
    bridge.sync_rw_state = runtime_task_native_sync_rw_state;
    bridge.sync_rw_recover = runtime_task_native_sync_rw_recover;
    bridge.sync_rw_close = runtime_task_native_sync_rw_close;
    bridge.sync_rl_create = runtime_task_native_sync_rl_create;
    bridge.sync_rl_lock = runtime_task_native_sync_rl_lock;
    bridge.sync_rl_try_lock = runtime_task_native_sync_rl_try_lock;
    bridge.sync_rl_unlock = runtime_task_native_sync_rl_unlock;
    bridge.sync_rl_close = runtime_task_native_sync_rl_close;
    bridge.sync_rl_is_locked = runtime_task_native_sync_rl_is_locked;
    bridge.sync_rl_has_lock = runtime_task_native_sync_rl_has_lock;
    bridge.sync_wg_create = runtime_task_native_sync_wg_create;
    bridge.sync_wg_add = runtime_task_native_sync_wg_add;
    bridge.sync_wg_close = runtime_task_native_sync_wg_close;
    bridge.sync_wg_wait = runtime_task_native_sync_wg_wait;
    bridge.sync_br_create = runtime_task_native_sync_br_create;
    bridge.sync_br_wait = runtime_task_native_sync_br_wait;
    bridge.sync_br_gen = runtime_task_native_sync_br_gen;
    bridge.sync_br_state = runtime_task_native_sync_br_state;
    bridge.sync_br_close = runtime_task_native_sync_br_close;
    bridge.sync_oc_create = runtime_task_native_sync_oc_create;
    bridge.sync_oc_enter = runtime_task_native_sync_oc_enter;
    bridge.sync_oc_complete = runtime_task_native_sync_oc_complete;
    bridge.sync_oc_close = runtime_task_native_sync_oc_close;
    bridge.sync_at_create = runtime_task_native_sync_at_create;
    bridge.sync_at_load = runtime_task_native_sync_at_load;
    bridge.sync_at_store = runtime_task_native_sync_at_store;
    bridge.sync_at_add = runtime_task_native_sync_at_add;
    bridge.sync_at_swap = runtime_task_native_sync_at_swap;
    bridge.sync_at_swap_if = runtime_task_native_sync_at_swap_if;
    bridge.sync_at_close = runtime_task_native_sync_at_close;
    bridge.socket_supported = runtime_task_native_socket_supported;
    bridge.socket_connect = runtime_task_native_socket_connect;
    bridge.socket_send = runtime_task_native_socket_send;
    bridge.socket_close = runtime_task_native_socket_close;
    bridge.socket_listen = runtime_task_native_socket_listen;
    bridge.wss_listen = runtime_task_native_wss_listen;
    bridge.socket_stop = runtime_task_native_socket_stop;
    bridge.socket_listener_source = runtime_task_native_socket_listener_source;
    bridge.socket_server_send = runtime_task_native_socket_server_send;
    bridge.socket_server_close = runtime_task_native_socket_server_close;
    bridge.socket_server_close_all = runtime_task_native_socket_server_close_all;
    bridge.socket_server_peer_state = runtime_task_native_socket_peer_state;
    bridge.socket_server_listener_state = runtime_task_native_socket_listener_state;
    bridge.socket_server_listener_peers = runtime_task_native_socket_listener_peers;
    bridge.tcp_connect = runtime_task_native_tcp_connect;
    bridge.tls_connect = runtime_task_native_tls_connect;
    bridge.tls_listen = runtime_task_native_tls_listen;
    bridge.tcp_peer_source = runtime_task_native_tcp_peer_source;
    bridge.tcp_listen = runtime_task_native_tcp_listen;
    bridge.tcp_listener_source = runtime_task_native_tcp_listener_source;
    bridge.tcp_listener_port = runtime_task_native_tcp_listener_port;
    bridge.tcp_stop = runtime_task_native_tcp_stop;
    bridge.tcp_send = runtime_task_native_tcp_send;
    bridge.tcp_shutdown_write = runtime_task_native_tcp_shutdown_write;
    bridge.tcp_close = runtime_task_native_tcp_close;
    bridge.tcp_peer_state = runtime_task_native_tcp_peer_state;
    bridge.tcp_wait_io = runtime_task_native_tcp_wait_io;
    bridge.tcp_listener_state = runtime_task_native_tcp_listener_state;
    bridge.udp_bind = runtime_task_native_udp_bind;
    bridge.udp_source = runtime_task_native_udp_source;
    bridge.udp_bound_port = runtime_task_native_udp_bound_port;
    bridge.udp_send_to = runtime_task_native_udp_send_to;
    bridge.udp_close = runtime_task_native_udp_close;
    bridge.udp_state = runtime_task_native_udp_state;
    bridge.uiweb_create = runtime_task_native_uiweb_create;
    bridge.uiweb_start = runtime_task_native_uiweb_start;
    bridge.uiweb_html = runtime_task_native_uiweb_html;
    bridge.uiweb_title = runtime_task_native_uiweb_title;
    bridge.uiweb_evaljs = runtime_task_native_uiweb_evaljs;
    bridge.uiweb_close = runtime_task_native_uiweb_close;
    bridge.uiweb_stop = runtime_task_native_uiweb_stop;
    bridge.uiweb_wait = runtime_task_native_uiweb_wait;
    bridge.uiweb_state = runtime_task_native_uiweb_state;
    if (flat_vm_set_task_bridge(task->vm, &bridge) != 0) {
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    /* Numeric Channel handles passed as direct spawn arguments pin their Channel
     * until this child reaches a terminal state. Other numeric arguments are ignored. */
    if (args && arg_count) {
        size_t ai;
        for (ai = 0; ai < arg_count; ++ai) {
            if (args[ai].tag == VAL_NUMBER) {
                double number = flat_number_as_f64(&args[ai]);
                if (isfinite(number) && number >= 1.0 && number <= 9007199254740991.0 &&
                    floor(number) == number) {
                    FlatChannel *channel = runtime_channel_acquire(runtime, (FlatChannelId)number);
                    if (channel) {
                        int ref_rc = runtime_channel_add_user_locked(channel, id);
                        flat_channel_unlock(channel);
                        if (ref_rc != 0) {
                            runtime_release_task_channel_refs(runtime, id);
                            flat_vm_destroy(task->vm);
                            free(task);
                            return -1;
                        }
                    }
                }
            }
        }
    }
    if (args && arg_count && runtime_register_task_mutex_refs(runtime, id, args, arg_count) != 0) {
        runtime_release_task_channel_refs(runtime, id);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    if (args && arg_count && runtime_register_task_resource_refs(runtime, id, args, arg_count) != 0) {
        runtime_release_task_channel_refs(runtime, id);
        runtime_release_task_sync_refs(runtime, id);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    if (args && arg_count && runtime_register_task_mq_refs(runtime, id, args, arg_count) != 0) {
        runtime_release_task_channel_refs(runtime, id);
        runtime_release_task_sync_refs(runtime, id);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->worker_starting) {
        runtime_unlock(runtime);
        runtime_release_task_channel_refs(runtime, id);
        runtime_release_task_sync_refs(runtime, id);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    if (event_subscription_id) {
        FlatRuntimeEventSubscription *event_sub;
        for (event_sub = runtime->event_subscriptions; event_sub; event_sub = event_sub->next)
            if (event_sub->id == event_subscription_id) break;
        if (!event_sub) {
            runtime_unlock(runtime);
            runtime_release_task_channel_refs(runtime, id);
            runtime_release_task_sync_refs(runtime, id);
            flat_vm_destroy(task->vm);
            free(task);
            return -1;
        }
        event_sub->active_handlers++;
        task->event_subscription_id = event_subscription_id;
        task->event_handler_accounted = 1;
    }
    if (initial_state == FLAT_TASK_RUNNABLE &&
        flat_ready_queue_push(&runtime->ready_queue, task->id) != 0) {
        if (task->event_handler_accounted) {
            FlatRuntimeEventSubscription *event_sub;
            for (event_sub = runtime->event_subscriptions; event_sub; event_sub = event_sub->next)
                if (event_sub->id == task->event_subscription_id) break;
            if (event_sub && event_sub->active_handlers) event_sub->active_handlers--;
            task->event_handler_accounted = 0;
            task->event_subscription_id = 0;
        }
        runtime_unlock(runtime);
        runtime_release_task_channel_refs(runtime, id);
        runtime_release_task_sync_refs(runtime, id);
        flat_vm_destroy(task->vm);
        free(task);
        return -1;
    }
    if (runtime->tasks_tail) runtime->tasks_tail->next = task;
    else runtime->tasks = task;
    runtime->tasks_tail = task;
    runtime->task_count++;
    if (task->is_ui_task) runtime->ui_task_id = task->id;
    runtime_unlock(runtime);
    *out_id = id;
    return 0;
}

int flat_runtime_task_create(FlatRuntime *runtime, const FlatBytecode *bc,
                             const FlatVmOptions *opts, FlatTaskId *out_id) {
    return runtime_task_create_internal(runtime, bc, opts, NULL, FLAT_TASK_CREATED, NULL, 0,
                                        NULL, NULL, NULL, 0, 0, 0, out_id);
}

static int runtime_event_spawn_next_mq(FlatRuntime *runtime,
                                        FlatEventSubscriptionId subscription_id,
                                        const FlatBytecode *bc, const char *handler_label,
                                        const FlatValue *bound_args, size_t bound_arg_count,
                                        FlatCollectionPool *source_coll,
                                        FlatStringPool *source_pool,
                                        FlatFileTable *source_files,
                                        uint64_t *out_task_id) {
    FlatRuntimeEventSubscription *sub;
    FlatCollectionPool *tmp_coll = NULL;
    FlatStringPool *tmp_pool = NULL;
    FlatValue *args = NULL;
    FlatValue payload, fields[2];
    static const char keys[2][FLAT_OBJ_KEY_MAX + 1] = {"messageId", "payload"};
    uint64_t queue_id = 0, message_id = 0, task_id = 0, delivery_sequence = 0;
    uint32_t envelope_id = 0;
    size_t i;
    int rc, claimed = 0, owner_transferred = 0, payload_owned = 0;
    memset(&payload, 0, sizeof payload);
    memset(fields, 0, sizeof fields);
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub || strcmp(sub->source_kind, "mq") != 0 ||
        strcmp(sub->event_name, "message") != 0 || sub->dispatching ||
        sub->active_handlers >= sub->max_active || runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime);
        return 0;
    }
    queue_id = sub->source_id;
    sub->dispatching = 1;
    runtime_unlock(runtime);

    tmp_coll = flat_coll_create();
    tmp_pool = flat_pool_create();
    args = (FlatValue *)calloc(bound_arg_count + 1, sizeof *args);
    if (!tmp_coll || !tmp_pool || !args) { rc = -1; goto done; }

    /* The subscription ID is a temporary delivery owner until the handler task
     * has been created. The queue claim is rolled back if task creation fails. */
    rc = flat_runtime_mq_try_receive(runtime, queue_id, subscription_id,
                                     tmp_coll, tmp_pool, NULL, &message_id, &payload);
    if (rc != 0) goto done;
    claimed = 1;
    payload_owned = 1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub || sub->cancel_requested || sub->accepted_sequence == UINT64_MAX) {
        runtime_unlock(runtime);
        rc = -1;
        goto done;
    }
    delivery_sequence = ++sub->accepted_sequence;
    sub->dispatching_sequence = delivery_sequence;
    sub->last_activity_ms = runtime_monotonic_ms();
    runtime_event_wake_waiters_locked(runtime, sub);
    runtime_unlock(runtime);
    flat_value_set_number(&fields[0], (double)message_id);
    fields[1] = payload;
    if (flat_obj_build(tmp_coll, tmp_pool, keys, fields, 2, &envelope_id) != 0 ||
        flat_value_set_object(&args[0], envelope_id) != 0) { rc = -1; goto done; }
    /* The object now owns its payload field. */
    flat_value_release(tmp_coll, tmp_pool, &payload);
    payload_owned = 0;
    memset(&payload, 0, sizeof payload);
    for (i = 0; i < bound_arg_count; ++i) {
        if (flat_value_deep_copy_between(&bound_args[i], &args[i + 1], source_coll, source_pool,
                                         source_files, tmp_coll, tmp_pool, NULL) != 0) {
            rc = -1; goto done;
        }
    }

    /* Create the handler as CREATED so the message owner can be transferred
     * from the temporary subscription token to its real task ID before it runs. */
    rc = runtime_task_create_internal(runtime, bc, NULL, handler_label, FLAT_TASK_CREATED,
                                      args, bound_arg_count + 1, tmp_coll, tmp_pool, NULL,
                                      subscription_id, delivery_sequence, 0, &task_id);
    if (rc != 0) goto done;
    rc = flat_runtime_mq_transfer_consumer(runtime, queue_id, message_id,
                                           subscription_id, task_id);
    if (rc != 0) {
        (void)flat_runtime_task_cancel(runtime, task_id);
        task_id = 0;
        goto done;
    }
    owner_transferred = 1;
    runtime_lock(runtime);
    {
        FlatTaskRecord *handler_task;
        for (handler_task = runtime->tasks; handler_task; handler_task = handler_task->next)
            if (handler_task->id == task_id) break;
        if (handler_task) {
            handler_task->mq_delivery_queue_id = queue_id;
            handler_task->mq_delivery_message_id = message_id;
            handler_task->mq_owned_delivery_count++;
        }
    }
    runtime_unlock(runtime);
    rc = flat_runtime_task_start(runtime, task_id);
    if (rc != 0) {
        (void)flat_runtime_mq_release_delivery(runtime, queue_id, message_id, task_id);
        owner_transferred = 0;
        (void)flat_runtime_task_cancel(runtime, task_id);
        task_id = 0;
        goto done;
    }
    *out_task_id = task_id;
    rc = 1;

done:
    if (payload_owned) flat_value_release(tmp_coll, tmp_pool, &payload);
    if (args) for (i = 0; i < bound_arg_count + 1; ++i)
        flat_value_release(tmp_coll, tmp_pool, &args[i]);
    free(args);
    if (tmp_coll) flat_coll_destroy(tmp_coll);
    if (tmp_pool) flat_pool_destroy(tmp_pool);
    if (claimed && rc <= 0) {
        (void)flat_runtime_mq_release_delivery(runtime, queue_id, message_id,
                                               owner_transferred ? task_id : subscription_id);
    }
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (sub) {
        sub->dispatching = 0;
        sub->dispatching_sequence = 0;
        if (sub->cancel_requested) runtime_event_discard_queue_locked(sub);
        runtime_event_advance_settled_locked(runtime, sub);
        runtime_event_wake_waiters_locked(runtime, sub);
    }
    runtime_unlock(runtime);
    return rc < 0 ? -1 : rc;
}

int flat_runtime_event_spawn_next(FlatRuntime *runtime,
                                  FlatEventSubscriptionId subscription_id,
                                  const FlatBytecode *bc, const char *handler_label,
                                  const FlatValue *bound_args, size_t bound_arg_count,
                                  FlatCollectionPool *source_coll,
                                  FlatStringPool *source_pool,
                                  FlatFileTable *source_files,
                                  uint64_t *out_task_id) {
    FlatRuntimeEventSubscription *sub;
    FlatRuntimeEventNode *node;
    FlatCollectionPool *tmp_coll = NULL;
    FlatStringPool *tmp_pool = NULL;
    FlatValue *args = NULL;
    size_t i;
    size_t bi;
    size_t expected = 0;
    int rc = -1;
    uint64_t task_id = 0;
    uint64_t delivery_sequence = 0;
    if (!runtime || !subscription_id || !bc || !handler_label || handler_label[0] != '#' ||
        !out_task_id || (bound_arg_count && (!bound_args || !source_coll || !source_pool)) ||
        bound_arg_count >= FGIR_MAX_PARAMS) return -1;
    *out_task_id = 0;
    for (bi = 0; bi < bc->block_count; ++bi) {
        if (bc->block_labels && strcmp(bc->block_labels[bi], handler_label) == 0) {
            expected = bc->block_params ? bc->block_params[bi].param_count : 0;
            break;
        }
    }
    if (bi >= bc->block_count || expected != bound_arg_count + 1) return -2;

    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (sub && sub->cancel_requested) {
        runtime_unlock(runtime);
        return 0;
    }
    if (sub && strcmp(sub->source_kind, "mq") == 0) {
        runtime_unlock(runtime);
        return runtime_event_spawn_next_mq(runtime, subscription_id, bc, handler_label,
                                           bound_args, bound_arg_count, source_coll, source_pool,
                                           source_files, out_task_id);
    }
    runtime_unlock(runtime);

    tmp_coll = flat_coll_create();
    tmp_pool = flat_pool_create();
    args = (FlatValue *)calloc(bound_arg_count + 1, sizeof *args);
    if (!tmp_coll || !tmp_pool || !args) goto done;

    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub || sub->cancel_requested || sub->dispatching ||
        runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime);
        rc = -1;
        goto done;
    }
    if (!sub->head || (sub->dispatch_mode == FLAT_EVENT_DISPATCH_SERIAL &&
                       sub->active_handlers != 0)) {
        runtime_unlock(runtime);
        rc = 0;
        goto done;
    }
    sub->dispatching = 1;
    node = sub->head;
    delivery_sequence = node->sequence;
    sub->dispatching_sequence = delivery_sequence;
    if (flat_value_deep_copy_between(&node->value, &args[0], node->coll, node->pool, NULL,
                                     tmp_coll, tmp_pool, NULL) != 0) {
        sub->dispatching = 0;
        sub->dispatching_sequence = 0;
        runtime_unlock(runtime);
        goto done;
    }
    for (i = 0; i < bound_arg_count; ++i) {
        if (flat_value_deep_copy_between(&bound_args[i], &args[i + 1], source_coll, source_pool,
                                         source_files, tmp_coll, tmp_pool, NULL) != 0) {
            sub->dispatching = 0;
            sub->dispatching_sequence = 0;
            runtime_unlock(runtime);
            goto done;
        }
    }
    runtime_unlock(runtime);

    rc = runtime_task_create_internal(runtime, bc, NULL, handler_label, FLAT_TASK_RUNNABLE,
                                      args, bound_arg_count + 1, tmp_coll, tmp_pool, NULL, subscription_id,
                                      delivery_sequence, 0, &task_id);
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!sub || !sub->dispatching || sub->head != node) {
        /* Unsubscribe is blocked while dispatching, so this is defensive only. */
        if (sub) { sub->dispatching = 0; sub->dispatching_sequence = 0; }
        runtime_unlock(runtime);
        rc = -1;
        goto done;
    }
    sub->dispatching = 0;
    sub->dispatching_sequence = 0;
    if (rc == 0) {
        sub->head = node->next;
        if (!sub->head) sub->tail = NULL;
        if (sub->queued) sub->queued--;
    }
    if (sub->cancel_requested) runtime_event_discard_queue_locked(sub);
    runtime_event_advance_settled_locked(runtime, sub);
    runtime_event_wake_waiters_locked(runtime, sub);
    runtime_unlock(runtime);
    if (rc == 0) {
        runtime_event_node_destroy(node);
        *out_task_id = task_id;
        rc = 1;
    }
done:
    if (args) {
        for (i = 0; i < bound_arg_count + 1; ++i)
            flat_value_release(tmp_coll, tmp_pool, &args[i]);
    }
    free(args);
    if (tmp_coll) flat_coll_destroy(tmp_coll);
    if (tmp_pool) flat_pool_destroy(tmp_pool);
    return rc;
}

static int runtime_task_native_spawn(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                     const char *entry_label, const FlatValue *args,
                                     size_t arg_count, FlatCollectionPool *source_coll,
                                     FlatStringPool *source_pool, FlatFileTable *source_files,
                                     uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    size_t bi;
    unsigned expected = 0;
    if (!runtime || !bc || !entry_label || !entry_label[0]) return -1;
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    for (bi = 0; bi < bc->block_count; bi++) {
        if (bc->block_labels && strcmp(bc->block_labels[bi], entry_label) == 0) {
            expected = bc->block_params ? bc->block_params[bi].param_count : 0;
            break;
        }
    }
    if (bi >= bc->block_count || expected != arg_count) return -2;
    if (arg_count > 0 && (!args || !source_coll || !source_pool)) return -2;
    return runtime_task_create_internal(runtime, bc, NULL, entry_label, FLAT_TASK_RUNNABLE,
                                        args, arg_count, source_coll, source_pool, source_files,
                                        0, 0, 0, out_id);
}

static int runtime_task_native_spawn_ui(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                        const char *entry_label, const FlatValue *args,
                                        size_t arg_count, FlatCollectionPool *source_coll,
                                        FlatStringPool *source_pool, FlatFileTable *source_files,
                                        uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    size_t bi;
    unsigned expected = 0;
    int rc;
    if (!runtime || !bc || !entry_label || !entry_label[0] || !out_id) return -1;

    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    if (runtime->ui_task_claimed || runtime->ui_task_id != 0) {
        runtime_unlock(runtime);
        return -3;
    }
    /* Reserve the single UI-task slot before allocating the child so two
     * concurrent callers cannot both pass the uniqueness check. */
    runtime->ui_task_claimed = 1;
    runtime_unlock(runtime);

    for (bi = 0; bi < bc->block_count; bi++) {
        if (bc->block_labels && strcmp(bc->block_labels[bi], entry_label) == 0) {
            expected = bc->block_params ? bc->block_params[bi].param_count : 0;
            break;
        }
    }
    if (bi >= bc->block_count || expected != arg_count ||
        (arg_count > 0 && (!args || !source_coll || !source_pool))) {
        rc = -2;
    } else {
        rc = runtime_task_create_internal(runtime, bc, NULL, entry_label,
                                          FLAT_TASK_RUNNABLE, args, arg_count,
                                          source_coll, source_pool, source_files,
                                          0, 0, 1, out_id);
    }

    if (rc != 0) {
        runtime_lock(runtime);
        if (runtime->ui_task_id == 0) runtime->ui_task_claimed = 0;
        runtime_unlock(runtime);
    }
    return rc;
}

static int runtime_task_native_spawn_for(void *user, uint64_t parent_id, const FlatBytecode *bc,
                                         uint64_t source_id, const char *source_kind,
                                         const char *event_name, const char *handler_label,
                                         const FlatValue *args, size_t arg_count,
                                         FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                                         FlatFileTable *source_files,
                                         const FlatEventSubscriptionOptions *options,
                                         uint64_t *out_subscription_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    int topic_rc;
    if (!runtime || !bc || !out_subscription_id || !options) return -1;
    if (source_kind && strcmp(source_kind, FLAT_RUNTIME_TOPIC_KIND) == 0) {
        topic_rc = flat_runtime_topic_validate_subscribe(runtime, source_id, event_name);
        if (topic_rc != FLAT_RUNTIME_TOPIC_OK) return -20 - topic_rc;
    }
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING ||
        runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    {
        int rc = flat_runtime_event_subscribe_handler_config(runtime, source_id, source_kind,
            event_name, bc, handler_label, args, arg_count, source_coll, source_pool,
            source_files, options, out_subscription_id);
        if (rc <= -100) return -20 - FLAT_RUNTIME_TOPIC_BROKER_STATUS(rc);
        return rc;
    }
}

static int runtime_task_native_topic_create(void *user, uint64_t task_id, uint64_t *out_topic_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_topic_id)
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_topic_create(runtime, out_topic_id);
}

static int runtime_task_native_topic_create_event(void *user, uint64_t task_id, uint64_t topic_id,
                                                  const char *event_name) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id))
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_topic_create_event(runtime, topic_id, event_name);
}

static int runtime_task_native_topic_emit(void *user, uint64_t task_id, uint64_t topic_id,
                                          const char *event_name, const FlatValue *value,
                                          FlatCollectionPool *source_coll,
                                          FlatStringPool *source_pool, FlatFileTable *source_files) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !value)
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_topic_emit(runtime, topic_id, event_name, value, source_coll, source_pool,
                                   source_files);
}

static int runtime_task_native_event_publish(void *user, uint64_t task_id, uint64_t source_id,
                                             const char *source_kind, const char *event_name,
                                             const FlatValue *value,
                                             FlatCollectionPool *source_coll,
                                             FlatStringPool *source_pool,
                                             FlatFileTable *source_files) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !source_id || !source_kind ||
        !event_name || !value || !source_coll || !source_pool)
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_event_publish(runtime, source_id, source_kind, event_name,
                                      value, source_coll, source_pool, source_files);
}

static int runtime_task_native_topic_close_event(void *user, uint64_t task_id, uint64_t topic_id,
                                                 const char *event_name) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id))
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_topic_close_event(runtime, topic_id, event_name);
}

static int runtime_task_native_topic_close_topic(void *user, uint64_t task_id, uint64_t topic_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id))
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    return flat_runtime_topic_close_topic(runtime, topic_id);
}

static int runtime_task_native_topic_resource_state(void *user, uint64_t topic_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    return flat_runtime_topic_resource_state(runtime, topic_id);
}

static int runtime_task_native_stop_for(void *user, uint64_t parent_id,
                                        uint64_t subscription_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    if (!runtime || !subscription_id) return -1;
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    return flat_runtime_event_unsubscribe(runtime, subscription_id);
}

static int runtime_task_native_cancel_for(void *user, uint64_t parent_id,
                                          uint64_t subscription_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    if (!runtime || !subscription_id) return -1;
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    return flat_runtime_event_cancel(runtime, subscription_id);
}

static int runtime_task_native_cancel_task(void *user, uint64_t parent_id, uint64_t target_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    int rc;
    if (!runtime || !target_id) return -1;
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    rc = flat_runtime_task_cancel_request(runtime, target_id);
    return rc < 0 ? -1 : 0; /* already-terminal targets are an idempotent success */
}

static int runtime_task_native_is_cancelled(void *user, uint64_t task_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    int cancelled = 1;
    if (!runtime || !task_id) return 1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (task) cancelled = task->cancel_requested ||
        runtime->lifecycle == FLAT_RUNTIME_CANCELLING ||
        runtime->lifecycle == FLAT_RUNTIME_STOPPED;
    runtime_unlock(runtime);
    return cancelled;
}

static int runtime_task_native_shutdown(void *user, uint64_t parent_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *parent;
    if (!runtime) return -1;
    runtime_lock(runtime);
    parent = runtime_find_task(runtime, parent_id);
    if (!parent || parent->cleanup_owned || parent->state != FLAT_TASK_RUNNING ||
        runtime->lifecycle == FLAT_RUNTIME_CANCELLING ||
        runtime->lifecycle == FLAT_RUNTIME_STOPPED) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0)
        return -1;
    /* Explicit application shutdown also closes every event admission source.
     * Active handler tasks are allowed to finish; queued, undispatched events
     * are discarded by the existing cancellation reaper. */
    return runtime_event_cancel_all(runtime);
}

static int runtime_task_native_wait(void *user, uint64_t waiter_id, uint64_t target_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *waiter;
    FlatTaskRecord *target;
    if (!runtime || waiter_id == 0 || target_id == 0 || waiter_id == target_id) return -1;
    runtime_lock(runtime);
    waiter = runtime_find_task(runtime, waiter_id);
    target = runtime_find_task(runtime, target_id);
    if (!waiter || !target || waiter->cleanup_owned ||
        (target->cleanup_owned && !target->cancel_requested) ||
        waiter->state != FLAT_TASK_RUNNING ||
        runtime_task_owns_channel_transaction(runtime, waiter_id) ||
        runtime_wait_would_cycle(runtime, waiter_id, target_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (target->state == FLAT_TASK_COMPLETED || target->state == FLAT_TASK_FAILED ||
        target->state == FLAT_TASK_CANCELLED) {
        runtime_unlock(runtime);
        return 0;
    }
    waiter->waiting_on = target_id;
    waiter->waiting_channel_id = 0;
    waiter->waiting_mutex_id = 0;
    waiter->timer_waiting = 0;
    waiter->wake_at_ms = 0;
    RUNTIME_TASK_SET_STATE(waiter, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, waiter);
    runtime_unlock(runtime);
    return 1;
}

static int runtime_task_native_event_wait(void *user, uint64_t task_id,
                                          uint64_t subscription_id, int wait_kind,
                                          uint64_t target, uint64_t idle_ms,
                                          uint64_t timeout_ms) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    FlatRuntimeEventSubscription *sub;
    FlatMqState mq_state;
    uint64_t now, wake_at = 0;
    int condition_met = 0;
    int rc = -1;
    if (!runtime || !task_id || !subscription_id ||
        wait_kind < FLAT_TASK_EVENT_WAIT_STARTED || wait_kind > FLAT_TASK_EVENT_WAIT_IDLE)
        return -1;
    now = runtime_monotonic_ms();
    if (!now) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == subscription_id) break;
    if (!task || !sub || !sub->handler_bc || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        runtime_task_owns_channel_transaction(runtime, task_id) ||
        (task->event_handler_accounted && task->event_subscription_id == subscription_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (task->waiting_event_subscription_id == 0) {
        task->waiting_event_subscription_id = subscription_id;
        task->waiting_event_kind = wait_kind;
        task->waiting_event_target = target;
        task->waiting_event_idle_ms = idle_ms;
        /* MQ messages become subscription deliveries when the subscription
         * claims them, not merely when they are present in the independent MQ
         * queue. waitForAll therefore snapshots only claimed deliveries. */
        task->waiting_event_watermark = wait_kind == FLAT_TASK_EVENT_WAIT_ALL
            ? sub->accepted_sequence : 0;
        if (timeout_ms) {
            if (timeout_ms > UINT64_MAX - now) {
                runtime_event_wait_clear_locked(sub, task);
                runtime_unlock(runtime);
                return -1;
            }
            task->waiting_event_deadline_ms = now + timeout_ms;
        }
        sub->waiter_count++;
    } else if (task->waiting_event_subscription_id != subscription_id ||
               task->waiting_event_kind != wait_kind ||
               task->waiting_event_target != target ||
               task->waiting_event_idle_ms != idle_ms) {
        runtime_unlock(runtime);
        return -1;
    }

    runtime_event_advance_settled_locked(runtime, sub);
    switch (wait_kind) {
    case FLAT_TASK_EVENT_WAIT_STARTED:
        condition_met = sub->started_count >= target;
        break;
    case FLAT_TASK_EVENT_WAIT_COMPLETED:
        condition_met = sub->completed_count >= target;
        break;
    case FLAT_TASK_EVENT_WAIT_ALL:
        condition_met = sub->settled_through >= task->waiting_event_watermark;
        break;
    case FLAT_TASK_EVENT_WAIT_IDLE: {
        int pending = sub->queued != 0 || sub->active_handlers != 0 ||
                      sub->dispatching || sub->handler_dispatching;
        if (!pending && !sub->cancel_requested &&
            strcmp(sub->source_kind, "mq") == 0 &&
            strcmp(sub->event_name, "message") == 0) {
            FlatRuntimeMqEntry *entry = runtime_mq_find_locked(runtime, sub->source_id);
            if (entry && flat_mq_state(entry->queue, &mq_state) == 0 &&
                (mq_state.ready || mq_state.delayed || mq_state.in_flight)) pending = 1;
        }
        if (!pending) {
            uint64_t quiet_deadline = sub->last_activity_ms;
            if (idle_ms > UINT64_MAX - quiet_deadline) {
                runtime_event_wait_clear_locked(sub, task);
                runtime_unlock(runtime);
                return -1;
            }
            quiet_deadline += idle_ms;
            if (now >= quiet_deadline) condition_met = 1;
            else wake_at = quiet_deadline;
        }
        break;
    }
    default:
        break;
    }
    if (condition_met) {
        if (wait_kind == FLAT_TASK_EVENT_WAIT_ALL)
            RUNTIME_UIBASH_DBG("event_wait settled task=%llu sub=%llu accepted=%llu settled=%llu active=%u queued=%u\n",
                               (unsigned long long)task_id, (unsigned long long)subscription_id,
                               (unsigned long long)sub->accepted_sequence,
                               (unsigned long long)sub->settled_through,
                               (unsigned)sub->active_handlers, (unsigned)sub->queued);
        runtime_event_wait_clear_locked(sub, task);
        runtime_unlock(runtime);
        return 0;
    }
    if ((wait_kind == FLAT_TASK_EVENT_WAIT_STARTED ||
         wait_kind == FLAT_TASK_EVENT_WAIT_COMPLETED) && sub->cancel_requested &&
        sub->active_handlers == 0 && sub->queued == 0 &&
        !sub->dispatching && !sub->handler_dispatching) {
        runtime_event_wait_clear_locked(sub, task);
        runtime_unlock(runtime);
        return 2;
    }
    if (task->waiting_event_deadline_ms) {
        if (now >= task->waiting_event_deadline_ms) {
            runtime_event_wait_clear_locked(sub, task);
            runtime_unlock(runtime);
            return 2;
        }
        if (!wake_at || task->waiting_event_deadline_ms < wake_at)
            wake_at = task->waiting_event_deadline_ms;
    }
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    if (wake_at) {
        task->timer_waiting = 1;
        task->wake_at_ms = wake_at;
    } else {
        task->timer_waiting = 0;
        task->wake_at_ms = 0;
    }
    if (wait_kind == FLAT_TASK_EVENT_WAIT_ALL)
        RUNTIME_UIBASH_DBG("event_wait pending task=%llu sub=%llu accepted=%llu settled=%llu active=%u queued=%u dispatching=%u handler_dispatching=%u watermark=%llu\n",
                           (unsigned long long)task_id, (unsigned long long)subscription_id,
                           (unsigned long long)sub->accepted_sequence,
                           (unsigned long long)sub->settled_through,
                           (unsigned)sub->active_handlers, (unsigned)sub->queued,
                           (unsigned)sub->dispatching, (unsigned)sub->handler_dispatching,
                           (unsigned long long)task->waiting_event_watermark);
    if (wait_kind == FLAT_TASK_EVENT_WAIT_ALL && runtime_uibash_debug_enabled()) {
        FlatTaskRecord *handler;
        for (handler = runtime->tasks; handler; handler = handler->next) {
            if (!handler->event_handler_accounted ||
                handler->event_subscription_id != subscription_id) continue;
            RUNTIME_UIBASH_DBG(
                    "handler task=%llu state=%d started=%d accounted=%d seq=%llu cleanup=%d cancel=%d waiting_on=%llu channel=%llu mutex=%llu timer=%d wake_at=%llu event_wait_sub=%llu event_wait_kind=%d event_wait_watermark=%llu\n",
                    (unsigned long long)handler->id, (int)handler->state,
                    handler->event_handler_started, handler->event_handler_accounted,
                    (unsigned long long)handler->event_delivery_sequence,
                    handler->cleanup_owned, handler->cancel_requested,
                    (unsigned long long)handler->waiting_on,
                    (unsigned long long)handler->waiting_channel_id,
                    (unsigned long long)handler->waiting_mutex_id,
                    handler->timer_waiting,
                    (unsigned long long)handler->wake_at_ms,
                    (unsigned long long)handler->waiting_event_subscription_id,
                    handler->waiting_event_kind,
                    (unsigned long long)handler->waiting_event_watermark);
        }
    }
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    rc = 1;
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_dblm_wait_register(void *user, uint64_t task_id,
                                                  uint64_t source_id,
                                                  const FlatTaskDblmResizeSnapshot *initial,
                                                  uint64_t timeout_ms,
                                                  FlatTaskDblmResizeSnapshot *out_completed) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    uint64_t now, deadline = 0;
    if (!runtime || !task_id || !source_id || !initial || !initial->resize_id ||
        strcmp(initial->status, "started") != 0 || !out_completed) return -1;
    now = runtime_monotonic_ms();
    if (!now || (timeout_ms && timeout_ms > UINT64_MAX - now)) return -1;
    if (timeout_ms) deadline = now + timeout_ms;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        task->waiting_dblm_source_id ||
        runtime_task_owns_channel_transaction(runtime, task_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (runtime_dblm_completion_find_locked(runtime, source_id, initial->resize_id,
                                             out_completed)) {
        runtime_unlock(runtime);
        return 2;
    }
    task->waiting_dblm_source_id = source_id;
    task->waiting_dblm_resize_id = initial->resize_id;
    task->waiting_dblm_deadline_ms = deadline;
    task->waiting_dblm_signalled = 0;
    task->waiting_dblm_snapshot = *initial;
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->timer_waiting = deadline != 0;
    task->wake_at_ms = deadline;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

static int runtime_task_native_dblm_wait_take(void *user, uint64_t task_id,
                                              FlatTaskDblmResizeSnapshot *out_result) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    uint64_t now;
    int available = 0;
    if (!runtime || !task_id || !out_result) return -1;
    now = runtime_monotonic_ms();
    if (!now) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    if (!task->waiting_dblm_source_id) {
        runtime_unlock(runtime);
        return 0;
    }
    if (task->waiting_dblm_signalled) {
        *out_result = task->waiting_dblm_snapshot;
        available = 1;
    } else if (task->waiting_dblm_deadline_ms &&
               now >= task->waiting_dblm_deadline_ms) {
        *out_result = task->waiting_dblm_snapshot;
        snprintf(out_result->status, sizeof out_result->status, "timeout");
        out_result->err_msg[0] = '\0';
        available = 1;
    }
    /* A task may have been woken by an unrelated scheduler condition. Drop
     * the stale descriptor and let the native instruction inspect/re-register. */
    runtime_dblm_wait_clear_locked(task);
    runtime_unlock(runtime);
    return available;
}

static int runtime_task_native_dblm_wait_signal(void *user, uint64_t source_id,
                                                const FlatTaskDblmResizeSnapshot *terminal) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime || !source_id || !terminal || !terminal->resize_id ||
        (strcmp(terminal->status, "finished") != 0 &&
         strcmp(terminal->status, "error") != 0)) return -1;
    runtime_lock(runtime);
    runtime_dblm_wake_waiters_locked(runtime, source_id, terminal);
    runtime_unlock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;
}

static int runtime_task_native_sleep(void *user, uint64_t task_id, uint64_t delay_ms) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    uint64_t now;
    if (!runtime || task_id == 0) return -1;
    now = runtime_monotonic_ms();
    if (now == 0 || delay_ms > UINT64_MAX - now) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        runtime_task_owns_channel_transaction(runtime, task_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->wake_at_ms = now + delay_ms;
    task->timer_waiting = 1;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

static int runtime_task_native_state(void *user, uint64_t task_id, int *out_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    if (!runtime || !out_state) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task) { runtime_unlock(runtime); return -1; }
    *out_state = (int)task->state;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_result(void *user, uint64_t task_id,
                                      FlatVmResult *out_result, int *out_task_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    if (!runtime || !out_result || !out_task_state) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned ||
        (task->state != FLAT_TASK_COMPLETED && task->state != FLAT_TASK_FAILED &&
         task->state != FLAT_TASK_CANCELLED)) {
        runtime_unlock(runtime);
        return -1;
    }
    *out_result = task->result;
    *out_task_state = (int)task->state;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_is_running(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatTaskRecord *task;
    int running;
    if (!runtime || task_id == 0) return 0;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    running = task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING;
    runtime_unlock(runtime);
    return running;
}

static void runtime_task_mq_delivery_adjust(FlatRuntime *runtime, FlatTaskId task_id, int delta) {
    FlatTaskRecord *task;
    if (!runtime || !task_id || !delta) return;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (task) {
        if (delta > 0) task->mq_owned_delivery_count += (size_t)delta;
        else if (task->mq_owned_delivery_count >= (size_t)(-delta))
            task->mq_owned_delivery_count -= (size_t)(-delta);
        else task->mq_owned_delivery_count = 0;
    }
    runtime_unlock(runtime);
}

static int runtime_task_native_mq_create(void *user, uint64_t task_id, size_t capacity, uint64_t *out_queue_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_queue_id) return -1;
    FlatValue handle_value;
    if (flat_runtime_mq_create(runtime, capacity, out_queue_id) != 0) return -1;
    if (*out_queue_id > UINT64_C(9007199254740991)) {
        (void)flat_runtime_mq_close(runtime, *out_queue_id);
        *out_queue_id = 0;
        return -1;
    }
    memset(&handle_value, 0, sizeof handle_value);
    flat_value_set_number(&handle_value, (double)*out_queue_id);
    if (runtime_register_task_mq_refs(runtime, task_id, &handle_value, 1) != 0) {
        (void)flat_runtime_mq_close(runtime, *out_queue_id);
        *out_queue_id = 0;
        return -1;
    }
    return 0;
}
static int runtime_task_native_mq_try_send(void *user, uint64_t task_id, uint64_t queue_id, const FlatValue *payload, FlatCollectionPool *source_coll, FlatStringPool *source_pool, FlatFileTable *source_files) {
    FlatRuntime *runtime = (FlatRuntime *)user; uint64_t message_id = 0;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_try_send(runtime, queue_id, task_id, payload, source_coll, source_pool, source_files, &message_id);
}
static int runtime_task_native_mq_send(void *user, uint64_t task_id, uint64_t queue_id,
                                       const FlatValue *payload, FlatCollectionPool *source_coll,
                                       FlatStringPool *source_pool, FlatFileTable *source_files) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    uint64_t message_id = 0;
    int rc;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    for (;;) {
        rc = flat_runtime_mq_send(runtime, queue_id, task_id, payload, source_coll, source_pool,
                                  source_files, &message_id);
        if (rc != 1) return rc;
        rc = runtime_task_wait_mq(runtime, task_id, queue_id, 1);
        if (rc != 0) return rc;
        /* The queue changed between the failed send and waiter registration. */
    }
}
static int runtime_task_native_mq_try_receive(void *user, uint64_t task_id, uint64_t queue_id,
                                              FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                              FlatFileTable *destination_files, uint64_t *out_message_id,
                                              FlatValue *out_payload) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    int rc;
    if (!runtime_task_is_running(runtime, task_id) || !out_message_id || !out_payload) return -1;
    rc = flat_runtime_mq_try_receive(runtime, queue_id, task_id, destination_coll, destination_pool,
                                     destination_files, out_message_id, out_payload);
    if (rc == 0) runtime_task_mq_delivery_adjust(runtime, task_id, 1);
    return rc;
}
static int runtime_task_native_mq_receive(void *user, uint64_t task_id, uint64_t queue_id,
                                          FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                          FlatFileTable *destination_files, uint64_t *out_message_id,
                                          FlatValue *out_payload) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    int rc;
    if (!runtime_task_is_running(runtime, task_id) || !out_message_id || !out_payload) return -1;
    for (;;) {
        rc = flat_runtime_mq_receive(runtime, queue_id, task_id, destination_coll, destination_pool,
                                     destination_files, out_message_id, out_payload);
        if (rc != 1) {
            if (rc == 0) runtime_task_mq_delivery_adjust(runtime, task_id, 1);
            return rc;
        }
        rc = runtime_task_wait_mq(runtime, task_id, queue_id, 2);
        if (rc != 0) return rc;
        /* A message arrived between the empty receive and waiter registration. */
    }
}
static int runtime_task_native_mq_receive_until(void *user, uint64_t task_id,
        uint64_t queue_id, uint64_t timeout_ms, FlatCollectionPool *destination_coll,
        FlatStringPool *destination_pool, FlatFileTable *destination_files,
        uint64_t *out_message_id, FlatValue *out_payload) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    int rc;
    if (!runtime_task_is_running(runtime, task_id) || !out_message_id || !out_payload)
        return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task) { runtime_unlock(runtime); return -1; }
    if (task->mq_receive_timed_out) {
        task->mq_receive_timed_out = 0;
        task->mq_receive_deadline_ms = 0;
        runtime_unlock(runtime);
        return 2;
    }
    runtime_unlock(runtime);
    for (;;) {
        FlatRuntimeMqEntry *entry;
        uint64_t now_ms = runtime_monotonic_ms();
        runtime_lock(runtime);
        task = runtime_find_task(runtime, task_id);
        entry = runtime_mq_find_locked(runtime, queue_id);
        if (!task || !entry || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) {
            runtime_unlock(runtime);
            return -1;
        }
        if (task->mq_receive_timed_out ||
            (task->mq_receive_deadline_ms && now_ms &&
             task->mq_receive_deadline_ms <= now_ms)) {
            task->waiting_mq_queue_id = 0;
            task->waiting_mq_order = 0;
            task->waiting_mq_send = 0;
            task->mq_receive_deadline_ms = 0;
            task->mq_receive_timed_out = 0;
            runtime_unlock(runtime);
            return 2;
        }
        /* Claim and deadline check share scheduler_mutex with sender wakeups. */
        rc = flat_mq_receive(entry->queue, task_id, destination_coll,
                             destination_pool, destination_files,
                             out_message_id, out_payload);
        if (rc == 0) task->mq_receive_deadline_ms = 0;
        runtime_unlock(runtime);
        if (rc != 1) {
            if (rc == 0) runtime_task_mq_delivery_adjust(runtime, task_id, 1);
            return rc;
        }
        rc = runtime_task_wait_mq_until(runtime, task_id, queue_id, timeout_ms);
        if (rc == 0) continue;
        if (rc == 2) {
            /* Immediate deadline expiry is returned in this invocation; do
             * not leave the scheduler-wakeup marker for the next receive. */
            runtime_lock(runtime);
            task = runtime_find_task(runtime, task_id);
            if (task) {
                task->mq_receive_timed_out = 0;
                task->mq_receive_deadline_ms = 0;
            }
            runtime_unlock(runtime);
        }
        /* The native wrapper must yield and retry only after scheduler wake. */
        return rc;
    }
}

static int runtime_task_native_mq_ack(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    int rc;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    rc = flat_runtime_mq_ack(runtime, queue_id, message_id, task_id);
    if (rc == 0) runtime_task_mq_delivery_adjust(runtime, task_id, -1);
    return rc;
}
static int runtime_task_native_mq_nack(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, int requeue) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    int rc;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    rc = flat_runtime_mq_nack(runtime, queue_id, message_id, task_id, requeue);
    if (rc == 0) runtime_task_mq_delivery_adjust(runtime, task_id, -1);
    return rc;
}
static int runtime_task_native_mq_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_count(runtime, queue_id, out_count);
}
static int runtime_task_native_mq_drop(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_dropped) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_drop(runtime, queue_id, out_dropped);
}
static int runtime_task_native_mq_state(void *user, uint64_t task_id, uint64_t queue_id, FlatMqState *out_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_state) return -1;
    return flat_runtime_mq_state(runtime, queue_id, out_state);
}
static int runtime_task_native_mq_consumer_stats(void *user, uint64_t task_id, uint64_t queue_id,
                                                 uint64_t consumer_id, FlatMqConsumerStats *out_stats) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_stats) return -1;
    return flat_runtime_mq_consumer_stats(runtime, queue_id, consumer_id, out_stats);
}
static int runtime_task_native_mq_retry_stats(void *user, uint64_t task_id, uint64_t queue_id, FlatMqRetryStats *out_stats) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_stats) return -1;
    return flat_runtime_mq_retry_stats(runtime, queue_id, out_stats);
}
static int runtime_task_native_mq_dlq_stats(void *user, uint64_t task_id, uint64_t queue_id, FlatMqDlqStats *out_stats) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_stats) return -1;
    return flat_runtime_mq_dlq_stats(runtime, queue_id, out_stats);
}
static int runtime_task_native_mq_send_lock(void *user, uint64_t task_id, uint64_t queue_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_send_lock(runtime, queue_id, task_id);
}
static int runtime_task_native_mq_send_unlock(void *user, uint64_t task_id, uint64_t queue_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_send_unlock(runtime, queue_id, task_id);
}
static int runtime_task_native_mq_close(void *user, uint64_t task_id, uint64_t queue_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return runtime_task_native_mq_close_owned(runtime, task_id, queue_id);
}
static int runtime_task_native_mq_no_reply_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_no_reply_count(runtime, queue_id, out_count);
}
static int runtime_task_native_mq_get_no_reply(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_get_no_reply(runtime, queue_id, index, out_info);
}
static int runtime_task_native_mq_get_by_id(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, FlatValue *out_payload) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_get_by_id(runtime, queue_id, message_id, destination_coll, destination_pool, destination_files, out_payload);
}
static int runtime_task_native_mq_requeue(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_requeue(runtime, queue_id, message_id);
}
static int runtime_task_native_mq_discard(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_discard(runtime, queue_id, message_id);
}
static int runtime_task_native_mq_set_retry_policy(void *user, uint64_t task_id, uint64_t queue_id, uint64_t max_attempts, uint64_t retry_delay_ms, uint64_t backoff, uint64_t max_retry_delay_ms) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_set_retry_policy_ex(runtime, queue_id, max_attempts, retry_delay_ms, backoff, max_retry_delay_ms);
}
static int runtime_task_native_mq_set_dead_letter_queue(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t dead_letter_queue_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_set_dead_letter_queue(runtime, source_queue_id, dead_letter_queue_id);
}
static int runtime_task_native_mq_dead_letter(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t message_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_dead_letter(runtime, source_queue_id, message_id);
}
static int runtime_task_native_mq_dlq_count(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_dlq_count(runtime, queue_id, out_count);
}
static int runtime_task_native_mq_get_dlq(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_get_dlq(runtime, queue_id, index, out_info);
}
static int runtime_task_native_mq_get_dlq_by_id(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, FlatValue *out_payload) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_get_dlq_by_id(runtime, queue_id, message_id, destination_coll, destination_pool, destination_files, out_payload);
}
static int runtime_task_native_mq_requeue_from_dlq(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id, uint64_t destination_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_requeue_from_dlq(runtime, dlq_id, message_id, destination_id);
}
static int runtime_task_native_mq_discard_dlq(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_mq_discard_dlq(runtime, dlq_id, message_id);
}

static int runtime_task_native_channel_create(void *user, uint64_t task_id,
                                              uint64_t *out_channel_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id) || !out_channel_id) return -1;
    if (runtime_channel_create_owned(runtime, task_id, out_channel_id) != 0) return -1;
    /* FlatL NUMBER handles must remain exactly representable as IEEE-754 integers. */
    if (*out_channel_id > UINT64_C(9007199254740991)) {
        (void)flat_runtime_channel_destroy(runtime, *out_channel_id);
        *out_channel_id = 0;
        return -1;
    }
    return 0;
}

static int runtime_task_native_channel_set(void *user, uint64_t task_id, uint64_t channel_id,
                                           const char *name, const FlatValue *value,
                                           FlatCollectionPool *source_coll,
                                           FlatStringPool *source_pool,
                                           FlatFileTable *source_files) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    int rc;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    rc = flat_runtime_channel_set(runtime, channel_id, task_id, name, value,
                                  source_coll, source_pool, source_files);
    if (rc == -2) {
        int wait_rc = runtime_task_wait_channel(runtime, task_id, channel_id);
        if (wait_rc == 1) {
            runtime_log_channel(task_id, channel_id, "set", name, runtime_value_type_name(value),
                                "waiting", "transaction-owned");
            return 1;
        }
        if (wait_rc == 0)
            rc = flat_runtime_channel_set(runtime, channel_id, task_id, name, value,
                                          source_coll, source_pool, source_files);
        else return -1;
    }
    return rc;
}

static int runtime_task_native_channel_var(void *user, uint64_t task_id, uint64_t channel_id,
                                           const char *name,
                                           FlatCollectionPool *destination_coll,
                                           FlatStringPool *destination_pool,
                                           FlatFileTable *destination_files,
                                           FlatValue *out_value) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatChannel *channel;
    int rc;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    channel = runtime_channel_acquire_for_owner(runtime, channel_id, task_id);
    if (!channel) return -1;
    rc = flat_channel_var_unretained(channel, task_id, name, destination_coll,
                                     destination_pool, destination_files, out_value);
    flat_channel_unlock(channel);
    if (rc == -2) {
        int wait_rc = runtime_task_wait_channel(runtime, task_id, channel_id);
        if (wait_rc == 1) {
            runtime_log_channel(task_id, channel_id, "var", name, NULL,
                                "waiting", "transaction-owned");
            return 1;
        }
        if (wait_rc == 0) {
            channel = runtime_channel_acquire_for_owner(runtime, channel_id, task_id);
            if (!channel) return -1;
            rc = flat_channel_var_unretained(channel, task_id, name, destination_coll,
                                             destination_pool, destination_files, out_value);
            flat_channel_unlock(channel);
        } else return -1;
    }
    runtime_log_channel(task_id, channel_id, "var", name,
                        rc == 0 ? runtime_value_type_name(out_value) : NULL,
                        rc == 0 ? "read" : "rejected",
                        rc == -2 ? "transaction-owned" : (rc ? "missing-or-copy-failed" : NULL));
    return rc;
}

static int runtime_task_native_channel_lock(void *user, uint64_t task_id, uint64_t channel_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_channel_lock(runtime, channel_id, task_id);
}

static int runtime_task_native_channel_unlock(void *user, uint64_t task_id, uint64_t channel_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_channel_unlock(runtime, channel_id, task_id);
}

static int runtime_task_native_channel_revert(void *user, uint64_t task_id, uint64_t channel_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return flat_runtime_channel_revert(runtime, channel_id, task_id);
}

static int runtime_task_native_channel_destroy(void *user, uint64_t task_id, uint64_t channel_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_running(runtime, task_id)) return -1;
    return runtime_channel_destroy_owned(runtime, channel_id, task_id);
}


/* Public sync.mx handles are runtime-owned. All state transitions, waiter
 * ordering and task references are protected by scheduler_mutex. */
static FlatRuntimeMutex *runtime_find_mutex_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeMutex *mutex;
    for (mutex = runtime ? runtime->mutexes : NULL; mutex; mutex = mutex->next)
        if (mutex->id == id) return mutex;
    return NULL;
}

static int runtime_mutex_add_user_locked(FlatRuntimeMutex *mutex, FlatTaskId task_id) {
    FlatRuntimeMutexRef *ref;
    if (!mutex || task_id == 0) return -1;
    for (ref = mutex->users; ref; ref = ref->next)
        if (ref->task_id == task_id) return 0;
    ref = (FlatRuntimeMutexRef *)calloc(1, sizeof *ref);
    if (!ref) return -1;
    ref->task_id = task_id;
    ref->next = mutex->users;
    mutex->users = ref;
    return 0;
}

static void runtime_release_task_mutex_refs_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatRuntimeMutex *mutex;
    if (!runtime || task_id == 0) return;
    for (mutex = runtime->mutexes; mutex; mutex = mutex->next) {
        FlatRuntimeMutexRef **link = &mutex->users;
        while (*link) {
            FlatRuntimeMutexRef *ref = *link;
            if (ref->task_id == task_id) {
                *link = ref->next;
                free(ref);
            } else link = &ref->next;
        }
    }
}

static int runtime_register_task_mutex_refs(FlatRuntime *runtime, FlatTaskId task_id,
                                            const FlatValue *args, size_t arg_count) {
    size_t i;
    int rc = 0;
    if (!runtime || task_id == 0 || (!args && arg_count)) return -1;
    runtime_lock(runtime);
    for (i = 0; i < arg_count; ++i) {
        if (args[i].tag == VAL_NUMBER) {
            double number = flat_number_as_f64(&args[i]);
            if (isfinite(number) && number >= 1.0 && number <= 9007199254740991.0 &&
                floor(number) == number) {
                FlatRuntimeMutex *mutex = runtime_find_mutex_locked(runtime, (uint64_t)number);
                if (mutex && runtime_mutex_add_user_locked(mutex, task_id) != 0) {
                    rc = -1;
                    break;
                }
            }
        }
    }
    if (rc != 0) runtime_release_task_mutex_refs_locked(runtime, task_id);
    runtime_unlock(runtime);
    return rc;
}

static int runtime_mutex_waiter_remove_locked(FlatRuntimeMutex *mutex, FlatTaskId task_id) {
    FlatRuntimeMutexWaiter **link;
    FlatRuntimeMutexWaiter *previous = NULL;
    if (!mutex || task_id == 0) return 0;
    for (link = &mutex->waiters_head; *link; ) {
        FlatRuntimeMutexWaiter *waiter = *link;
        if (waiter->task_id == task_id) {
            *link = waiter->next;
            if (mutex->waiters_tail == waiter) mutex->waiters_tail = previous;
            free(waiter);
            return 1;
        }
        previous = *link;
        link = &waiter->next;
    }
    return 0;
}

/* Caller holds scheduler_mutex. Direct handoff prevents barging. */
static int runtime_mutex_wake_next_locked(FlatRuntime *runtime, FlatRuntimeMutex *mutex) {
    if (!runtime || !mutex || mutex->owner_id != 0) return -1;
    while (mutex->waiters_head) {
        FlatRuntimeMutexWaiter *waiter = mutex->waiters_head;
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        mutex->waiters_head = waiter->next;
        if (!mutex->waiters_head) mutex->waiters_tail = NULL;
        free(waiter);
        if (!task || task->cleanup_owned || task->cancel_requested ||
            task->state != FLAT_TASK_WAITING || task->waiting_mutex_id != mutex->id) {
            if (task && task->waiting_mutex_id == mutex->id) {
                task->waiting_mutex_id = 0;
                task->waiting_on = 0;
            }
            continue;
        }
        mutex->owner_id = task->id;
        task->waiting_mutex_id = 0;
        task->waiting_on = 0;
        task->waiting_channel_id = 0;
        task->mutex_handoff_id = mutex->id;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        (void)runtime_dispatch_wake_locked(runtime, task);
        return 1;
    }
    return 0;
}

static FlatRuntimeNamedLock *runtime_find_named_lock_locked(FlatRuntime *runtime,
                                                               const char *name) {
    FlatRuntimeNamedLock *lock;
    for (lock = runtime ? runtime->named_locks : NULL; lock; lock = lock->next)
        if (strcmp(lock->name, name) == 0) return lock;
    return NULL;
}

static void runtime_named_lock_free(FlatRuntimeNamedLock *lock) {
    if (!lock) return;
    while (lock->waiters_head) {
        FlatRuntimeMutexWaiter *waiter = lock->waiters_head;
        lock->waiters_head = waiter->next;
        free(waiter);
    }
    free(lock->name);
    free(lock);
}

static void runtime_named_lock_remove_if_idle_locked(FlatRuntime *runtime,
                                                      FlatRuntimeNamedLock *lock) {
    FlatRuntimeNamedLock **link;
    if (!runtime || !lock || lock->owner_id != 0 || lock->waiters_head) return;
    for (link = &runtime->named_locks; *link && *link != lock; link = &(*link)->next) { }
    if (*link == lock) {
        *link = lock->next;
        if (runtime->named_lock_count) runtime->named_lock_count--;
        runtime_named_lock_free(lock);
    }
}

static int runtime_named_lock_waiter_remove_locked(FlatRuntimeNamedLock *lock,
                                                   FlatTaskId task_id) {
    FlatRuntimeMutexWaiter **link;
    FlatRuntimeMutexWaiter *previous = NULL;
    if (!lock || task_id == 0) return 0;
    for (link = &lock->waiters_head; *link; ) {
        FlatRuntimeMutexWaiter *waiter = *link;
        if (waiter->task_id == task_id) {
            *link = waiter->next;
            if (lock->waiters_tail == waiter) lock->waiters_tail = previous;
            free(waiter);
            return 1;
        }
        previous = waiter;
        link = &waiter->next;
    }
    return 0;
}

/* Caller holds scheduler_mutex. Ownership is handed directly to the oldest
 * valid waiter; the registry entry remains alive while the new owner holds it. */
static int runtime_named_lock_wake_next_locked(FlatRuntime *runtime,
                                               FlatRuntimeNamedLock *lock) {
    if (!runtime || !lock || lock->owner_id != 0) return -1;
    while (lock->waiters_head) {
        FlatRuntimeMutexWaiter *waiter = lock->waiters_head;
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        lock->waiters_head = waiter->next;
        if (!lock->waiters_head) lock->waiters_tail = NULL;
        free(waiter);
        if (!task || task->cleanup_owned || task->cancel_requested ||
            task->state != FLAT_TASK_WAITING || task->waiting_named_lock != lock) {
            if (task && task->waiting_named_lock == lock) {
                task->waiting_named_lock = NULL;
                task->waiting_on = 0;
            }
            continue;
        }
        lock->owner_id = task->id;
        task->waiting_named_lock = NULL;
        task->waiting_on = 0;
        task->waiting_channel_id = 0;
        task->waiting_mutex_id = 0;
        task->named_lock_handoff = lock;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        (void)runtime_dispatch_wake_locked(runtime, task);
        return 1;
    }
    return 0;
}

static void runtime_named_lock_task_cleanup_locked(FlatRuntime *runtime,
                                                   FlatTaskRecord *task) {
    FlatRuntimeNamedLock *lock, *next;
    if (!runtime || !task) return;
    if (task->waiting_named_lock) {
        FlatRuntimeNamedLock *waiting = task->waiting_named_lock;
        (void)runtime_named_lock_waiter_remove_locked(waiting, task->id);
        task->waiting_named_lock = NULL;
        task->waiting_on = 0;
        runtime_named_lock_remove_if_idle_locked(runtime, waiting);
    }
    task->named_lock_handoff = NULL;
    for (lock = runtime->named_locks; lock; lock = next) {
        int woke;
        next = lock->next;
        if (lock->owner_id != task->id) continue;
        lock->owner_id = 0;
        woke = runtime_named_lock_wake_next_locked(runtime, lock);
        if (woke == 0) runtime_named_lock_remove_if_idle_locked(runtime, lock);
    }
}

static int runtime_named_lock_acquire(FlatRuntime *runtime, FlatTaskId task_id,
                                      const char *name, int try_only) {
    FlatRuntimeNamedLock *lock, *created = NULL;
    FlatTaskRecord *task;
    FlatRuntimeMutexWaiter *waiter;
    size_t name_len;
    int rc = -1;
    if (!runtime || task_id == 0 || !name || !name[0]) return -1;
    name_len = strlen(name);
    if (name_len > 255) return -1;
    created = (FlatRuntimeNamedLock *)calloc(1, sizeof *created);
    if (!created) return -1;
    created->name = (char *)malloc(name_len + 1);
    if (!created->name) { free(created); return -1; }
    memcpy(created->name, name, name_len + 1);

    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->cancel_requested ||
        task->state != FLAT_TASK_RUNNING || task->waiting_named_lock) {
        runtime_unlock(runtime);
        runtime_named_lock_free(created);
        return -1;
    }
    lock = runtime_find_named_lock_locked(runtime, name);
    if (!lock) {
        lock = created;
        created = NULL;
        lock->next = runtime->named_locks;
        runtime->named_locks = lock;
        runtime->named_lock_count++;
    }
    if (lock->owner_id == task_id) {
        if (task->named_lock_handoff == lock) {
            task->named_lock_handoff = NULL;
            rc = 0;
        } else rc = -1; /* Named locks are non-reentrant. */
    } else if (lock->owner_id == 0 && !lock->waiters_head) {
        lock->owner_id = task_id;
        rc = 0;
    } else if (try_only) {
        rc = 1; /* Busy is not an error for nlTryLock(). */
    } else if (runtime_task_owns_channel_transaction(runtime, task_id) ||
               runtime_wait_would_cycle(runtime, task_id, lock->owner_id)) {
        rc = -1;
    } else {
        waiter = (FlatRuntimeMutexWaiter *)calloc(1, sizeof *waiter);
        if (waiter) {
            waiter->task_id = task_id;
            if (lock->waiters_tail) lock->waiters_tail->next = waiter;
            else lock->waiters_head = waiter;
            lock->waiters_tail = waiter;
            task->waiting_on = lock->owner_id;
            task->waiting_channel_id = 0;
            task->waiting_mq_queue_id = 0; task->waiting_mq_order = 0; task->waiting_mq_send = 0; task->mq_receive_deadline_ms = 0; task->mq_receive_timed_out = 0;
            task->waiting_mutex_id = 0;
            task->waiting_named_lock = lock;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
            runtime_dispatch_dequeue_locked(runtime, task);
            rc = 2; /* Scheduler wait/retry. */
        }
    }
    if (rc < 0 && lock->owner_id == 0 && !lock->waiters_head)
        runtime_named_lock_remove_if_idle_locked(runtime, lock);
    runtime_unlock(runtime);
    runtime_named_lock_free(created);
    return rc;
}

static int runtime_task_native_sync_nl_lock(void *user, uint64_t task_id,
                                            const char *name) {
    return runtime_named_lock_acquire((FlatRuntime *)user, task_id, name, 0);
}

static int runtime_task_native_sync_nl_try_lock(void *user, uint64_t task_id,
                                                const char *name) {
    return runtime_named_lock_acquire((FlatRuntime *)user, task_id, name, 1);
}

static int runtime_task_native_sync_nl_unlock(void *user, uint64_t task_id,
                                              const char *name) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeNamedLock *lock;
    FlatTaskRecord *task;
    int woke;
    if (!runtime || task_id == 0 || !name || !name[0]) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    lock = runtime_find_named_lock_locked(runtime, name);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        !lock || lock->owner_id != task_id) {
        runtime_unlock(runtime);
        return -1;
    }
    lock->owner_id = 0;
    if (task->named_lock_handoff == lock) task->named_lock_handoff = NULL;
    woke = runtime_named_lock_wake_next_locked(runtime, lock);
    if (woke == 0) runtime_named_lock_remove_if_idle_locked(runtime, lock);
    runtime_unlock(runtime);
    return 0;
}

/* A task that exits while owning a mutex makes the protected state suspect.
 * The next FIFO waiter receives ownership but must explicitly recover it. */
/* Resource Locks are runtime-owned handles. Each request is an atomic set of
 * (namespace, typed key) identities. Waiters retain their copied request so
 * ownership can be handed off without allocating on the unlock path. */
/* Phase II / Archive 555: runtime-backed RWLock lifecycle and uncontended
 * acquisition. Contended blocking acquisition is added with scheduler handoff
 * in the next implementation step. */
static FlatRuntimeRWLock *runtime_find_rw_lock_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeRWLock *lock;
    for (lock = runtime ? runtime->rw_locks : NULL; lock; lock = lock->next)
        if (lock->id == id) return lock;
    return NULL;
}

static int runtime_rw_add_user_locked(FlatRuntimeRWLock *lock, FlatTaskId task_id) {
    FlatRuntimeRWLockRef *ref;
    for (ref = lock ? lock->users : NULL; ref; ref = ref->next)
        if (ref->task_id == task_id) return 0;
    ref = (FlatRuntimeRWLockRef *)calloc(1, sizeof *ref);
    if (!ref) return -1;
    ref->task_id = task_id;
    ref->next = lock->users;
    lock->users = ref;
    return 0;
}

static FlatRuntimeRWLockReader *runtime_rw_find_reader_locked(FlatRuntimeRWLock *lock,
                                                               FlatTaskId task_id) {
    FlatRuntimeRWLockReader *reader;
    for (reader = lock ? lock->readers : NULL; reader; reader = reader->next)
        if (reader->task_id == task_id) return reader;
    return NULL;
}

static int runtime_rw_reader_add_locked(FlatRuntimeRWLock *lock, FlatTaskId task_id) {
    FlatRuntimeRWLockReader *reader;
    if (!lock || !task_id || runtime_rw_find_reader_locked(lock, task_id)) return -1;
    reader = (FlatRuntimeRWLockReader *)calloc(1, sizeof *reader);
    if (!reader) return -1;
    reader->task_id = task_id;
    reader->next = lock->readers;
    lock->readers = reader;
    lock->reader_count++;
    return 0;
}

static void runtime_rw_waiter_remove_locked(FlatRuntimeRWLock *lock,
                                             FlatRuntimeRWLockWaiter *waiter) {
    FlatRuntimeRWLockWaiter **link, *previous = NULL;
    if (!lock || !waiter) return;
    for (link = &lock->waiters_head; *link && *link != waiter;
         previous = *link, link = &(*link)->next) { }
    if (*link) {
        *link = waiter->next;
        if (lock->waiters_tail == waiter) lock->waiters_tail = previous;
        free(waiter);
    }
}

/* Grant the queue head only. A leading run of readers is granted together;
 * a writer at the head is exclusive. This preserves FIFO writer fairness. */
static void runtime_rw_service_waiters_locked(FlatRuntime *runtime,
                                               FlatRuntimeRWLock *lock) {
    FlatRuntimeRWLockWaiter *waiter;
    if (!runtime || !lock || lock->writer_id || lock->reader_count)
        return;
    waiter = lock->waiters_head;
    /* A poisoned lock admits an exclusive writer only, as a recovery owner.
     * Wake queued readers without granting ownership: their retried native
     * calls observe POISONED and report the documented diagnostic. */
    while (lock->poisoned && waiter && !waiter->write_mode) {
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        lock->waiters_head = waiter->next;
        if (!lock->waiters_head) lock->waiters_tail = NULL;
        if (task && !task->cleanup_owned && !task->cancel_requested &&
            task->state == FLAT_TASK_WAITING && task->waiting_rw_lock == lock) {
            task->waiting_rw_lock = NULL;
            task->waiting_on = 0;
            free(task->waiting_resource_blockers);
            task->waiting_resource_blockers = NULL;
            task->waiting_resource_blocker_count = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
        }
        free(waiter);
        waiter = lock->waiters_head;
    }
    if (!waiter) return;
    if (waiter->write_mode) {
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        lock->waiters_head = waiter->next;
        if (!lock->waiters_head) lock->waiters_tail = NULL;
        if (!task || task->cleanup_owned || task->cancel_requested ||
            task->state != FLAT_TASK_WAITING || task->waiting_rw_lock != lock) {
            free(waiter);
            runtime_rw_service_waiters_locked(runtime, lock);
            return;
        }
        lock->writer_id = task->id;
        if (lock->poisoned) lock->recovering = 1;
        task->waiting_rw_lock = NULL;
        task->waiting_on = 0;
        free(task->waiting_resource_blockers);
        task->waiting_resource_blockers = NULL;
        task->waiting_resource_blocker_count = 0;
        task->rw_handoff_lock = lock;
        task->rw_handoff_write = 1;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        free(waiter);
        (void)runtime_dispatch_wake_locked(runtime, task);
        return;
    }
    while ((waiter = lock->waiters_head) != NULL && !waiter->write_mode) {
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        lock->waiters_head = waiter->next;
        if (!lock->waiters_head) lock->waiters_tail = NULL;
        if (!task || task->cleanup_owned || task->cancel_requested ||
            task->state != FLAT_TASK_WAITING || task->waiting_rw_lock != lock) {
            free(waiter);
            continue;
        }
        if (runtime_rw_reader_add_locked(lock, task->id) != 0) {
            /* Allocation failure: put the waiter back at the head and stop. */
            waiter->next = lock->waiters_head;
            lock->waiters_head = waiter;
            if (!lock->waiters_tail) lock->waiters_tail = waiter;
            return;
        }
        task->waiting_rw_lock = NULL;
        task->waiting_on = 0;
        free(task->waiting_resource_blockers);
        task->waiting_resource_blockers = NULL;
        task->waiting_resource_blocker_count = 0;
        task->rw_handoff_lock = lock;
        task->rw_handoff_write = 0;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        free(waiter);
        (void)runtime_dispatch_wake_locked(runtime, task);
    }
}

static int runtime_rw_acquire(FlatRuntime *runtime, FlatTaskId task_id,
                              uint64_t lock_id, int write_mode, int try_only) {
    FlatRuntimeRWLock *lock;
    FlatTaskRecord *task;
    FlatRuntimeRWLockWaiter *waiter;
    int rc = -1;
    if (!runtime || !task_id || !lock_id) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    lock = runtime_find_rw_lock_locked(runtime, lock_id);
    if (!lock) { rc = -2; goto done; }
    if (!task || task->cleanup_owned || task->cancel_requested ||
        task->state != FLAT_TASK_RUNNING || task->waiting_rw_lock) goto done;
    if (runtime_rw_add_user_locked(lock, task_id) != 0) goto done;
    if (task->rw_handoff_lock == lock && task->rw_handoff_write == !!write_mode) {
        task->rw_handoff_lock = NULL;
        task->rw_handoff_write = 0;
        rc = 0;
        goto done;
    }
    if (lock->poisoned) {
        if (!write_mode) { rc = -8; goto done; }
        if (!lock->writer_id && !lock->reader_count && !lock->waiters_head) {
            lock->writer_id = task_id;
            lock->recovering = 1;
            rc = 0;
            goto done;
        }
    }
    if (lock->writer_id == task_id || runtime_rw_find_reader_locked(lock, task_id)) {
        rc = -3; goto done;
    }
    if (!lock->waiters_head && !lock->writer_id &&
        (!write_mode || lock->reader_count == 0)) {
        if (write_mode) lock->writer_id = task_id;
        else if (runtime_rw_reader_add_locked(lock, task_id) != 0) goto done;
        rc = 0;
        goto done;
    }
    if (try_only) { rc = 1; goto done; }
    if (runtime_task_owns_channel_transaction(runtime, task_id)) { rc = -7; goto done; }
    /* Record every active owner as a wait-graph edge. A writer must wait for
     * all readers, not merely the first one; otherwise cycles through a
     * non-head reader would be invisible to deadlock detection. */
    {
        size_t blocker_count = 0, index = 0;
        FlatTaskId *blockers = NULL;
        FlatRuntimeRWLockWaiter *prior;
        if (lock->writer_id) blocker_count++;
        if (write_mode) blocker_count += lock->reader_count;
        /* FIFO predecessors also block this waiter even when they are not
         * active owners yet. Include them so wait-graph traversal can see
         * cycles that pass through a queued writer/reader. */
        for (prior = lock->waiters_head; prior; prior = prior->next)
            blocker_count++;
        if (blocker_count) {
            blockers = (FlatTaskId *)calloc(blocker_count, sizeof *blockers);
            if (!blockers) goto done;
            if (lock->writer_id) blockers[index++] = lock->writer_id;
            if (write_mode) {
                for (FlatRuntimeRWLockReader *r = lock->readers; r; r = r->next)
                    blockers[index++] = r->task_id;
            }
            for (prior = lock->waiters_head; prior; prior = prior->next)
                blockers[index++] = prior->task_id;
            for (index = 0; index < blocker_count; ++index) {
                if (runtime_wait_would_cycle(runtime, task_id, blockers[index])) {
                    free(blockers); rc = -6; goto done;
                }
            }
        }
        free(task->waiting_resource_blockers);
        task->waiting_resource_blockers = blockers;
        task->waiting_resource_blocker_count = blocker_count ? blocker_count - 1 : 0;
        task->waiting_on = blocker_count ? blockers[0] : 0;
    }
    waiter = (FlatRuntimeRWLockWaiter *)calloc(1, sizeof *waiter);
    if (!waiter) goto done;
    waiter->task_id = task_id;
    waiter->write_mode = !!write_mode;
    if (lock->waiters_tail) lock->waiters_tail->next = waiter;
    else lock->waiters_head = waiter;
    lock->waiters_tail = waiter;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->waiting_rw_lock = lock;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    if (lock->poisoned && write_mode)
        runtime_rw_service_waiters_locked(runtime, lock);
    rc = 2;
done:
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_sync_rw_create(void *user, uint64_t task_id,
                                               uint64_t *out_lock_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeRWLock *lock;
    uint64_t id;
    if (!runtime || !task_id || !out_lock_id) return -1;
    lock = (FlatRuntimeRWLock *)calloc(1, sizeof *lock);
    if (!lock) return -1;
    runtime_lock(runtime);
    if (!runtime_atomic_task_valid_locked(runtime, task_id) ||
        !runtime->next_mutex_id || runtime->next_mutex_id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime); free(lock); return -1;
    }
    id = runtime->next_mutex_id++;
    lock->id = id;
    if (runtime_rw_add_user_locked(lock, task_id) != 0) {
        runtime_unlock(runtime); free(lock); return -1;
    }
    lock->next = runtime->rw_locks;
    runtime->rw_locks = lock;
    runtime->rw_lock_count++;
    *out_lock_id = id;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_rw_read_lock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_acquire((FlatRuntime *)u, t, id, 0, 0);
}
static int runtime_task_native_sync_rw_try_read_lock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_acquire((FlatRuntime *)u, t, id, 0, 1);
}
static int runtime_task_native_sync_rw_write_lock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_acquire((FlatRuntime *)u, t, id, 1, 0);
}
static int runtime_task_native_sync_rw_try_write_lock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_acquire((FlatRuntime *)u, t, id, 1, 1);
}

static int runtime_rw_unlock(FlatRuntime *runtime, FlatTaskId task_id,
                             uint64_t lock_id, int write_mode) {
    FlatRuntimeRWLock *lock;
    FlatRuntimeRWLockReader **link;
    int rc = -1;
    if (!runtime || !task_id || !lock_id) return -1;
    runtime_lock(runtime);
    lock = runtime_find_rw_lock_locked(runtime, lock_id);
    if (!lock) { rc = -2; goto done; }
    if (write_mode) {
        if (lock->writer_id != task_id) { rc = -4; goto done; }
        lock->writer_id = 0;
        if (lock->recovering) {
            /* A successful recovery unlock is the commit point that makes
             * the repaired data visible to subsequent readers. */
            lock->poisoned = 0;
            lock->recovering = 0;
        }
    } else {
        for (link = &lock->readers; *link && (*link)->task_id != task_id;
             link = &(*link)->next) { }
        if (!*link) { rc = -4; goto done; }
        { FlatRuntimeRWLockReader *reader = *link; *link = reader->next; free(reader); }
        if (lock->reader_count) lock->reader_count--;
    }
    runtime_rw_service_waiters_locked(runtime, lock);
    rc = 0;
done:
    runtime_unlock(runtime);
    return rc;
}
static int runtime_task_native_sync_rw_read_unlock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_unlock((FlatRuntime *)u, t, id, 0);
}
static int runtime_task_native_sync_rw_write_unlock(void *u, uint64_t t, uint64_t id) {
    return runtime_rw_unlock((FlatRuntime *)u, t, id, 1);
}

static int runtime_task_native_sync_rw_state(void *user, uint64_t task_id,
                                             uint64_t lock_id, int *out_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeRWLock *lock;
    if (!runtime || !task_id || !out_state) return -1;
    runtime_lock(runtime);
    lock = runtime_find_rw_lock_locked(runtime, lock_id);
    if (!lock) { runtime_unlock(runtime); return -2; }
    *out_state = lock->recovering && lock->writer_id ? 4 :
                 lock->poisoned ? 3 : lock->writer_id ? 2 :
                 lock->reader_count ? 1 : 0;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_rw_recover(void *user, uint64_t task_id,
                                                uint64_t lock_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeRWLock *lock;
    if (!runtime || !task_id) return -1;
    runtime_lock(runtime);
    lock = runtime_find_rw_lock_locked(runtime, lock_id);
    if (!lock) { runtime_unlock(runtime); return -2; }
    if (!lock->poisoned || lock->writer_id != task_id ||
        !lock->recovering || lock->reader_count) {
        runtime_unlock(runtime); return -9;
    }
    /* Keep exclusive recovery ownership until rwWriteUnlock(). */
    lock->poisoned = 0;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_rw_close(void *user, uint64_t task_id,
                                              uint64_t lock_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeRWLock **link, *lock;
    FlatRuntimeRWLockRef *ref;
    int caller = 0, others = 0;
    if (!runtime || !task_id || !lock_id) return -1;
    runtime_lock(runtime);
    for (link = &runtime->rw_locks; *link && (*link)->id != lock_id;
         link = &(*link)->next) { }
    lock = *link;
    if (!lock) { runtime_unlock(runtime); return -2; }
    if (lock->writer_id || lock->reader_count || lock->waiters_head) {
        runtime_unlock(runtime); return -5;
    }
    for (ref = lock->users; ref; ref = ref->next) {
        if (ref->task_id == task_id) caller = 1; else others = 1;
    }
    if (!caller || others) { runtime_unlock(runtime); return -5; }
    *link = lock->next;
    if (runtime->rw_lock_count) runtime->rw_lock_count--;
    runtime_unlock(runtime);
    runtime_rw_lock_free(lock);
    return 0;
}

static void runtime_release_task_rw_refs_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatRuntimeRWLock *lock;
    if (!runtime || task_id == 0) return;
    runtime_barrier_release_task_refs_locked(runtime, task_id);
    for (lock = runtime->rw_locks; lock; lock = lock->next) {
        FlatRuntimeRWLockRef **link = &lock->users;
        while (*link) {
            FlatRuntimeRWLockRef *ref = *link;
            if (ref->task_id == task_id) {
                *link = ref->next;
                free(ref);
            } else link = &ref->next;
        }
    }
}

static void runtime_release_task_sync_refs(FlatRuntime *runtime, FlatTaskId task_id) {
    if (!runtime || task_id == 0) return;
    runtime_lock(runtime);
    runtime_release_task_mutex_refs_locked(runtime, task_id);
    runtime_release_task_resource_refs_locked(runtime, task_id);
    runtime_release_task_rw_refs_locked(runtime, task_id);
    runtime_unlock(runtime);
}

static FlatRuntimeResourceLock *runtime_find_resource_lock_locked(FlatRuntime *runtime,
                                                                  uint64_t id) {
    FlatRuntimeResourceLock *lock;
    for (lock = runtime ? runtime->resource_locks : NULL; lock; lock = lock->next)
        if (lock->id == id) return lock;
    return NULL;
}

static void runtime_resource_keys_free(FlatRuntimeResourceKey *keys) {
    while (keys) {
        FlatRuntimeResourceKey *next = keys->request_next;
        free(keys->name_space);
        free(keys->string);
        free(keys);
        keys = next;
    }
}

static void runtime_resource_waiter_free(FlatRuntimeResourceWaiter *waiter,
                                         int free_keys) {
    if (!waiter) return;
    if (free_keys) runtime_resource_keys_free(waiter->keys);
    free(waiter);
}

static int runtime_resource_key_equal(const FlatRuntimeResourceKey *a,
                                      const FlatRuntimeResourceKey *b) {
    if (!a || !b || a->type != b->type || strcmp(a->name_space, b->name_space) != 0)
        return 0;
    if (a->type == 1) return a->number == b->number;
    return a->string_length == b->string_length &&
           memcmp(a->string, b->string, a->string_length) == 0;
}


static FlatRuntimeResourceKey *runtime_resource_keys_copy(const char *name_space,
                                                          const FlatSyncKey *keys,
                                                          size_t key_count) {
    FlatRuntimeResourceKey *head = NULL, *tail = NULL;
    size_t i;
    if (!name_space || !name_space[0] || strlen(name_space) > 255 ||
        !keys || key_count == 0 || key_count > 4096) return NULL;
    for (i = 0; i < key_count; ++i) {
        FlatRuntimeResourceKey *node;
        if (keys[i].type != 1 && keys[i].type != 2) goto fail;
        if (keys[i].type == 1 && !isfinite(keys[i].number)) goto fail;
        if (keys[i].type == 2 && (!keys[i].string || keys[i].string_length == 0 ||
            keys[i].string_length > 255 || memchr(keys[i].string, '\0', keys[i].string_length))) goto fail;
        node = (FlatRuntimeResourceKey *)calloc(1, sizeof *node);
        if (!node) goto fail;
        node->name_space = (char *)malloc(strlen(name_space) + 1);
        if (!node->name_space) { free(node); goto fail; }
        strcpy(node->name_space, name_space);
        node->type = keys[i].type;
        node->number = keys[i].number;
        if (keys[i].type == 2) {
            node->string = (char *)malloc(keys[i].string_length + 1);
            if (!node->string) { free(node->name_space); free(node); goto fail; }
            memcpy(node->string, keys[i].string, keys[i].string_length);
            node->string[keys[i].string_length] = '\0';
            node->string_length = keys[i].string_length;
        }
        {
            FlatRuntimeResourceKey *prior;
            for (prior = head; prior; prior = prior->request_next) {
                if (runtime_resource_key_equal(prior, node)) {
                    free(node->name_space); free(node->string); free(node);
                    goto fail;
                }
            }
        }
        if (tail) tail->request_next = node;
        else head = node;
        tail = node;
    }
    return head;
fail:
    runtime_resource_keys_free(head);
    return NULL;
}

static size_t runtime_resource_key_count(const FlatRuntimeResourceKey *keys) {
    size_t count = 0;
    for (; keys; keys = keys->request_next) count++;
    return count;
}

static int runtime_resource_requests_overlap(const FlatRuntimeResourceKey *a,
                                             const FlatRuntimeResourceKey *b) {
    const FlatRuntimeResourceKey *x, *y;
    for (x = a; x; x = x->request_next)
        for (y = b; y; y = y->request_next)
            if (runtime_resource_key_equal(x, y)) return 1;
    return 0;
}

static FlatRuntimeResourceKey *runtime_resource_find_owned_locked(
        FlatRuntimeResourceLock *lock, const FlatRuntimeResourceKey *key) {
    FlatRuntimeResourceKey *owned;
    for (owned = lock ? lock->owned : NULL; owned; owned = owned->owned_next)
        if (runtime_resource_key_equal(owned, key)) return owned;
    return NULL;
}

static int runtime_resource_request_busy_locked(FlatRuntimeResourceLock *lock,
                                                const FlatRuntimeResourceKey *keys,
                                                FlatTaskId *out_owner) {
    const FlatRuntimeResourceKey *key;
    if (out_owner) *out_owner = 0;
    for (key = keys; key; key = key->request_next) {
        FlatRuntimeResourceKey *owned = runtime_resource_find_owned_locked(lock, key);
        if (owned && owned->owner_id != 0) {
            if (out_owner && *out_owner == 0) *out_owner = owned->owner_id;
            return 1;
        }
    }
    return 0;
}

static FlatRuntimeResourceWaiter *runtime_resource_first_earlier_conflict(
        FlatRuntimeResourceLock *lock, FlatRuntimeResourceWaiter *candidate) {
    FlatRuntimeResourceWaiter *waiter;
    for (waiter = lock ? lock->waiters_head : NULL; waiter && waiter != candidate;
         waiter = waiter->next)
        if (runtime_resource_requests_overlap(waiter->keys, candidate->keys)) return waiter;
    return NULL;
}

static int runtime_resource_collect_blockers_locked(FlatRuntimeResourceLock *lock,
                                                     const FlatRuntimeResourceKey *keys,
                                                     FlatRuntimeResourceWaiter *earlier,
                                                     FlatTaskId **out_ids,
                                                     size_t *out_count) {
    size_t capacity = runtime_resource_key_count(keys) +
                      (earlier ? earlier->key_count : 0);
    size_t count = 0, i;
    FlatTaskId *ids;
    const FlatRuntimeResourceKey *key;
    if (!lock || !keys || !out_ids || !out_count || capacity == 0 ||
        capacity > SIZE_MAX / sizeof *ids) return -1;
    ids = (FlatTaskId *)calloc(capacity, sizeof *ids);
    if (!ids) return -1;
    for (key = keys; key; key = key->request_next) {
        FlatRuntimeResourceKey *owned = runtime_resource_find_owned_locked(lock, key);
        if (owned && owned->owner_id) {
            for (i = 0; i < count && ids[i] != owned->owner_id; ++i) { }
            if (i == count) ids[count++] = owned->owner_id;
        }
    }
    if (earlier) {
        for (key = earlier->keys; key; key = key->request_next) {
            FlatRuntimeResourceKey *owned = runtime_resource_find_owned_locked(lock, key);
            if (owned && owned->owner_id) {
                for (i = 0; i < count && ids[i] != owned->owner_id; ++i) { }
                if (i == count) ids[count++] = owned->owner_id;
            }
        }
    }
    if (count == 0) { free(ids); return -1; }
    *out_ids = ids;
    *out_count = count;
    return 0;
}

static int runtime_resource_request_matches_waiter(const FlatRuntimeResourceWaiter *waiter,
                                                   const FlatRuntimeResourceKey *keys) {
    const FlatRuntimeResourceKey *key;
    size_t count = 0;
    if (!waiter || !keys || runtime_resource_key_count(keys) != waiter->key_count) return 0;
    for (key = keys; key; key = key->request_next) {
        const FlatRuntimeResourceKey *saved;
        int found = 0;
        for (saved = waiter->keys; saved; saved = saved->request_next)
            if (runtime_resource_key_equal(saved, key)) { found = 1; break; }
        if (!found) return 0;
        count++;
    }
    return count == waiter->key_count;
}

static void runtime_resource_grant_waiter_locked(FlatRuntime *runtime,
                                                 FlatRuntimeResourceLock *lock,
                                                 FlatRuntimeResourceWaiter *waiter,
                                                 FlatTaskRecord *task) {
    FlatRuntimeResourceKey *key;
    for (key = waiter->keys; key; key = key->request_next) {
        key->owner_id = task->id;
        key->owned_next = lock->owned;
        lock->owned = key;
    }
    task->waiting_resource_lock = NULL;
    task->waiting_on = 0;
    free(task->waiting_resource_blockers);
    task->waiting_resource_blockers = NULL;
    task->waiting_resource_blocker_count = 0;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->resource_handoff_lock = lock;
    task->resource_handoff = waiter;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
    (void)runtime_dispatch_wake_locked(runtime, task);
}

/* Grant every currently satisfiable request that has no earlier overlapping
 * waiter. Disjoint requests may pass a blocked request, but conflicting ones
 * retain FIFO order. */
static void runtime_resource_service_waiters_locked(FlatRuntime *runtime,
                                                    FlatRuntimeResourceLock *lock) {
    FlatRuntimeResourceWaiter *previous = NULL, *waiter;
    if (!runtime || !lock) return;
    waiter = lock->waiters_head;
    while (waiter) {
        FlatRuntimeResourceWaiter *next = waiter->next;
        FlatTaskRecord *task = runtime_find_task(runtime, waiter->task_id);
        int invalid = !task || task->cleanup_owned || task->cancel_requested ||
                      task->state != FLAT_TASK_WAITING || task->waiting_resource_lock != lock;
        FlatRuntimeResourceWaiter *earlier = runtime_resource_first_earlier_conflict(lock, waiter);
        int earlier_conflict = earlier != NULL;
        FlatTaskId *blockers = NULL;
        size_t blocker_count = 0;
        int busy = runtime_resource_request_busy_locked(lock, waiter->keys, NULL);
        if (invalid) {
            if (previous) previous->next = next;
            else lock->waiters_head = next;
            if (lock->waiters_tail == waiter) lock->waiters_tail = previous;
            if (task && task->waiting_resource_lock == lock) {
                task->waiting_resource_lock = NULL;
                task->waiting_on = 0;
                free(task->waiting_resource_blockers);
                task->waiting_resource_blockers = NULL;
                task->waiting_resource_blocker_count = 0;
            }
            runtime_resource_waiter_free(waiter, 1);
        } else if (!busy && !earlier_conflict) {
            if (previous) previous->next = next;
            else lock->waiters_head = next;
            if (lock->waiters_tail == waiter) lock->waiters_tail = previous;
            waiter->next = NULL;
            runtime_resource_grant_waiter_locked(runtime, lock, waiter, task);
        } else {
            if (task && runtime_resource_collect_blockers_locked(lock, waiter->keys, earlier,
                                                                  &blockers, &blocker_count) == 0) {
                free(task->waiting_resource_blockers);
                task->waiting_resource_blockers = blockers;
                task->waiting_resource_blocker_count = blocker_count;
                task->waiting_on = blockers[0];
            }
            previous = waiter;
        }
        waiter = next;
    }
}

static void runtime_rw_lock_free(FlatRuntimeRWLock *lock) {
    if (!lock) return;
    while (lock->readers) {
        FlatRuntimeRWLockReader *reader = lock->readers;
        lock->readers = reader->next;
        free(reader);
    }
    while (lock->waiters_head) {
        FlatRuntimeRWLockWaiter *waiter = lock->waiters_head;
        lock->waiters_head = waiter->next;
        free(waiter);
    }
    while (lock->users) {
        FlatRuntimeRWLockRef *ref = lock->users;
        lock->users = ref->next;
        free(ref);
    }
    free(lock);
}

static void runtime_resource_lock_free(FlatRuntimeResourceLock *lock) {
    if (!lock) return;
    while (lock->owned) {
        FlatRuntimeResourceKey *key = lock->owned;
        lock->owned = key->owned_next;
        key->request_next = NULL;
        runtime_resource_keys_free(key);
    }
    while (lock->waiters_head) {
        FlatRuntimeResourceWaiter *waiter = lock->waiters_head;
        lock->waiters_head = waiter->next;
        runtime_resource_waiter_free(waiter, 1);
    }
    while (lock->users) {
        FlatRuntimeResourceLockRef *ref = lock->users;
        lock->users = ref->next;
        free(ref);
    }
    free(lock);
}

static int runtime_resource_add_user_locked(FlatRuntimeResourceLock *lock,
                                            FlatTaskId task_id) {
    FlatRuntimeResourceLockRef *ref;
    if (!lock || task_id == 0) return -1;
    for (ref = lock->users; ref; ref = ref->next)
        if (ref->task_id == task_id) return 0;
    ref = (FlatRuntimeResourceLockRef *)calloc(1, sizeof *ref);
    if (!ref) return -1;
    ref->task_id = task_id;
    ref->next = lock->users;
    lock->users = ref;
    return 0;
}

static void runtime_release_task_resource_refs_locked(FlatRuntime *runtime,
                                                      FlatTaskId task_id) {
    FlatRuntimeResourceLock *lock;
    if (!runtime || task_id == 0) return;
    for (lock = runtime->resource_locks; lock; lock = lock->next) {
        FlatRuntimeResourceLockRef **link = &lock->users;
        while (*link) {
            FlatRuntimeResourceLockRef *ref = *link;
            if (ref->task_id == task_id) {
                *link = ref->next;
                free(ref);
            } else link = &ref->next;
        }
    }
}

static int runtime_register_task_resource_refs(FlatRuntime *runtime, FlatTaskId task_id,
                                               const FlatValue *args, size_t arg_count) {
    size_t i;
    int rc = 0;
    if (!runtime || task_id == 0 || (!args && arg_count)) return -1;
    runtime_lock(runtime);
    for (i = 0; i < arg_count; ++i) {
        if (args[i].tag == VAL_NUMBER) {
            double number = flat_number_as_f64(&args[i]);
            if (isfinite(number) && number >= 1.0 && number <= 9007199254740991.0 &&
                floor(number) == number) {
                FlatRuntimeResourceLock *lock = runtime_find_resource_lock_locked(runtime,
                                                                                   (uint64_t)number);
                FlatRuntimeRWLock *rw_lock = runtime_find_rw_lock_locked(runtime,
                                                                          (uint64_t)number);
                FlatRuntimeBarrierEntry *barrier = runtime_find_barrier_locked(runtime,
                                                                                 (uint64_t)number);
                if ((lock && runtime_resource_add_user_locked(lock, task_id) != 0) ||
                    (rw_lock && runtime_rw_add_user_locked(rw_lock, task_id) != 0) ||
                    (barrier && runtime_barrier_add_user_locked(barrier, task_id) != 0)) {
                    rc = -1;
                    break;
                }
            }
        }
    }
    if (rc != 0) {
        runtime_release_task_resource_refs_locked(runtime, task_id);
        runtime_release_task_rw_refs_locked(runtime, task_id);
    }
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_sync_rl_create(void *user, uint64_t task_id,
                                              uint64_t *out_lock_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeResourceLock *lock;
    FlatRuntimeResourceLockRef *ref;
    FlatTaskRecord *task;
    uint64_t id;
    if (!runtime || !out_lock_id) return -1;
    lock = (FlatRuntimeResourceLock *)calloc(1, sizeof *lock);
    ref = (FlatRuntimeResourceLockRef *)calloc(1, sizeof *ref);
    if (!lock || !ref) { free(lock); free(ref); return -1; }
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        runtime->next_mutex_id == 0) {
        runtime_unlock(runtime);
        free(lock); free(ref);
        return -1;
    }
    id = runtime->next_mutex_id++;
    if (id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime);
        free(lock); free(ref);
        return -1;
    }
    lock->id = id;
    ref->task_id = task_id;
    lock->users = ref;
    lock->next = runtime->resource_locks;
    runtime->resource_locks = lock;
    runtime->resource_lock_count++;
    *out_lock_id = id;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_resource_lock_acquire(FlatRuntime *runtime, FlatTaskId task_id,
                                         uint64_t lock_id, const char *name_space,
                                         const FlatSyncKey *keys, size_t key_count,
                                         int try_only) {
    FlatRuntimeResourceLock *lock;
    FlatRuntimeResourceKey *request = NULL, *key;
    FlatRuntimeResourceWaiter *waiter = NULL, *earlier = NULL;
    FlatTaskRecord *task;
    FlatTaskId *blockers = NULL;
    size_t blocker_count = 0, blocker_index;
    int busy, queued_conflict = 0, rc = -1;
    size_t count;
    if (!runtime || !task_id || !lock_id) return -1;
    request = runtime_resource_keys_copy(name_space, keys, key_count);
    if (!request) return -3;
    count = runtime_resource_key_count(request);
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    lock = runtime_find_resource_lock_locked(runtime, lock_id);
    if (!task || task->cleanup_owned || task->cancel_requested ||
        task->state != FLAT_TASK_RUNNING || task->waiting_resource_lock) goto done;
    if (!lock) { rc = -2; goto done; }
    if (runtime_resource_add_user_locked(lock, task_id) != 0) goto done;
    if (task->resource_handoff_lock == lock && task->resource_handoff) {
        if (!runtime_resource_request_matches_waiter(task->resource_handoff, request)) goto done;
        waiter = task->resource_handoff;
        task->resource_handoff = NULL;
        task->resource_handoff_lock = NULL;
        runtime_resource_waiter_free(waiter, 0);
        rc = 0;
        goto done;
    }
    /* A task may acquire disjoint keys incrementally, but cannot recursively
     * acquire a key it already owns. */
    for (key = request; key; key = key->request_next) {
        FlatRuntimeResourceKey *owned = runtime_resource_find_owned_locked(lock, key);
        if (owned && owned->owner_id == task_id) { rc = -4; goto done; }
    }
    busy = runtime_resource_request_busy_locked(lock, request, NULL);
    for (waiter = lock->waiters_head; waiter; waiter = waiter->next) {
        if (runtime_resource_requests_overlap(waiter->keys, request)) {
            queued_conflict = 1;
            earlier = waiter;
            break;
        }
    }
    if (!busy && !queued_conflict) {
        for (key = request; key; key = key->request_next) {
            key->owner_id = task_id;
            key->owned_next = lock->owned;
            lock->owned = key;
        }
        request = NULL;
        rc = 0;
        goto done;
    }
    if (try_only) { rc = 1; goto done; }
    if (runtime_task_owns_channel_transaction(runtime, task_id)) { rc = -8; goto done; }
    if (runtime_resource_collect_blockers_locked(lock, request, earlier,
                                                 &blockers, &blocker_count) != 0) goto done;
    for (blocker_index = 0; blocker_index < blocker_count; ++blocker_index) {
        if (blockers[blocker_index] == task_id ||
            runtime_wait_would_cycle(runtime, task_id, blockers[blocker_index])) { rc = -7; goto done; }
    }
    waiter = (FlatRuntimeResourceWaiter *)calloc(1, sizeof *waiter);
    if (!waiter) goto done;
    waiter->task_id = task_id;
    waiter->keys = request;
    waiter->key_count = count;
    request = NULL;
    if (lock->waiters_tail) lock->waiters_tail->next = waiter;
    else lock->waiters_head = waiter;
    lock->waiters_tail = waiter;
    task->waiting_on = blockers[0];
    free(task->waiting_resource_blockers);
    task->waiting_resource_blockers = blockers;
    task->waiting_resource_blocker_count = blocker_count;
    blockers = NULL;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->waiting_resource_lock = lock;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    rc = 2;
done:
    runtime_unlock(runtime);
    free(blockers);
    runtime_resource_keys_free(request);
    return rc;
}

static int runtime_task_native_sync_rl_lock(void *user, uint64_t task_id,
                                            uint64_t lock_id, const char *name_space,
                                            const FlatSyncKey *keys, size_t key_count) {
    return runtime_resource_lock_acquire((FlatRuntime *)user, task_id, lock_id,
                                         name_space, keys, key_count, 0);
}

static int runtime_task_native_sync_rl_try_lock(void *user, uint64_t task_id,
                                                uint64_t lock_id, const char *name_space,
                                                const FlatSyncKey *keys, size_t key_count) {
    return runtime_resource_lock_acquire((FlatRuntime *)user, task_id, lock_id,
                                         name_space, keys, key_count, 1);
}

static int runtime_task_native_sync_rl_unlock(void *user, uint64_t task_id,
                                              uint64_t lock_id, const char *name_space,
                                              const FlatSyncKey *keys, size_t key_count) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeResourceLock *lock;
    FlatRuntimeResourceKey **remove = NULL, *key;
    FlatTaskRecord *task;
    size_t i;
    int rc = -1;
    if (!runtime || !task_id || !lock_id || !name_space || !keys || key_count == 0)
        return -1;
    remove = (FlatRuntimeResourceKey **)calloc(key_count, sizeof *remove);
    if (!remove) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    lock = runtime_find_resource_lock_locked(runtime, lock_id);
    if (!lock) { rc = -2; goto done; }
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        runtime_resource_add_user_locked(lock, task_id) != 0) goto done;
    for (i = 0; i < key_count; ++i) {
        FlatRuntimeResourceKey probe;
        FlatRuntimeResourceKey *owned;
        memset(&probe, 0, sizeof probe);
        probe.name_space = (char *)name_space;
        probe.type = keys[i].type;
        probe.number = keys[i].number;
        probe.string = (char *)keys[i].string;
        probe.string_length = keys[i].string_length;
        for (owned = lock->owned; owned; owned = owned->owned_next)
            if (runtime_resource_key_equal(owned, &probe) && owned->owner_id == task_id) break;
        if (!owned) { rc = -5; goto done; }
        for (size_t j = 0; j < i; ++j) if (remove[j] == owned) { rc = -3; goto done; }
        remove[i] = owned;
    }
    for (i = 0; i < key_count; ++i) {
        FlatRuntimeResourceKey **link;
        for (link = &lock->owned; *link && *link != remove[i]; link = &(*link)->owned_next) { }
        if (*link == remove[i]) {
            key = *link;
            *link = key->owned_next;
            key->request_next = NULL;
            key->owned_next = NULL;
            runtime_resource_keys_free(key);
        }
    }
    runtime_resource_service_waiters_locked(runtime, lock);
    rc = 0;
done:
    runtime_unlock(runtime);
    free(remove);
    return rc;
}

static int runtime_task_native_sync_rl_close(void *user, uint64_t task_id,
                                             uint64_t lock_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeResourceLock **link, *lock;
    FlatRuntimeResourceLockRef *ref;
    int other_users = 0, caller_is_user = 0;
    if (!runtime || !task_id || !lock_id) return -1;
    runtime_lock(runtime);
    for (link = &runtime->resource_locks; *link && (*link)->id != lock_id;
         link = &(*link)->next) { }
    lock = *link;
    if (!lock) { runtime_unlock(runtime); return -2; }
    if (lock->owned || lock->waiters_head) {
        runtime_unlock(runtime);
        return -6;
    }
    for (ref = lock->users; ref; ref = ref->next) {
        if (ref->task_id == task_id) caller_is_user = 1;
        else other_users = 1;
    }
    if (!caller_is_user) { runtime_unlock(runtime); return -9; }
    if (other_users) { runtime_unlock(runtime); return -10; }
    *link = lock->next;
    if (runtime->resource_lock_count) runtime->resource_lock_count--;
    runtime_unlock(runtime);
    runtime_resource_lock_free(lock);
    return 0;
}

static int runtime_resource_probe_locked(FlatRuntime *runtime, uint64_t task_id,
                                         uint64_t lock_id, const char *name_space,
                                         const FlatSyncKey *key, int own_only,
                                         int *out_locked) {
    FlatRuntimeResourceLock *lock;
    FlatRuntimeResourceKey probe;
    FlatRuntimeResourceKey *owned;
    if (!runtime || !task_id || !lock_id || !name_space || !name_space[0] ||
        !key || !out_locked) return -3;
    memset(&probe, 0, sizeof probe);
    probe.name_space = (char *)name_space;
    probe.type = key->type;
    probe.number = key->number;
    probe.string = (char *)key->string;
    probe.string_length = key->string_length;
    if ((probe.type != 1 && probe.type != 2) ||
        (probe.type == 1 && !isfinite(probe.number)) ||
        (probe.type == 2 && (!probe.string || !probe.string_length ||
         probe.string_length > 255 || memchr(probe.string, '\0', probe.string_length)))) return -3;
    runtime_lock(runtime);
    lock = runtime_find_resource_lock_locked(runtime, lock_id);
    if (!lock) { runtime_unlock(runtime); return -2; }
    owned = runtime_resource_find_owned_locked(lock, &probe);
    *out_locked = owned && owned->owner_id != 0 && (!own_only || owned->owner_id == task_id);
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_rl_is_locked(void *user, uint64_t task_id,
                                                  uint64_t lock_id, const char *name_space,
                                                  const FlatSyncKey *key, int *out_locked) {
    return runtime_resource_probe_locked((FlatRuntime *)user, task_id, lock_id,
                                         name_space, key, 0, out_locked);
}

static int runtime_task_native_sync_rl_has_lock(void *user, uint64_t task_id,
                                                 uint64_t lock_id, const char *name_space,
                                                 const FlatSyncKey *key, int *out_locked) {
    return runtime_resource_probe_locked((FlatRuntime *)user, task_id, lock_id,
                                         name_space, key, 1, out_locked);
}


static FlatRuntimeBarrierEntry *runtime_find_barrier_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeBarrierEntry *b;
    for (b = runtime ? runtime->barriers : NULL; b; b = b->next)
        if (b->id == id) return b;
    return NULL;
}

static int runtime_barrier_add_user_locked(FlatRuntimeBarrierEntry *barrier, FlatTaskId task_id) {
    FlatRuntimeBarrierRef *ref;
    if (!barrier || !task_id) return -1;
    for (ref = barrier->users; ref; ref = ref->next)
        if (ref->task_id == task_id) return 0;
    ref = (FlatRuntimeBarrierRef *)calloc(1, sizeof(*ref));
    if (!ref) return -1;
    ref->task_id = task_id;
    ref->next = barrier->users;
    barrier->users = ref;
    return 0;
}

static void runtime_barrier_release_task_refs_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatRuntimeBarrierEntry *barrier;
    if (!runtime || !task_id) return;
    for (barrier = runtime->barriers; barrier; barrier = barrier->next) {
        FlatRuntimeBarrierRef **link = &barrier->users;
        while (*link) {
            FlatRuntimeBarrierRef *ref = *link;
            if (ref->task_id == task_id) {
                *link = ref->next;
                free(ref);
            } else link = &ref->next;
        }
    }
}

static void runtime_barrier_wake_waiters_locked(FlatRuntime *runtime,
                                                 FlatRuntimeBarrierEntry *barrier) {
    FlatTaskRecord *task;
    if (!runtime || !barrier) return;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->waiting_barrier == barrier && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned) {
            task->waiting_on = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_enqueue_locked(runtime, task);
        }
    }
}

static void runtime_barrier_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeBarrierEntry *barrier;
    if (!runtime || !task || !runtime_task_is_terminal(task)) return;
    for (barrier = runtime->barriers; barrier; barrier = barrier->next) {
        if (flat_runtime_barrier_state(barrier->state) == FLAT_RUNTIME_BARRIER_ACTIVE &&
            flat_runtime_barrier_is_participant(barrier->state, task->id)) {
            (void)flat_runtime_barrier_break_for_task(barrier->state, task->id);
            runtime_barrier_wake_waiters_locked(runtime, barrier);
        }
    }
}

static int runtime_task_native_sync_br_create(void *user, uint64_t task_id,
                                               const uint64_t *ids, size_t count,
                                               uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeBarrierEntry *entry = NULL;
    FlatTaskRecord *caller, *target;
    uint64_t id, vertex;
    size_t i;
    if (!runtime || !task_id || !ids || !count || count > 4096 || !out_id) return -1;
    entry = (FlatRuntimeBarrierEntry *)calloc(1, sizeof(*entry));
    if (!entry) return -1;
    runtime_lock(runtime);
    caller = runtime_find_task(runtime, task_id);
    if (!caller || caller->cleanup_owned || caller->state != FLAT_TASK_RUNNING ||
        !runtime->next_mutex_id || runtime->next_mutex_id > UINT64_C(9007199254740991) - 1) {
        runtime_unlock(runtime); free(entry); return -1;
    }
    for (i = 0; i < count; ++i) {
        target = runtime_find_task(runtime, ids[i]);
        if (!ids[i] || !target || target->cleanup_owned || runtime_task_is_terminal(target)) {
            runtime_unlock(runtime); free(entry); return -3;
        }
    }
    id = runtime->next_mutex_id++;
    vertex = runtime->next_mutex_id++;
    entry->state = flat_runtime_barrier_create(id, ids, count, vertex);
    if (!entry->state) { runtime_unlock(runtime); free(entry); return -4; }
    entry->id = id;
    for (i = 0; i < count; ++i) {
        if (runtime_barrier_add_user_locked(entry, ids[i]) != 0) {
            FlatRuntimeBarrierRef *ref = entry->users;
            while (ref) { FlatRuntimeBarrierRef *next = ref->next; free(ref); ref = next; }
            flat_runtime_barrier_destroy(entry->state);
            runtime_unlock(runtime);
            free(entry);
            return -4;
        }
    }
    entry->next = runtime->barriers;
    runtime->barriers = entry;
    runtime->barrier_count++;
    *out_id = id;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_br_wait(void *user, uint64_t task_id, uint64_t barrier_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeBarrierEntry *barrier;
    FlatTaskRecord *task;
    uint64_t next_vertex, generation;
    int rc;
    if (!runtime || !task_id || !barrier_id) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    barrier = runtime_find_barrier_locked(runtime, barrier_id);
    if (!barrier) { runtime_unlock(runtime); return -2; }
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) {
        runtime_unlock(runtime); return -1;
    }
    if (!flat_runtime_barrier_is_participant(barrier->state, task_id)) {
        runtime_unlock(runtime); return -3;
    }
    if (runtime_barrier_add_user_locked(barrier, task_id) != 0) {
        runtime_unlock(runtime); return -1;
    }
    if (task->waiting_barrier && task->waiting_barrier != barrier) {
        runtime_unlock(runtime); return -1;
    }
    if (flat_runtime_barrier_state(barrier->state) == FLAT_RUNTIME_BARRIER_ACTIVE &&
        !flat_runtime_barrier_participant_arrived(barrier->state, task_id) &&
        !task->waiting_barrier) {
        FlatWaitGraph *graph = flat_wait_graph_create();
        FlatRuntimeBarrierEntry *it;
        size_t ti;
        int cycle = 0;
        if (!graph) { runtime_unlock(runtime); return -5; }
        for (FlatTaskRecord *t = runtime->tasks; t; t = t->next)
            if (flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_TASK, t->id) != 0) cycle = 1;
        for (FlatTaskRecord *t = runtime->tasks; !cycle && t; t = t->next) {
            size_t k;
            if (t->state != FLAT_TASK_WAITING) continue;
            for (k = 0; k <= t->waiting_resource_blocker_count; ++k) {
                FlatTaskId dep = k == 0 ? t->waiting_on : t->waiting_resource_blockers[k - 1];
                if (dep && flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, t->id,
                                                     FLAT_WAIT_VERTEX_TASK, dep) != 0) cycle = 1;
            }
        }
        for (it = runtime->barriers; !cycle && it; it = it->next) {
            uint64_t v;
            if (flat_runtime_barrier_state(it->state) != FLAT_RUNTIME_BARRIER_ACTIVE) continue;
            v = flat_runtime_barrier_generation_vertex(it->state);
            if (flat_wait_graph_add_vertex(graph, FLAT_WAIT_VERTEX_BARRIER_GENERATION, v) != 0) { cycle = 1; break; }
            for (ti = 0; ti < flat_runtime_barrier_participant_count(it->state); ++ti) {
                uint64_t pid = flat_runtime_barrier_participant_id(it->state, ti);
                if (flat_runtime_barrier_participant_arrived(it->state, pid)) {
                    if (flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, pid,
                            FLAT_WAIT_VERTEX_BARRIER_GENERATION, v) != 0) { cycle = 1; break; }
                } else if (pid != task_id &&
                           flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_BARRIER_GENERATION, v,
                                                     FLAT_WAIT_VERTEX_TASK, pid) != 0) { cycle = 1; break; }
            }
        }
        if (!cycle) {
            uint64_t v = flat_runtime_barrier_generation_vertex(barrier->state);
            cycle = flat_wait_graph_add_edge(graph, FLAT_WAIT_VERTEX_TASK, task_id,
                        FLAT_WAIT_VERTEX_BARRIER_GENERATION, v) != 0 ||
                    flat_wait_graph_would_cycle(graph, FLAT_WAIT_VERTEX_TASK, task_id,
                        FLAT_WAIT_VERTEX_BARRIER_GENERATION, v) != 0;
        }
        flat_wait_graph_destroy(graph);
        if (cycle) { runtime_unlock(runtime); return -5; }
    }
    if (!runtime->next_mutex_id || runtime->next_mutex_id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime); return -1;
    }
    next_vertex = runtime->next_mutex_id++;
    rc = flat_runtime_barrier_arrive(barrier->state, task_id, next_vertex, &generation);
    if (rc == FLAT_RUNTIME_BARRIER_WAITING) {
        task->waiting_barrier = barrier;
        task->waiting_on = 0;
        task->waiting_channel_id = 0;
        task->waiting_mutex_id = 0;
        task->timer_waiting = 0;
        task->wake_at_ms = 0;
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
        runtime_dispatch_dequeue_locked(runtime, task);
        runtime_unlock(runtime);
        return 1;
    }
    if (rc == FLAT_RUNTIME_BARRIER_ARRIVED) {
        task->waiting_barrier = NULL;
        task->waiting_on = 0;
        runtime_barrier_wake_waiters_locked(runtime, barrier);
        runtime_unlock(runtime);
        return 0;
    }
    if (rc == FLAT_RUNTIME_BARRIER_BROKEN_RESULT) {
        task->waiting_barrier = NULL;
        task->waiting_on = 0;
        runtime_unlock(runtime);
        return 2;
    }
    runtime_unlock(runtime);
    return rc == -2 ? -3 : -1;
}

static int runtime_task_native_sync_br_gen(void *user, uint64_t task_id, uint64_t barrier_id,
                                            uint64_t *out_generation) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeBarrierEntry *barrier;
    FlatTaskRecord *caller;
    if (!runtime || !task_id || !barrier_id || !out_generation) return -1;
    runtime_lock(runtime);
    caller = runtime_find_task(runtime, task_id);
    if (!caller || caller->cleanup_owned || caller->state != FLAT_TASK_RUNNING) { runtime_unlock(runtime); return -1; }
    barrier = runtime_find_barrier_locked(runtime, barrier_id);
    if (!barrier) { runtime_unlock(runtime); return -2; }
    if (runtime_barrier_add_user_locked(barrier, task_id) != 0) { runtime_unlock(runtime); return -1; }
    *out_generation = flat_runtime_barrier_generation(barrier->state);
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_br_state(void *user, uint64_t task_id, uint64_t barrier_id,
                                              int *out_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeBarrierEntry *barrier;
    FlatTaskRecord *caller;
    if (!runtime || !task_id || !barrier_id || !out_state) return -1;
    runtime_lock(runtime);
    caller = runtime_find_task(runtime, task_id);
    if (!caller || caller->cleanup_owned || caller->state != FLAT_TASK_RUNNING) { runtime_unlock(runtime); return -1; }
    barrier = runtime_find_barrier_locked(runtime, barrier_id);
    if (!barrier) { runtime_unlock(runtime); return -2; }
    if (runtime_barrier_add_user_locked(barrier, task_id) != 0) { runtime_unlock(runtime); return -1; }
    *out_state = (int)flat_runtime_barrier_state(barrier->state);
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_br_close(void *user, uint64_t task_id, uint64_t barrier_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeBarrierEntry **link, *barrier;
    FlatTaskRecord *task, *caller;
    if (!runtime || !task_id || !barrier_id) return -1;
    runtime_lock(runtime);
    caller = runtime_find_task(runtime, task_id);
    if (!caller || caller->cleanup_owned || caller->state != FLAT_TASK_RUNNING) { runtime_unlock(runtime); return -1; }
    for (link = &runtime->barriers; *link && (*link)->id != barrier_id; link = &(*link)->next) { }
    barrier = *link;
    if (!barrier) { runtime_unlock(runtime); return -2; }
    if (runtime_barrier_add_user_locked(barrier, task_id) != 0) { runtime_unlock(runtime); return -1; }
    /* A handle may be closed only by its final live user, after BROKEN and
     * after every parked waiter has left the scheduler wait state. */
    if (flat_runtime_barrier_state(barrier->state) != FLAT_RUNTIME_BARRIER_BROKEN) {
        runtime_unlock(runtime); return -3;
    }
    for (task = runtime->tasks; task; task = task->next) {
        if (task->waiting_barrier == barrier) { runtime_unlock(runtime); return -3; }
    }
    {
        FlatRuntimeBarrierRef *ref;
        for (ref = barrier->users; ref; ref = ref->next) {
            if (ref->task_id != task_id) { runtime_unlock(runtime); return -3; }
        }
    }
    *link = barrier->next;
    if (runtime->barrier_count) runtime->barrier_count--;
    while (barrier->users) {
        FlatRuntimeBarrierRef *ref = barrier->users;
        barrier->users = ref->next;
        free(ref);
    }
    flat_runtime_barrier_destroy(barrier->state);
    free(barrier);
    runtime_unlock(runtime);
    return 0;
}

static FlatRuntimeWaitGroup *runtime_find_wait_group_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeWaitGroup *g;
    for (g = runtime ? runtime->wait_groups : NULL; g; g = g->next) if (g->id == id) return g;
    return NULL;
}
static void runtime_waitgroup_free_locked(FlatRuntime *runtime, FlatRuntimeWaitGroup *g) {
    FlatRuntimeWaitGroup **link; FlatRuntimeWaitGroupTask *e; FlatRuntimeWaitGroupWaiter *w;
    if (!runtime || !g) return;
    for (link = &runtime->wait_groups; *link && *link != g; link = &(*link)->next) { }
    if (*link != g) return;
    *link = g->next; if (runtime->wait_group_count) runtime->wait_group_count--;
    while ((e = g->tasks) != NULL) { g->tasks = e->next; free(e); }
    while ((w = g->waiters_head) != NULL) { g->waiters_head = w->next; free(w); }
    free(g);
}
static void runtime_waitgroup_wake_waiters_locked(FlatRuntime *runtime, FlatRuntimeWaitGroup *g) {
    FlatRuntimeWaitGroupWaiter *w;
    if (!runtime || !g || !g->closed || g->remaining) return;
    w = g->waiters_head; g->waiters_head = g->waiters_tail = NULL;
    while (w) {
        FlatRuntimeWaitGroupWaiter *next = w->next;
        FlatTaskRecord *task = runtime_find_task(runtime, w->task_id);
        if (task && task->waiting_wait_group == g && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned) {
            task->waiting_on = 0; task->waiting_channel_id = 0; task->waiting_mutex_id = 0;
            free(task->waiting_resource_blockers); task->waiting_resource_blockers = NULL;
            task->waiting_resource_blocker_count = 0; RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_enqueue_locked(runtime, task);
        }
        free(w); w = next;
    }
}
static void runtime_waitgroup_remove_waiter_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeWaitGroup *g; FlatRuntimeWaitGroupWaiter **link, *w;
    if (!runtime || !task || !(g = task->waiting_wait_group)) return;
    for (link = &g->waiters_head; *link && (*link)->task_id != task->id; link = &(*link)->next) { }
    w = *link;
    if (w) {
        *link = w->next;
        if (g->waiters_tail == w) {
            FlatRuntimeWaitGroupWaiter *tail = g->waiters_head;
            while (tail && tail->next) tail = tail->next;
            g->waiters_tail = tail;
        }
        free(w);
    }
    if (g->active_waiters) g->active_waiters--;
    task->waiting_wait_group = NULL; task->waiting_on = 0;
    free(task->waiting_resource_blockers); task->waiting_resource_blockers = NULL;
    task->waiting_resource_blocker_count = 0;
}
static void runtime_waitgroup_record_terminal(FlatRuntimeWaitGroup *g,
                                               FlatRuntimeWaitGroupTask *e,
                                               FlatTaskState state, int termination) {
    if (!g || !e || e->completed) return;
    e->completed = 1; e->state = state; e->termination = termination;
    if (g->remaining) g->remaining--;
    if (state == FLAT_TASK_COMPLETED) g->completed_count++;
    else if (state == FLAT_TASK_CANCELLED) g->cancelled_count++;
    else if (state == FLAT_TASK_FAILED) {
        g->failed_count++; if (termination == FLAT_TERM_PANIC) g->panicked_count++;
    }
}
static void runtime_waitgroup_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeWaitGroup *g;
    if (!runtime || !task || !runtime_task_is_terminal(task)) return;
    for (g = runtime->wait_groups; g; g = g->next) {
        FlatRuntimeWaitGroupTask *e;
        for (e = g->tasks; e; e = e->next) if (e->task_id == task->id && !e->completed) {
            runtime_waitgroup_record_terminal(g, e, task->state, task->result.termination);
            runtime_waitgroup_wake_waiters_locked(runtime, g); break;
        }
    }
}
static int runtime_task_native_sync_wg_create(void *user, uint64_t task_id, uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeWaitGroup *g; FlatTaskRecord *task;
    uint64_t id;
    if (!runtime || !task_id || !out_id || !(g = (FlatRuntimeWaitGroup *)calloc(1, sizeof *g))) return -1;
    runtime_lock(runtime); task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING || !runtime->next_mutex_id) {
        runtime_unlock(runtime); free(g); return -1;
    }
    id = runtime->next_mutex_id++;
    if (id > UINT64_C(9007199254740991)) { runtime_unlock(runtime); free(g); return -1; }
    g->id = id; g->next = runtime->wait_groups; runtime->wait_groups = g;
    runtime->wait_group_count++; *out_id = id; runtime_unlock(runtime); return 0;
}
static int runtime_task_native_sync_wg_add(void *user, uint64_t task_id, uint64_t group_id,
                                            const uint64_t *ids, size_t count) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeWaitGroupTask **nodes = NULL, *e;
    FlatRuntimeWaitGroup *g; FlatTaskRecord *caller, *target; size_t i, j; int rc = -1;
    if (!runtime || !task_id || !group_id || !ids || !count || count > 4096) return -3;
    nodes = (FlatRuntimeWaitGroupTask **)calloc(count, sizeof *nodes); if (!nodes) return -1;
    for (i = 0; i < count; ++i) {
        nodes[i] = (FlatRuntimeWaitGroupTask *)calloc(1, sizeof *nodes[i]);
        if (!nodes[i]) goto done;
        nodes[i]->task_id = ids[i];
        for (j = 0; j < i; ++j) if (ids[j] == ids[i]) { rc = -4; goto done; }
    }
    runtime_lock(runtime); caller = runtime_find_task(runtime, task_id);
    g = runtime_find_wait_group_locked(runtime, group_id);
    if (!g) { rc = -2; goto unlock; }
    if (!caller || caller->cleanup_owned || caller->state != FLAT_TASK_RUNNING) goto unlock;
    if (g->closed) { rc = -5; goto unlock; }
    for (i = 0; i < count; ++i) {
        target = runtime_find_task(runtime, ids[i]);
        if (!target || target->cleanup_owned) { rc = -3; goto unlock; }
        for (e = g->tasks; e; e = e->next) if (e->task_id == ids[i]) { rc = -4; goto unlock; }
    }
    for (i = 0; i < count; ++i) {
        target = runtime_find_task(runtime, ids[i]); e = nodes[i]; nodes[i] = NULL;
        e->next = g->tasks; g->tasks = e; g->task_count++; g->remaining++;
        if (runtime_task_is_terminal(target))
            runtime_waitgroup_record_terminal(g, e, target->state, target->result.termination);
    }
    rc = 0;
unlock:
    runtime_unlock(runtime);
done:
    for (i = 0; i < count; ++i) {
        free(nodes[i]);
    }
    free(nodes);
    return rc;
}
static int runtime_task_native_sync_wg_close(void *user, uint64_t task_id, uint64_t group_id) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeWaitGroup *g; FlatTaskRecord *task; int rc = -1;
    if (!runtime || !task_id || !group_id) return -1;
    runtime_lock(runtime); task = runtime_find_task(runtime, task_id);
    g = runtime_find_wait_group_locked(runtime, group_id);
    if (!g) rc = -2;
    else if (task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING) {
        if (g->closed) rc = -3;
        else { g->closed = 1; runtime_waitgroup_wake_waiters_locked(runtime, g); rc = 0; }
    }
    runtime_unlock(runtime); return rc;
}
static int runtime_task_native_sync_wg_wait(void *user, uint64_t task_id, uint64_t group_id,
                                             FlatSyncWaitGroupResult *out) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeWaitGroup *g;
    FlatRuntimeWaitGroupTask *e; FlatRuntimeWaitGroupWaiter *w = NULL;
    FlatTaskRecord *task; FlatTaskId *blockers = NULL; size_t count = 0, i = 0; int rc = -1;
    if (!runtime || !task_id || !group_id || !out) return -1;
    memset(out, 0, sizeof *out); runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id); g = runtime_find_wait_group_locked(runtime, group_id);
    if (!g) { rc = -2; goto done; }
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) goto done;
    if (!g->closed) { rc = -3; goto done; }
    if (!g->remaining) {
        out->total = g->task_count; out->completed = g->completed_count;
        out->failed = g->failed_count; out->cancelled = g->cancelled_count;
        out->panicked = g->panicked_count;
        if (task->waiting_wait_group == g) {
            task->waiting_wait_group = NULL; if (g->active_waiters) g->active_waiters--;
        }
        if (!g->active_waiters) runtime_waitgroup_free_locked(runtime, g);
        rc = 0; goto done;
    }
    if (runtime_task_owns_channel_transaction(runtime, task_id)) { rc = -6; goto done; }
    for (e = g->tasks; e; e = e->next) if (!e->completed) {
        if (e->task_id == task_id) { rc = -4; goto done; }
        count++;
    }
    if (!count || count > SIZE_MAX / sizeof *blockers) goto done;
    blockers = (FlatTaskId *)calloc(count, sizeof *blockers); if (!blockers) goto done;
    for (e = g->tasks; e; e = e->next) if (!e->completed) {
        if (runtime_wait_would_cycle(runtime, task_id, e->task_id)) { rc = -5; goto done; }
        blockers[i++] = e->task_id;
    }
    w = (FlatRuntimeWaitGroupWaiter *)calloc(1, sizeof *w); if (!w) goto done;
    w->task_id = task_id;
    if (g->waiters_tail) g->waiters_tail->next = w; else g->waiters_head = w;
    g->waiters_tail = w; w = NULL; g->active_waiters++;
    task->waiting_wait_group = g; task->waiting_on = blockers[0];
    free(task->waiting_resource_blockers); task->waiting_resource_blockers = blockers;
    task->waiting_resource_blocker_count = count; blockers = NULL;
    task->waiting_channel_id = 0; task->waiting_mutex_id = 0;
    task->timer_waiting = 0; task->wake_at_ms = 0; RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task); rc = 1;
done:
    runtime_unlock(runtime); free(blockers); free(w); return rc;
}

static FlatRuntimeOnce *runtime_find_once_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeOnce *once;
    for (once = runtime ? runtime->once_values : NULL; once; once = once->next)
        if (once->id == id) return once;
    return NULL;
}

static void runtime_once_wake_waiters_locked(FlatRuntime *runtime, FlatRuntimeOnce *once) {
    FlatRuntimeOnceWaiter *w;
    if (!runtime || !once) return;
    w = once->waiters_head;
    once->waiters_head = once->waiters_tail = NULL;
    while (w) {
        FlatRuntimeOnceWaiter *next = w->next;
        FlatTaskRecord *task = runtime_find_task(runtime, w->task_id);
        if (task && task->waiting_once == once && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned) {
            task->waiting_on = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_enqueue_locked(runtime, task);
        } else if (once->active_waiters) {
            once->active_waiters--;
            if (task && task->waiting_once == once) task->waiting_once = NULL;
        }
        free(w);
        w = next;
    }
}

static void runtime_once_remove_waiter_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeOnce *once;
    FlatRuntimeOnceWaiter **link, *w;
    if (!runtime || !task || !(once = task->waiting_once)) return;
    for (link = &once->waiters_head; *link && (*link)->task_id != task->id;
         link = &(*link)->next) { }
    w = *link;
    if (w) {
        *link = w->next;
        if (once->waiters_tail == w) {
            FlatRuntimeOnceWaiter *tail = once->waiters_head;
            while (tail && tail->next) tail = tail->next;
            once->waiters_tail = tail;
        }
        free(w);
    }
    if (once->active_waiters) once->active_waiters--;
    task->waiting_once = NULL;
    task->waiting_on = 0;
}

static void runtime_once_task_finished_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeOnce *once;
    if (!runtime || !task || !runtime_task_is_terminal(task)) return;
    runtime_once_remove_waiter_locked(runtime, task);
    for (once = runtime->once_values; once; once = once->next) {
        if (once->state == 1 && once->owner_task_id == task->id) {
            if (task->state == FLAT_TASK_COMPLETED) once->state = 2;
            else once->state = 0;
            once->owner_task_id = 0;
            runtime_once_wake_waiters_locked(runtime, once);
        }
    }
}

static int runtime_task_native_sync_oc_create(void *user, uint64_t task_id, uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeOnce *once;
    FlatTaskRecord *task;
    uint64_t id;
    if (!runtime || !task_id || !out_id ||
        !(once = (FlatRuntimeOnce *)calloc(1, sizeof *once))) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        !runtime->next_mutex_id) {
        runtime_unlock(runtime);
        free(once);
        return -1;
    }
    id = runtime->next_mutex_id++;
    if (id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime);
        free(once);
        return -1;
    }
    once->id = id;
    once->next = runtime->once_values;
    runtime->once_values = once;
    runtime->once_count++;
    *out_id = id;
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_oc_enter(void *user, uint64_t task_id, uint64_t once_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeOnce *once;
    FlatRuntimeOnceWaiter *waiter;
    FlatTaskRecord *task;
    int rc = -1;
    if (!runtime || !task_id || !once_id) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    once = runtime_find_once_locked(runtime, once_id);
    if (!once) { rc = -2; goto done; }
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) goto done;
    if (task->waiting_once && task->waiting_once != once) goto done;
    if (task->waiting_once == once) {
        task->waiting_once = NULL;
        if (once->active_waiters) once->active_waiters--;
    }
    if (once->closed) { rc = -4; goto done; }
    if (once->state == 2) { rc = 0; goto done; }
    if (once->state == 1 && once->owner_task_id == task_id) { rc = -3; goto done; }
    /* The initializer is arbitrary VM code and may suspend. Do not enter it
     * while a Channel transaction is open, even when this caller would win. */
    if (runtime_task_owns_channel_transaction(runtime, task_id)) { rc = -5; goto done; }
    if (once->state == 0) {
        once->state = 1;
        once->owner_task_id = task_id;
        rc = 1;
        goto done;
    }
    if (runtime_wait_would_cycle(runtime, task_id, once->owner_task_id)) {
        rc = -6;
        goto done;
    }
    waiter = (FlatRuntimeOnceWaiter *)calloc(1, sizeof *waiter);
    if (!waiter) goto done;
    waiter->task_id = task_id;
    if (once->waiters_tail) once->waiters_tail->next = waiter;
    else once->waiters_head = waiter;
    once->waiters_tail = waiter;
    once->active_waiters++;
    task->waiting_once = once;
    task->waiting_on = once->owner_task_id;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = 0;
    task->timer_waiting = 0;
    task->wake_at_ms = 0;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    rc = 2;
done:
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_sync_oc_complete(void *user, uint64_t task_id, uint64_t once_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeOnce *once;
    FlatTaskRecord *task;
    int rc = -1;
    if (!runtime || !task_id || !once_id) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    once = runtime_find_once_locked(runtime, once_id);
    if (!once) rc = -2;
    else if (task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING &&
             once->state == 1 && once->owner_task_id == task_id) {
        once->state = 2;
        once->owner_task_id = 0;
        runtime_once_wake_waiters_locked(runtime, once);
        rc = 0;
    }
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_sync_oc_close(void *user, uint64_t task_id, uint64_t once_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeOnce **link, *once;
    FlatTaskRecord *task;
    int rc = -1;
    if (!runtime || !task_id || !once_id) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    for (link = &runtime->once_values; *link && (*link)->id != once_id;
         link = &(*link)->next) { }
    once = *link;
    if (!once) rc = -2;
    else if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING) rc = -1;
    else if (once->state == 1) rc = -3;
    else if (once->active_waiters) rc = -4;
    else {
        *link = once->next;
        if (runtime->once_count) runtime->once_count--;
        free(once);
        rc = 0;
    }
    runtime_unlock(runtime);
    return rc;
}

static FlatRuntimeAtomic *runtime_find_atomic_locked(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeAtomic *atomic_value;
    for (atomic_value = runtime ? runtime->atomic_values : NULL; atomic_value;
         atomic_value = atomic_value->next)
        if (atomic_value->id == id) return atomic_value;
    return NULL;
}

static int runtime_atomic_task_valid_locked(FlatRuntime *runtime, uint64_t task_id) {
    FlatTaskRecord *task = runtime_find_task(runtime, task_id);
    return task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING;
}

static int runtime_task_native_sync_at_create(void *user, uint64_t task_id, int64_t initial, uint64_t *out_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeAtomic *item;
    uint64_t id;
    if (!runtime || !task_id || !out_id || !(item = (FlatRuntimeAtomic *)calloc(1, sizeof *item))) return -1;
    runtime_lock(runtime);
    if (!runtime_atomic_task_valid_locked(runtime, task_id) || !runtime->next_mutex_id) {
        runtime_unlock(runtime); free(item); return -1;
    }
    id = runtime->next_mutex_id++;
    if (id > UINT64_C(9007199254740991)) { runtime_unlock(runtime); free(item); return -1; }
    item->id = id; item->value = initial; item->next = runtime->atomic_values;
    runtime->atomic_values = item; runtime->atomic_count++; *out_id = id;
    runtime_unlock(runtime); return 0;
}

static int runtime_task_native_sync_at_load(void *user, uint64_t task_id, uint64_t id, int64_t *out_value) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic *item; int rc = -1;
    if (!runtime || !task_id || !id || !out_value) return -1;
    runtime_lock(runtime); item = runtime_find_atomic_locked(runtime, id);
    if (runtime_atomic_task_valid_locked(runtime, task_id) && item) { *out_value = item->value; rc = 0; }
    runtime_unlock(runtime); return rc;
}

static int runtime_task_native_sync_at_store(void *user, uint64_t task_id, uint64_t id, int64_t value) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic *item; int rc = -1;
    if (!runtime || !task_id || !id) return -1;
    runtime_lock(runtime); item = runtime_find_atomic_locked(runtime, id);
    if (runtime_atomic_task_valid_locked(runtime, task_id) && item) { item->value = value; rc = 0; }
    runtime_unlock(runtime); return rc;
}

static int runtime_task_native_sync_at_add(void *user, uint64_t task_id, uint64_t id, int64_t delta, int64_t *out_value) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic *item; int rc = -1;
    if (!runtime || !task_id || !id || !out_value) return -1;
    runtime_lock(runtime); item = runtime_find_atomic_locked(runtime, id);
    if (runtime_atomic_task_valid_locked(runtime, task_id) && item) {
        if ((delta > 0 && item->value > INT64_MAX - delta) ||
            (delta < 0 && item->value < INT64_MIN - delta)) rc = -2;
        else { item->value += delta; *out_value = item->value; rc = 0; }
    }
    runtime_unlock(runtime); return rc;
}

static int runtime_task_native_sync_at_swap(void *user, uint64_t task_id, uint64_t id, int64_t value, int64_t *out_previous) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic *item; int rc = -1;
    if (!runtime || !task_id || !id || !out_previous) return -1;
    runtime_lock(runtime); item = runtime_find_atomic_locked(runtime, id);
    if (runtime_atomic_task_valid_locked(runtime, task_id) && item) {
        *out_previous = item->value; item->value = value; rc = 0;
    }
    runtime_unlock(runtime); return rc;
}

static int runtime_task_native_sync_at_swap_if(void *user, uint64_t task_id, uint64_t id, int64_t expected, int64_t desired, int *out_swapped) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic *item; int rc = -1;
    if (!runtime || !task_id || !id || !out_swapped) return -1;
    runtime_lock(runtime); item = runtime_find_atomic_locked(runtime, id);
    if (runtime_atomic_task_valid_locked(runtime, task_id) && item) {
        *out_swapped = item->value == expected;
        if (*out_swapped) item->value = desired;
        rc = 0;
    }
    runtime_unlock(runtime); return rc;
}

static int runtime_task_native_sync_at_close(void *user, uint64_t task_id, uint64_t id) {
    FlatRuntime *runtime = (FlatRuntime *)user; FlatRuntimeAtomic **link, *item; int rc = -1;
    if (!runtime || !task_id || !id) return -1;
    runtime_lock(runtime);
    if (!runtime_atomic_task_valid_locked(runtime, task_id)) goto at_close_done;
    for (link = &runtime->atomic_values; *link && (*link)->id != id; link = &(*link)->next) { }
    item = *link;
    if (!item) rc = -2;
    else { *link = item->next; if (runtime->atomic_count) runtime->atomic_count--; free(item); rc = 0; }
at_close_done:
    runtime_unlock(runtime); return rc;
}

static void runtime_resource_task_cleanup_locked(FlatRuntime *runtime,
                                                 FlatTaskRecord *task) {
    FlatRuntimeResourceLock *lock;
    if (!runtime || !task) return;
    if (task->waiting_resource_lock) {
        FlatRuntimeResourceLock *waiting = task->waiting_resource_lock;
        FlatRuntimeResourceWaiter **link;
        FlatRuntimeResourceWaiter *previous = NULL;
        for (link = &waiting->waiters_head; *link; ) {
            FlatRuntimeResourceWaiter *waiter = *link;
            if (waiter->task_id == task->id) {
                *link = waiter->next;
                if (waiting->waiters_tail == waiter) waiting->waiters_tail = previous;
                runtime_resource_waiter_free(waiter, 1);
                break;
            }
            previous = waiter;
            link = &waiter->next;
        }
        task->waiting_resource_lock = NULL;
        task->waiting_on = 0;
        free(task->waiting_resource_blockers);
        task->waiting_resource_blockers = NULL;
        task->waiting_resource_blocker_count = 0;
        runtime_resource_service_waiters_locked(runtime, waiting);
    }
    if (task->resource_handoff) {
        runtime_resource_waiter_free(task->resource_handoff, 0);
        task->resource_handoff = NULL;
        task->resource_handoff_lock = NULL;
    }
    free(task->waiting_resource_blockers);
    task->waiting_resource_blockers = NULL;
    task->waiting_resource_blocker_count = 0;
    for (lock = runtime->resource_locks; lock; lock = lock->next) {
        FlatRuntimeResourceKey **link = &lock->owned;
        int changed = 0;
        while (*link) {
            FlatRuntimeResourceKey *key = *link;
            if (key->owner_id == task->id) {
                *link = key->owned_next;
                key->request_next = NULL;
                key->owned_next = NULL;
                runtime_resource_keys_free(key);
                changed = 1;
            } else link = &key->owned_next;
        }
        if (changed) runtime_resource_service_waiters_locked(runtime, lock);
    }
}

static void runtime_rw_task_wait_cleanup_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    FlatRuntimeRWLock *lock;
    if (!runtime || !task) return;
    if (task->waiting_rw_lock) {
        lock = task->waiting_rw_lock;
        for (FlatRuntimeRWLockWaiter *w = lock->waiters_head; w; w = w->next) {
            if (w->task_id == task->id) {
                runtime_rw_waiter_remove_locked(lock, w);
                break;
            }
        }
        task->waiting_rw_lock = NULL;
        task->waiting_on = 0;
        free(task->waiting_resource_blockers);
        task->waiting_resource_blockers = NULL;
        task->waiting_resource_blocker_count = 0;
        runtime_rw_service_waiters_locked(runtime, lock);
    }
    if (task->rw_handoff_lock) {
        lock = task->rw_handoff_lock;
        if (task->rw_handoff_write) {
            if (lock->writer_id == task->id) lock->writer_id = 0;
        } else {
            FlatRuntimeRWLockReader **link;
            for (link = &lock->readers; *link && (*link)->task_id != task->id;
                 link = &(*link)->next) { }
            if (*link) {
                FlatRuntimeRWLockReader *reader = *link;
                *link = reader->next;
                free(reader);
                if (lock->reader_count) lock->reader_count--;
            }
        }
        task->rw_handoff_lock = NULL;
        task->rw_handoff_write = 0;
        runtime_rw_service_waiters_locked(runtime, lock);
    }

    /* A task may terminate after consuming a handoff, or after acquiring a
     * lock without ever reaching its explicit unlock. Read ownership is
     * safely released; abandoned write ownership poisons the lock because
     * the protected data may have been left inconsistent. */
    for (lock = runtime->rw_locks; lock; lock = lock->next) {
        FlatRuntimeRWLockReader **reader_link = &lock->readers;
        int released_reader = 0;
        while (*reader_link) {
            FlatRuntimeRWLockReader *reader = *reader_link;
            if (reader->task_id == task->id) {
                *reader_link = reader->next;
                free(reader);
                if (lock->reader_count) lock->reader_count--;
                released_reader = 1;
                continue;
            }
            reader_link = &reader->next;
        }
        if (lock->writer_id == task->id) {
            lock->writer_id = 0;
            lock->poisoned = 1;
            lock->recovering = 0;
        }
        if (released_reader || lock->poisoned)
            runtime_rw_service_waiters_locked(runtime, lock);
    }
}

static void runtime_mutex_task_cleanup_locked(FlatRuntime *runtime, FlatTaskRecord *task) {
    runtime_rw_task_wait_cleanup_locked(runtime, task);
    FlatRuntimeMutex *mutex;
    if (!runtime || !task) return;
    runtime_named_lock_task_cleanup_locked(runtime, task);
    runtime_resource_task_cleanup_locked(runtime, task);
    if (task->waiting_mutex_id != 0) {
        FlatRuntimeMutex *waiting = runtime_find_mutex_locked(runtime, task->waiting_mutex_id);
        if (waiting) (void)runtime_mutex_waiter_remove_locked(waiting, task->id);
        task->waiting_mutex_id = 0;
        task->waiting_on = 0;
    }
    task->mutex_handoff_id = 0;
    for (mutex = runtime->mutexes; mutex; mutex = mutex->next) {
        if (mutex->owner_id == task->id) {
            mutex->owner_id = 0;
            mutex->poisoned = 1;
            mutex->recovered = 0;
            (void)runtime_mutex_wake_next_locked(runtime, mutex);
        }
    }
}

static int runtime_mutex_close_internal(FlatRuntime *runtime, FlatTaskId task_id,
                                        uint64_t mutex_id) {
    FlatRuntimeMutex **link;
    FlatRuntimeMutex *mutex;
    FlatRuntimeMutexRef *ref;
    int other_users = 0;
    if (!runtime || mutex_id == 0) return -1;
    runtime_lock(runtime);
    for (link = &runtime->mutexes; *link && (*link)->id != mutex_id; link = &(*link)->next) { }
    mutex = *link;
    if (!mutex || mutex->owner_id != 0 || mutex->waiters_head) {
        runtime_unlock(runtime);
        return -1;
    }
    for (ref = mutex->users; ref; ref = ref->next)
        if (ref->task_id != task_id) { other_users = 1; break; }
    if (other_users) {
        runtime_unlock(runtime);
        return -1;
    }
    *link = mutex->next;
    if (runtime->mutex_count > 0) runtime->mutex_count--;
    runtime_unlock(runtime);
    while (mutex->users) {
        ref = mutex->users;
        mutex->users = ref->next;
        free(ref);
    }
    while (mutex->waiters_head) {
        FlatRuntimeMutexWaiter *waiter = mutex->waiters_head;
        mutex->waiters_head = waiter->next;
        free(waiter);
    }
    free(mutex);
    return 0;
}

static int runtime_task_native_sync_mx_create(void *user, uint64_t task_id,
                                              uint64_t *out_mutex_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeMutex *mutex;
    uint64_t id;
    if (!runtime || !out_mutex_id) return -1;
    mutex = (FlatRuntimeMutex *)calloc(1, sizeof *mutex);
    if (!mutex) return -1;
    runtime_lock(runtime);
    {
        FlatTaskRecord *task = runtime_find_task(runtime, task_id);
        if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
            runtime->next_mutex_id == 0) {
            runtime_unlock(runtime);
            free(mutex);
            return -1;
        }
    }
    id = runtime->next_mutex_id++;
    if (id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime);
        free(mutex);
        return -1;
    }
    mutex->id = id;
    if (runtime_mutex_add_user_locked(mutex, task_id) != 0) {
        runtime_unlock(runtime);
        free(mutex);
        return -1;
    }
    mutex->next = runtime->mutexes;
    runtime->mutexes = mutex;
    runtime->mutex_count++;
    runtime_unlock(runtime);
    *out_mutex_id = id;
    return 0;
}

/* Return 0 for an ordinary acquisition, 1 for scheduler wait/retry, 2 when
 * ownership was granted but the mutex is poisoned, and -1 for misuse. */
static int runtime_task_native_sync_mx_lock(void *user, uint64_t task_id,
                                            uint64_t mutex_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeMutex *mutex;
    FlatTaskRecord *task;
    FlatRuntimeMutexWaiter *waiter;
    int rc = -1;
    if (!runtime || task_id == 0 || mutex_id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    mutex = runtime_find_mutex_locked(runtime, mutex_id);
    if (!task || task->cleanup_owned || task->cancel_requested ||
        task->state != FLAT_TASK_RUNNING || !mutex ||
        runtime_mutex_add_user_locked(mutex, task_id) != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    if (mutex->owner_id == task_id) {
        if (task->mutex_handoff_id == mutex_id) {
            task->mutex_handoff_id = 0;
            rc = mutex->poisoned ? 2 : 0;
        } else rc = -1; /* Non-reentrant. */
        runtime_unlock(runtime);
        return rc;
    }
    if (mutex->owner_id == 0 && !mutex->waiters_head) {
        mutex->owner_id = task_id;
        rc = mutex->poisoned ? 2 : 0;
        runtime_unlock(runtime);
        return rc;
    }
    if (runtime_task_owns_channel_transaction(runtime, task_id) ||
        mutex->owner_id == 0 || runtime_wait_would_cycle(runtime, task_id, mutex->owner_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    waiter = (FlatRuntimeMutexWaiter *)calloc(1, sizeof *waiter);
    if (!waiter) {
        runtime_unlock(runtime);
        return -1;
    }
    waiter->task_id = task_id;
    if (mutex->waiters_tail) mutex->waiters_tail->next = waiter;
    else mutex->waiters_head = waiter;
    mutex->waiters_tail = waiter;
    task->waiting_on = mutex->owner_id;
    task->waiting_channel_id = 0;
    task->waiting_mutex_id = mutex_id;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

static int runtime_task_native_sync_mx_unlock(void *user, uint64_t task_id,
                                              uint64_t mutex_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeMutex *mutex;
    FlatTaskRecord *task;
    int rc = -1;
    if (!runtime || task_id == 0 || mutex_id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    mutex = runtime_find_mutex_locked(runtime, mutex_id);
    if (task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING && mutex &&
        mutex->owner_id == task_id && (!mutex->poisoned || mutex->recovered)) {
        mutex->owner_id = 0;
        if (mutex->poisoned && mutex->recovered) mutex->poisoned = 0;
        mutex->recovered = 0;
        task->mutex_handoff_id = 0;
        (void)runtime_mutex_wake_next_locked(runtime, mutex);
        rc = 0;
    }
    runtime_unlock(runtime);
    return rc;
}

static int runtime_task_native_sync_mx_close(void *user, uint64_t task_id,
                                             uint64_t mutex_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime || !runtime_task_is_running(runtime, task_id)) return -1;
    return runtime_mutex_close_internal(runtime, task_id, mutex_id);
}

static int runtime_task_native_sync_mx_state(void *user, uint64_t task_id,
                                             uint64_t mutex_id, int *out_state) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeMutex *mutex;
    FlatTaskRecord *task;
    if (!runtime || !out_state || task_id == 0 || mutex_id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    mutex = runtime_find_mutex_locked(runtime, mutex_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING || !mutex ||
        runtime_mutex_add_user_locked(mutex, task_id) != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    *out_state = mutex->poisoned ? (mutex->recovered ? 3 : 2) :
                 (mutex->owner_id ? 1 : 0);
    runtime_unlock(runtime);
    return 0;
}

static int runtime_task_native_sync_mx_recover(void *user, uint64_t task_id,
                                               uint64_t mutex_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatRuntimeMutex *mutex;
    FlatTaskRecord *task;
    int rc = -1;
    if (!runtime || task_id == 0 || mutex_id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    mutex = runtime_find_mutex_locked(runtime, mutex_id);
    if (task && !task->cleanup_owned && task->state == FLAT_TASK_RUNNING && mutex &&
        mutex->owner_id == task_id && mutex->poisoned && !mutex->recovered) {
        mutex->recovered = 1;
        rc = 0;
    }
    runtime_unlock(runtime);
    return rc;
}

int flat_runtime_task_start(FlatRuntime *runtime, FlatTaskId id) {
    FlatTaskRecord *task;
    int rc;
    if (!runtime || id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->worker_starting ||
        !task || task->cleanup_owned || task->cancel_requested ||
        task->state != FLAT_TASK_CREATED) {
        runtime_unlock(runtime);
        return -1;
    }
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
    rc = runtime_dispatch_enqueue_locked(runtime, task);
    if (rc < 0) RUNTIME_TASK_SET_STATE(task, FLAT_TASK_CREATED);
    runtime_unlock(runtime);
    return rc < 0 ? -1 : 0;
}

static FlatTaskRecord *runtime_next_transaction_runnable_locked(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    FlatTaskRecord *first = NULL;
    FlatTaskRecord *next = NULL;
    for (task = runtime->tasks; task; task = task->next) {
        if (task->cleanup_owned || task->state != FLAT_TASK_RUNNABLE ||
            !task->dispatch.queued || !runtime_task_owns_channel_transaction(runtime, task->id))
            continue;
        if (!first) first = task;
        if (task->id > runtime->last_scheduled_id && !next) next = task;
    }
    return next ? next : first;
}

static FlatTaskRecord *runtime_find_unqueued_runnable_locked(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    for (task = runtime->tasks; task; task = task->next) {
        if (!task->cleanup_owned && task->state == FLAT_TASK_RUNNABLE &&
            !task->dispatch.queued && !task->dispatch.worker_owned) return task;
    }
    return NULL;
}

int flat_runtime_task_wait(FlatRuntime *runtime, FlatTaskId waiter_id, FlatTaskId target_id) {
    FlatTaskRecord *waiter;
    FlatTaskRecord *target;
    if (!runtime || waiter_id == 0 || target_id == 0 || waiter_id == target_id) return -1;
    runtime_lock(runtime);
    waiter = runtime_find_task(runtime, waiter_id);
    target = runtime_find_task(runtime, target_id);
    if (!waiter || !target || waiter->cleanup_owned || target->cleanup_owned ||
        waiter->cancel_requested || target->cancel_requested ||
        waiter->state != FLAT_TASK_RUNNABLE ||
        runtime_task_owns_channel_transaction(runtime, waiter_id) ||
        runtime_wait_would_cycle(runtime, waiter_id, target_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    if (target->state == FLAT_TASK_COMPLETED || target->state == FLAT_TASK_FAILED ||
        target->state == FLAT_TASK_CANCELLED) {
        runtime_unlock(runtime);
        return 0; /* The dependency has already resolved. */
    }
    waiter->waiting_on = target_id;
    waiter->waiting_channel_id = 0;
    waiter->waiting_mutex_id = 0;
    RUNTIME_TASK_SET_STATE(waiter, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, waiter);
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_task_cancel_request(FlatRuntime *runtime, FlatTaskId id) {
    FlatTaskRecord *task;
    int rc = 0;
    if (!runtime || id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (!task) {
        rc = -1;
    } else if (runtime_task_is_terminal(task)) {
        rc = 1; /* A terminal outcome already won; never rewrite its result. */
    } else if (task->cleanup_owned && !task->cancel_requested) {
        /* Destruction or another cleanup operation already owns this task.
         * Do not publish a cancellation request that can no longer be acted on. */
        rc = -1;
    } else {
        /* Idempotent publication only. VM teardown is always scheduler-owned. */
        task->cancel_requested = 1;
    }
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    runtime_unlock(runtime);
    return rc;
}

int flat_runtime_task_cancel(FlatRuntime *runtime, FlatTaskId id) {
    FlatTaskRecord *task;
    FlatTaskState previous_state;
    FlatVmResult cancel_result;
    int cancel_rc;
    if (!runtime || id == 0) return -1;

    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (!task || runtime->worker_starting || task->cleanup_owned || task->dispatch.worker_owned ||
        (task->state != FLAT_TASK_CREATED &&
         task->state != FLAT_TASK_RUNNABLE &&
         task->state != FLAT_TASK_WAITING)) {
        runtime_unlock(runtime);
        return -1;
    }
    previous_state = task->state;
    task->cleanup_owned = 1;
    /* Let task.wait() distinguish cancellation teardown from task destruction. */
    task->cancel_requested = 1;
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);

    /* VM cancellation destroys VM-owned resources (including DOM/Lexbor state).
     * Never hold scheduler_mutex while performing that teardown. Keep the wait
     * edge/reference published until cancellation succeeds so its target cannot
     * be destroyed while this operation is still fallible. */
    memset(&cancel_result, 0, sizeof cancel_result);
    cancel_rc = flat_vm_cancel(task->vm, &cancel_result);

    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (!task || !task->cleanup_owned) {
        runtime_unlock(runtime);
        return -1;
    }
    if (cancel_rc != 0) {
        task->cleanup_owned = 0;
        task->cancel_requested = 0;
        if (previous_state == FLAT_TASK_RUNNABLE) {
            (void)runtime_dispatch_enqueue_locked(runtime, task);
        } else if (previous_state == FLAT_TASK_WAITING && task->waiting_mutex_id != 0) {
            /* The waiter remains linked to its mutex; a later unlock will wake it. */
        } else if (previous_state == FLAT_TASK_WAITING && task->waiting_on != 0) {
            FlatTaskRecord *target = runtime_find_task(runtime, task->waiting_on);
            if (!target || target->state == FLAT_TASK_COMPLETED ||
                target->state == FLAT_TASK_FAILED || target->state == FLAT_TASK_CANCELLED) {
                task->waiting_on = 0;
                task->waiting_channel_id = 0;
            task->waiting_mq_queue_id = 0; task->waiting_mq_order = 0; task->waiting_mq_send = 0; task->mq_receive_deadline_ms = 0; task->mq_receive_timed_out = 0;
                RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
                (void)runtime_dispatch_enqueue_locked(runtime, task);
            }
        } else if (previous_state == FLAT_TASK_WAITING && task->waiting_channel_id != 0) {
            FlatChannel *channel = runtime_find_channel(runtime, task->waiting_channel_id);
            int available = 0;
            if (channel) {
                flat_channel_lock(channel);
                available = !channel->transaction_locked ||
                            channel->transaction_owner == task->id;
                flat_channel_unlock(channel);
            }
            if (!channel || available) {
                task->waiting_on = 0;
                task->waiting_channel_id = 0;
            task->waiting_mq_queue_id = 0; task->waiting_mq_order = 0; task->waiting_mq_send = 0; task->mq_receive_deadline_ms = 0; task->mq_receive_timed_out = 0;
                RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
                (void)runtime_dispatch_enqueue_locked(runtime, task);
            }
        }
        runtime_unlock(runtime);
        return -1;
    }
    task->result = cancel_result;
    runtime_waitgroup_remove_waiter_locked(runtime, task);
    task->waiting_barrier = NULL;
    runtime_once_remove_waiter_locked(runtime, task);
    if (task->waiting_event_subscription_id) {
        FlatRuntimeEventSubscription *wait_sub;
        for (wait_sub = runtime->event_subscriptions; wait_sub; wait_sub = wait_sub->next)
            if (wait_sub->id == task->waiting_event_subscription_id) break;
        runtime_event_wait_clear_locked(wait_sub, task);
    }
    runtime_dblm_wait_clear_locked(task);
    task->cancel_requested = 0;
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mq_queue_id = 0;
    task->waiting_mq_order = 0;
    task->waiting_mq_send = 0;
    task->waiting_tcp_socket_id = 0;
    task->waiting_tcp_events = 0;
    task->mq_receive_deadline_ms = 0;
    task->mq_receive_timed_out = 0;
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_abort_task_channel_transactions_locked(runtime, id);
    runtime_mutex_task_cleanup_locked(runtime, task);
    runtime_release_task_channel_refs_locked(runtime, id);
    runtime_release_task_mutex_refs_locked(runtime, id);
    runtime_release_task_resource_refs_locked(runtime, id);
    runtime_release_task_rw_refs_locked(runtime, id);
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_CANCELLED);
#ifdef FLAT_WASM_BUILD
    runtime_wasm_record_task_history_locked(task);
#endif
    runtime_waitgroup_task_finished_locked(runtime, task);
    runtime_barrier_task_finished_locked(runtime, task);
    runtime_once_task_finished_locked(runtime, task);
    runtime_event_handler_task_finished_locked(runtime, task);
    task->cleanup_owned = 0;
    runtime_wake_waiters_locked(runtime, id);
    runtime_unlock(runtime);
    return 0;
}

/* Caller holds scheduler_mutex. A serial subscription advances only after the
 * previous handler task reaches a terminal state (including cancellation). */
static void runtime_event_handler_task_finished_locked(FlatRuntime *runtime,
                                                        FlatTaskRecord *task) {
    FlatRuntimeEventSubscription *sub;
    if (!runtime || !task) return;
    /* Every unsettled delivery owned by this task (whether claimed by direct
     * mq.receive() or by task.spawnFor()) transitions on terminal cleanup. A
     * task may own more than one delivery, so enumerate the queue-owned set. */
    if (task->mq_owned_delivery_count || task->mq_delivery_queue_id) {
      {
        FlatMqNoReplyReason reason = FLAT_MQ_NO_REPLY_FAIL;
        FlatRuntimeMqEntry *entry;
        if (task->result.termination == FLAT_TERM_OK || task->result.termination == FLAT_TERM_COMPLETE)
            reason = FLAT_MQ_NO_REPLY_OK;
        else if (task->result.termination == FLAT_TERM_PANIC)
            reason = FLAT_MQ_NO_REPLY_PANIC;
        else if (task->result.termination == FLAT_TERM_CANCELLED || task->state == FLAT_TASK_CANCELLED)
            reason = FLAT_MQ_NO_REPLY_CANCEL;
        for (entry = runtime->mq_queues; entry; entry = entry->next) {
            FlatRuntimeMqEntry *dlq_entry = entry->dead_letter_queue_id
                ? runtime_mq_find_locked(runtime, entry->dead_letter_queue_id) : NULL;
            uint64_t *message_ids = NULL;
            size_t message_count = 0, i;
            if (flat_mq_inflight_ids(entry->queue, task->id, &message_ids, &message_count) != 0)
                continue;
            for (i = 0; i < message_count; ++i) {
                if (flat_mq_no_reply_with_dlq(entry->queue,
                        dlq_entry ? dlq_entry->queue : NULL,
                        message_ids[i], task->id, reason) == 0) {
                    runtime_wake_mq_waiters_locked(runtime, entry->id, 1, 0);
                    runtime_wake_mq_waiters_locked(runtime, entry->id, 2, 0);
                    if (dlq_entry)
                        runtime_wake_mq_waiters_locked(runtime, dlq_entry->id, 2, 0);
                }
            }
            free(message_ids);
        }
        task->mq_delivery_queue_id = 0;
        task->mq_delivery_message_id = 0;
        task->mq_owned_delivery_count = 0;
      }
    }
    if (!task->event_handler_accounted || task->event_subscription_id == 0) return;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == task->event_subscription_id) break;
    if (sub) {
        if (sub->active_handlers) sub->active_handlers--;
        if (task->event_handler_started && sub->completed_count != UINT64_MAX)
            sub->completed_count++;
        sub->last_activity_ms = runtime_monotonic_ms();
        runtime_event_advance_settled_locked(runtime, sub);
        runtime_event_wake_waiters_locked(runtime, sub);
    }
    task->event_handler_accounted = 0;
}

/* Caller holds scheduler_mutex. Cancellation becomes terminal only after VM
 * teardown and task-owned Channel cleanup have completed. */
static void runtime_cancel_commit_locked(FlatRuntime *runtime, FlatTaskRecord *task,
                                         const FlatVmResult *cancel_result) {
    task->result = *cancel_result;
    runtime_waitgroup_remove_waiter_locked(runtime, task);
    task->waiting_barrier = NULL;
    runtime_once_remove_waiter_locked(runtime, task);
    if (task->waiting_event_subscription_id) {
        FlatRuntimeEventSubscription *wait_sub;
        for (wait_sub = runtime->event_subscriptions; wait_sub; wait_sub = wait_sub->next)
            if (wait_sub->id == task->waiting_event_subscription_id) break;
        runtime_event_wait_clear_locked(wait_sub, task);
    }
    task->waiting_on = 0;
    task->waiting_channel_id = 0;
    task->waiting_mq_queue_id = 0;
    task->waiting_mq_order = 0;
    task->waiting_mq_send = 0;
    task->mq_receive_deadline_ms = 0;
    task->mq_receive_timed_out = 0;
    task->timer_waiting = 0;
    task->wake_at_ms = 0;
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_abort_task_channel_transactions_locked(runtime, task->id);
    runtime_mutex_task_cleanup_locked(runtime, task);
    runtime_release_task_channel_refs_locked(runtime, task->id);
    runtime_release_task_mutex_refs_locked(runtime, task->id);
    runtime_release_task_resource_refs_locked(runtime, task->id);
            runtime_release_task_rw_refs_locked(runtime, task->id);
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_CANCELLED);
#ifdef FLAT_WASM_BUILD
    runtime_wasm_record_task_history_locked(task);
#endif
    runtime_waitgroup_task_finished_locked(runtime, task);
    runtime_barrier_task_finished_locked(runtime, task);
    runtime_once_task_finished_locked(runtime, task);
    runtime_event_handler_task_finished_locked(runtime, task);
    task->cancel_requested = 0;
    task->cleanup_owned = 0;
    runtime_wake_waiters_locked(runtime, task->id);
}

static int runtime_task_is_terminal(const FlatTaskRecord *task) {
    return task && (task->state == FLAT_TASK_COMPLETED ||
                    task->state == FLAT_TASK_FAILED ||
                    task->state == FLAT_TASK_CANCELLED);
}

#ifdef FLAT_WASM_BUILD
static void runtime_wasm_record_task_history_locked(FlatTaskRecord *task) {
    FlatRuntimeTaskHistoryTelemetry *item;
    uint64_t now;
    if (!runtime_wasm_task_history_enabled || !task || task->history_recorded ||
        !runtime_task_is_terminal(task)) return;
    task->history_recorded = 1;
    now = runtime_monotonic_ms();
    if (runtime_wasm_task_history_count == FLAT_WASM_TASK_HISTORY_CAPACITY) {
        item = &runtime_wasm_task_history[runtime_wasm_task_history_next];
        runtime_wasm_task_history_next = (runtime_wasm_task_history_next + 1) % FLAT_WASM_TASK_HISTORY_CAPACITY;
        runtime_wasm_task_history_dropped++;
    } else {
        item = &runtime_wasm_task_history[(runtime_wasm_task_history_next +
            runtime_wasm_task_history_count) % FLAT_WASM_TASK_HISTORY_CAPACITY];
        runtime_wasm_task_history_count++;
    }
    memset(item, 0, sizeof *item);
    item->id = task->id;
    item->state = (int)task->state;
    item->termination = (int)task->result.termination;
    memcpy(item->diagnostic, task->result.diagnostic, sizeof item->diagnostic - 1);
    item->diagnostic[sizeof item->diagnostic - 1] = '\0';
    item->duration_ms = now >= task->created_at_ms ? now - task->created_at_ms : 0;
    item->source_subscription_id = task->event_handler_accounted ? task->event_subscription_id : 0;
    item->waiting_on = task->waiting_on;
    item->wait_reason = task->timer_waiting ? 1 : (task->mq_delivery_queue_id ? 2 :
        (task->event_handler_accounted ? 3 : (task->waiting_on ? 4 : 0)));
    item->event_count = task->lifecycle_event_count;
    item->events_dropped = task->lifecycle_events_dropped;
    {
        size_t event_index;
        for (event_index = 0; event_index < task->lifecycle_event_count; ++event_index) {
            size_t source_index = (task->lifecycle_event_next + event_index) % 16u;
            item->events[event_index] = task->lifecycle_events[source_index];
        }
    }
}
#endif

/* Convert one pending event into a normal runnable task. */
static int runtime_dispatch_one_event_handler(FlatRuntime *runtime) {
    FlatRuntimeEventSubscription *sub;
    FlatEventSubscriptionId id = 0;
    const FlatBytecode *bc = NULL;
    char label[FGIR_MAX_LABEL];
    FlatCollectionPool *snap_coll = NULL;
    FlatStringPool *snap_pool = NULL;
    FlatValue *snap_args = NULL;
    size_t arg_count = 0, i;
    uint64_t task_id = 0;
    int rc;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime);
        return 0;
    }
    {
        FlatRuntimeMqEntry *mq_entry;
        uint64_t now_ms = runtime_monotonic_ms();
        for (mq_entry = runtime->mq_queues; mq_entry; mq_entry = mq_entry->next) {
            size_t promoted = flat_mq_promote_due(mq_entry->queue, now_ms);
            if (promoted) runtime_wake_mq_waiters_locked(runtime, mq_entry->id, 2, 1);
        }
    }
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        int has_event = sub->head != NULL;
        if (!has_event && strcmp(sub->source_kind, "mq") == 0 &&
            strcmp(sub->event_name, "message") == 0) {
            FlatRuntimeMqEntry *mq_entry = runtime_mq_find_locked(runtime, sub->source_id);
            has_event = mq_entry && flat_mq_count(mq_entry->queue) > 0;
        }
        if (!sub->cancel_requested && sub->handler_bc && has_event &&
            !sub->dispatching && !sub->handler_dispatching &&
            sub->active_handlers < sub->max_active) break;
    }
    if (!sub) { runtime_unlock(runtime); return 0; }
    sub->handler_dispatching = 1;
    id = sub->id;
    bc = sub->handler_bc;
    snprintf(label, sizeof label, "%s", sub->handler_label);
    arg_count = sub->bound_arg_count;
    if (arg_count) {
        snap_coll = flat_coll_create();
        snap_pool = flat_pool_create();
        snap_args = (FlatValue *)calloc(arg_count, sizeof *snap_args);
        if (!snap_coll || !snap_pool || !snap_args) {
            sub->handler_dispatching = 0;
            runtime_unlock(runtime);
            rc = -1;
            goto done;
        }
        for (i = 0; i < arg_count; ++i) {
            if (flat_value_deep_copy_between(&sub->bound_args[i], &snap_args[i],
                                             sub->bound_coll, sub->bound_pool, NULL,
                                             snap_coll, snap_pool, NULL) != 0) {
                sub->handler_dispatching = 0;
                runtime_unlock(runtime);
                rc = -1;
                goto done;
            }
        }
    }
    runtime_unlock(runtime);
    rc = flat_runtime_event_spawn_next(runtime, id, bc, label, snap_args, arg_count,
                                       snap_coll, snap_pool, NULL, &task_id);
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next)
        if (sub->id == id) break;
    if (sub) {
        sub->handler_dispatching = 0;
        if (sub->cancel_requested && !sub->dispatching)
            runtime_event_discard_queue_locked(sub);
        sub->last_activity_ms = runtime_monotonic_ms();
        runtime_event_advance_settled_locked(runtime, sub);
        runtime_event_wake_waiters_locked(runtime, sub);
    }
    runtime_unlock(runtime);
done:
    if (snap_args) for (i = 0; i < arg_count; ++i)
        flat_value_release(snap_coll, snap_pool, &snap_args[i]);
    free(snap_args);
    if (snap_coll) flat_coll_destroy(snap_coll);
    if (snap_pool) flat_pool_destroy(snap_pool);
    return rc < 0 ? -1 : rc;
}

#if FLAT_WITH_UIBASH
/* Poll only when an entered terminal has at least one UIBASH event subscriber.
 * The scheduler owns cadence; a runtime-local gate prevents multiple workers
 * from polling the process terminal concurrently. */
static int runtime_uibash_has_subscriber_locked(FlatRuntime *runtime, uint64_t term_id) {
    FlatRuntimeEventSubscription *sub;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (sub->source_id == term_id && !sub->cancel_requested &&
            strcmp(sub->source_kind, FLAT_UIBASH_EVENT_SOURCE_KIND) == 0 &&
            (strcmp(sub->event_name, FLAT_UIBASH_EVENT_INPUT_READY) == 0 ||
             strcmp(sub->event_name, FLAT_UIBASH_EVENT_RESIZE) == 0 ||
             strcmp(sub->event_name, FLAT_UIBASH_EVENT_EOF) == 0)) return 1;
    }
    return 0;
}

static FlatRuntimeEventSubscription *runtime_uibash_find_draw_subscription_locked(
    FlatRuntime *runtime, uint64_t term_id) {
    FlatRuntimeEventSubscription *sub;
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        if (!sub->cancel_requested && sub->source_id == term_id &&
            strcmp(sub->source_kind, FLAT_UIBASH_EVENT_SOURCE_KIND) == 0 &&
            strcmp(sub->event_name, FLAT_UIBASH_EVENT_DRAW) == 0) return sub;
    }
    return NULL;
}

static int runtime_uibash_poll_once(FlatRuntime *runtime) {
    FlatUibashCore *core;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint32_t term_id = 0;
    unsigned events = 0;
    size_t bytes = 0;
    uint64_t redraw_generation = 0;
    uint64_t draw_subscription_id = 0;
    int active, should_poll_input, redraw_claim, rc = 0;

    if (!runtime || !runtime->uibash_core) return 0;
    core = runtime->uibash_core;
    active = flat_uibash_terminal_active(core, &term_id);
    if (active <= 0) return active < 0 ? -1 : 0;

    runtime_lock(runtime);
    should_poll_input = runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
                        !runtime->uibash_poll_active &&
                        flat_uibash_term_is_eof(core, term_id) == 0 &&
                        runtime_uibash_has_subscriber_locked(runtime, term_id);
    if (should_poll_input) runtime->uibash_poll_active = 1;

    /* A draw callback is a normal FlatL event task. Do not start another frame
     * while the previous draw handler is still running. Once its delivery
     * sequence settles, this poll owns the claimed frame and may flush it. */
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        redraw_claim = 0;
    } else if (runtime->uibash_draw_pending) {
        FlatRuntimeEventSubscription *sub;
        for (sub = runtime->event_subscriptions; sub; sub = sub->next)
            if (sub->id == runtime->uibash_draw_subscription_id) break;
        /* Cancellation prevents new dispatches, but an already-running draw
         * task still owns the frame until its accepted event sequence settles.
         * Never render/flush concurrently with that task merely because
         * cancel_requested became true. */
        if (!sub || sub->settled_through >= runtime->uibash_draw_watermark) {
            redraw_generation = runtime->uibash_draw_generation;
            runtime->uibash_draw_pending = 0;
            runtime->uibash_draw_subscription_id = 0;
            runtime->uibash_draw_watermark = 0;
            runtime->uibash_draw_generation = 0;
            redraw_claim = 2;
        } else {
            redraw_claim = 0;
        }
    } else {
        redraw_claim = flat_uibash_redraw_begin(core, term_id, runtime_monotonic_ms(),
                                                &redraw_generation);
        if (redraw_claim == 1) {
            FlatRuntimeEventSubscription *sub =
                runtime_uibash_find_draw_subscription_locked(runtime, term_id);
            if (sub) draw_subscription_id = sub->id;
        }
    }
    runtime_unlock(runtime);

    if (should_poll_input) {
        coll = flat_coll_create();
        pool = flat_pool_create();
        if (!coll || !pool) rc = -1;
        else rc = flat_uibash_event_poll_input(runtime, core, term_id, coll, pool,
                                                NULL, &events, &bytes);
        if (coll) flat_coll_destroy(coll);
        if (pool) flat_pool_destroy(pool);
        runtime_lock(runtime);
        runtime->uibash_poll_active = 0;
        runtime_unlock(runtime);
        if (rc < 0) {
            if (redraw_claim == 1) {
                runtime_lock(runtime);
                (void)flat_uibash_redraw_cancel(core, term_id, redraw_generation);
                runtime_unlock(runtime);
            }
            return rc;
        }
    }

    if (redraw_claim < 0) return -1;
    if (redraw_claim == 1 && draw_subscription_id != 0) {
        FlatValue payload;
        int publish_rc;
        uint64_t watermark = 0;
        memset(&payload, 0, sizeof payload);
        coll = flat_coll_create();
        pool = flat_pool_create();
        if (!coll || !pool || flat_value_set_number(&payload, (double)redraw_generation) != 0) {
            if (coll) flat_coll_destroy(coll);
            if (pool) flat_pool_destroy(pool);
            runtime_lock(runtime);
            (void)flat_uibash_redraw_cancel(core, term_id, redraw_generation);
            runtime_unlock(runtime);
            return -1;
        }
        publish_rc = flat_runtime_event_publish(runtime, term_id,
            FLAT_UIBASH_EVENT_SOURCE_KIND, FLAT_UIBASH_EVENT_DRAW,
            &payload, coll, pool, NULL);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
        if (publish_rc < 0) {
            runtime_lock(runtime);
            (void)flat_uibash_redraw_cancel(core, term_id, redraw_generation);
            runtime_unlock(runtime);
            return -1;
        }
        if (publish_rc > 0) {
            runtime_lock(runtime);
            {
                FlatRuntimeEventSubscription *sub;
                for (sub = runtime->event_subscriptions; sub; sub = sub->next)
                    if (!sub->cancel_requested && sub->source_id == term_id &&
                        strcmp(sub->source_kind, FLAT_UIBASH_EVENT_SOURCE_KIND) == 0 &&
                        strcmp(sub->event_name, FLAT_UIBASH_EVENT_DRAW) == 0) break;
                if (sub && sub->accepted_sequence != 0)
                    watermark = sub->accepted_sequence;
                if (watermark != 0) {
                    runtime->uibash_draw_pending = 1;
                    runtime->uibash_draw_subscription_id = sub->id;
                    runtime->uibash_draw_watermark = watermark;
                    runtime->uibash_draw_generation = redraw_generation;
                }
            }
            runtime_unlock(runtime);
            if (watermark != 0) return 0;
        }
    }

    if (redraw_claim == 1 || redraw_claim == 2) {
        size_t written = 0, pending = 0;
        int flush_rc = 0;
        runtime_lock(runtime);
        /* Registered native operations run first; a FlatL draw event, when
         * present, has already completed as a normal scheduler task. */
        flush_rc = flat_uibash_render_execute(core, term_id);
        if (flush_rc == 0) {
            do {
                written = 0;
                flush_rc = flat_uibash_output_flush(core, term_id, &written);
                if (flush_rc != 0 || written == 0) break;
                pending = flat_uibash_output_pending(core, term_id);
            } while (pending != 0);
        }
        pending = flat_uibash_output_pending(core, term_id);
        if (flush_rc == 0) {
            if (flat_uibash_redraw_finish(core, term_id, redraw_generation,
                                           runtime_monotonic_ms()) < 0)
                flush_rc = -1;
            if (pending != 0 && flat_uibash_redraw_invalidate(core, term_id) != 0)
                flush_rc = -1;
        } else {
            (void)flat_uibash_redraw_cancel(core, term_id, redraw_generation);
        }
        runtime_unlock(runtime);
        if (flush_rc != 0) return -1;
    }
    return 0;
}

static int runtime_uibash_has_pollable_session(FlatRuntime *runtime) {
    uint32_t term_id = 0;
    int active, has_input, has_output, has_redraw;
    if (!runtime || !runtime->uibash_core) return 0;
    active = flat_uibash_terminal_active(runtime->uibash_core, &term_id);
    if (active <= 0) return active;
    runtime_lock(runtime);
    has_input = runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
                flat_uibash_term_is_eof(runtime->uibash_core, term_id) == 0 &&
                runtime_uibash_has_subscriber_locked(runtime, term_id);
    has_output = runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
                 flat_uibash_output_pending(runtime->uibash_core, term_id) != 0;
    has_redraw = runtime->lifecycle == FLAT_RUNTIME_RUNNING &&
                 flat_uibash_redraw_is_dirty(runtime->uibash_core, term_id) == 1;
    runtime_unlock(runtime);
    return has_input || has_output || has_redraw;
}
#endif

static int runtime_schedule_internal(FlatRuntime *runtime, uint64_t quantum,
                                     uint64_t max_quanta, uint64_t *out_quanta,
                                     int worker_mode) {
    uint64_t turns = 0;
    int scheduler_error = 0;
    if (out_quanta) *out_quanta = 0;
    if (!runtime || quantum == 0) return -1;

    runtime_lock(runtime);
    if (runtime->lifecycle == FLAT_RUNTIME_STOPPED ||
        (worker_mode ? (!runtime->workers_started || runtime->worker_stop) :
                       (runtime->schedule_active != 0 || runtime->workers_started))) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime->schedule_active++;
    runtime->active_runs++;
    runtime_unlock(runtime);

    while (max_quanta == 0 || turns < max_quanta) {
        uint64_t idle_wake_epoch = flat_ready_queue_wake_epoch(&runtime->ready_queue);
        FlatTaskRecord *task;
        FlatVmResult result;
        uint64_t dispatch_token = 0;
        int rc;
        int requeue = 0;
        int cancellation_cleanup = 0;
        uint64_t sleep_delay_ms = UINT64_MAX;

#if FLAT_WITH_UIBASH
        /* Poll an entered UIBASH terminal before dispatching queued handlers.
         * The operation is nonblocking and serialized across scheduler workers. */
        rc = runtime_uibash_poll_once(runtime);
        if (rc < 0) { scheduler_error = 1; break; }
#endif
#if FLAT_WITH_WS_SERVER
        /* Convert one native WebSocket lifecycle/data record into a socket
         * broker event before normal event-handler task dispatch. */
        rc = runtime_ws_dispatch_broker_event(runtime);
        if (rc < 0) { scheduler_error = 1; break; }
#endif
        /* Reclaim graceful event cancellations after their active handlers drain. */
        if (runtime_event_prune_cancelled(runtime) != 0) { scheduler_error = 1; break; }
        /* Native WebView callbacks only enqueue bounded JSON. Construct FlatValues
         * and publish the event here, on a scheduler thread, never on the UI thread. */
        rc = runtime_uiweb_dispatch_event(runtime);
        if (rc < 0) { scheduler_error = 1; break; }
        /* Convert one pending external event into a normal runnable task. */
        rc = runtime_dispatch_one_event_handler(runtime);
        if (rc < 0) { scheduler_error = 1; break; }

        /* Queue pop and dispatch claim share scheduler_mutex with every state
         * transition. This prevents a popped stale ID from being reused after a
         * WAITING -> RUNNABLE cycle. The queue mutex is always released before
         * any worker would acquire scheduler_mutex in the future. */
        runtime_lock(runtime);
        runtime_wake_sleepers_locked(runtime, runtime_monotonic_ms());
        /* CREATED, RUNNABLE and WAITING tasks can be claimed for cleanup without
         * executing another bytecode instruction. A RUNNING task is cleaned by
         * its current owner after flat_vm_step() returns below. */
        for (task = runtime->tasks; task; task = task->next) {
            if (task->cancel_requested && !task->cleanup_owned &&
                !task->dispatch.worker_owned && !runtime_task_is_terminal(task)) {
                task->cleanup_owned = 1;
                runtime_dispatch_dequeue_locked(runtime, task);
                cancellation_cleanup = 1;
                break;
            }
        }
        if (cancellation_cleanup) {
            runtime_unlock(runtime);
            memset(&result, 0, sizeof result);
            rc = flat_vm_cancel(task->vm, &result);
            runtime_lock(runtime);
            if (rc == 0) {
                runtime_cancel_commit_locked(runtime, task, &result);
            } else {
                if (runtime->lifecycle != FLAT_RUNTIME_CANCELLING)
                    task->cancel_requested = 0;
                task->cleanup_owned = 0;
                if (task->state == FLAT_TASK_RUNNABLE)
                    (void)runtime_dispatch_enqueue_locked(runtime, task);
                scheduler_error = 1;
            }
            runtime_unlock(runtime);
            if (scheduler_error) break;
            turns++;
            continue;
        }
        task = runtime_next_transaction_runnable_locked(runtime);
        if (task) {
            (void)flat_ready_queue_remove(&runtime->ready_queue, task->id);
            if (flat_task_dispatch_claim(&task->dispatch, &dispatch_token) != 0) {
                scheduler_error = 1;
                runtime_unlock(runtime);
                break;
            }
        } else {
            for (;;) {
                uint64_t queued_id = 0;
                int pop_rc = flat_ready_queue_try_pop(&runtime->ready_queue, &queued_id);
                if (pop_rc < 0) {
                    scheduler_error = 1;
                    break;
                }
                if (pop_rc == 0) {
                    FlatTaskRecord *unpublished = runtime_find_unqueued_runnable_locked(runtime);
                    if (unpublished) {
                        if (runtime_dispatch_enqueue_locked(runtime, unpublished) < 0)
                            scheduler_error = 1;
                        else continue;
                    }
                    break;
                }
                task = runtime_find_task(runtime, queued_id);
                if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNABLE ||
                    !task->dispatch.queued) {
                    /* Defensive stale entry: state remains authoritative. */
                    continue;
                }
                if (flat_task_dispatch_claim(&task->dispatch, &dispatch_token) != 0) {
                    scheduler_error = 1;
                    break;
                }
                break;
            }
        }
        if (scheduler_error || !task) {
            if (!scheduler_error && max_quanta == 0)
                sleep_delay_ms = runtime_next_sleep_delay_locked(runtime,
                                                                 runtime_monotonic_ms());
            {
                int wait_external = !scheduler_error && max_quanta == 0 &&
                    runtime->activity_lease_count != 0 &&
                    (runtime->lifecycle == FLAT_RUNTIME_RUNNING ||
                     runtime->lifecycle == FLAT_RUNTIME_DRAINING);
                runtime_unlock(runtime);
                if (scheduler_error) break;
#if FLAT_WITH_UIBASH
                if (max_quanta == 0 &&
                    runtime_uibash_has_pollable_session(runtime)) {
                    /* Pollable UIBASH work must keep the scheduler making
                     * progress even while another external activity lease is
                     * held. In particular, do not park indefinitely on the
                     * ready queue: terminal input and redraw are polled here. */
                    runtime_idle_wait_ms(10u);
                    continue;
                }
#endif
                /* A native sleep timer is scheduler-owned work, not an
                 * external activity lease. Never wait indefinitely for the
                 * ready queue while a timer must be revisited. */
                if (sleep_delay_ms != UINT64_MAX) {
                    runtime_idle_wait_ms(sleep_delay_ms > 10u ? 10u :
                                         (sleep_delay_ms == 0 ? 1u : sleep_delay_ms));
                    continue;
                }
                if (wait_external) {
                    int wait_rc = flat_ready_queue_wait_since(&runtime->ready_queue,
                                                              idle_wake_epoch);
                    if (wait_rc < 0) { scheduler_error = 1; break; }
                    if (wait_rc == 0) break;
                    continue;
                }
            }
            if (sleep_delay_ms != UINT64_MAX) {
                /* There is no runnable work; sleep briefly and re-check the
                 * monotonic timer/ready queue. Other runnable tasks are never
                 * delayed because this path is reached only after queue drain. */
                runtime_idle_wait_ms(sleep_delay_ms > 10u ? 10u :
                                     (sleep_delay_ms == 0 ? 1u : sleep_delay_ms));
                continue;
            }
            break;
        }
        RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNING);
        if (task->event_handler_accounted && !task->event_handler_started) {
            FlatRuntimeEventSubscription *event_sub;
            task->event_handler_started = 1;
            for (event_sub = runtime->event_subscriptions; event_sub; event_sub = event_sub->next)
                if (event_sub->id == task->event_subscription_id) break;
            if (event_sub) {
                if (event_sub->started_count != UINT64_MAX) event_sub->started_count++;
                event_sub->last_activity_ms = runtime_monotonic_ms();
                runtime_event_wake_waiters_locked(runtime, event_sub);
            }
        }
        runtime->last_scheduled_id = task->id;
        runtime_unlock(runtime);

        memset(&result, 0, sizeof result);
        rc = flat_vm_step(task->vm, quantum, &result);
        if (task->event_handler_accounted && runtime_uibash_debug_enabled()) {
            RUNTIME_UIBASH_DBG("handler step task=%llu sub=%llu rc=%d vm_state=%d termination=%d\n",
                               (unsigned long long)task->id,
                               (unsigned long long)task->event_subscription_id,
                               rc, (int)result.state, (int)result.termination);
        }

        runtime_lock(runtime);
        task->result = result;
        if (task->state == FLAT_TASK_WAITING && rc == 0 && result.state == FLAT_VM_YIELDED) {
            /* task.wait()/Channel contention changed RUNNING -> WAITING in the native call. */
        } else if (rc == 0 && result.state == FLAT_VM_YIELDED) {
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
        } else if (rc == 0 && result.state == FLAT_VM_COMPLETED) {
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_COMPLETED);
        } else {
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_FAILED);
            if (task->result.termination == FLAT_TERM_UNKNOWN)
                task->result.termination = FLAT_TERM_ERROR;
            task->result.state = FLAT_VM_FAILED;
        }
        if (runtime_task_is_terminal(task)) runtime_dblm_wait_clear_locked(task);

        /* Completion/failure wins if the VM reached a terminal result during
         * this quantum. Otherwise the current dispatch owner performs cancel. */
        if (task->cancel_requested && !runtime_task_is_terminal(task)) {
            FlatVmResult cancel_result;
            task->cleanup_owned = 1;
            runtime_unlock(runtime);
            memset(&cancel_result, 0, sizeof cancel_result);
            rc = flat_vm_cancel(task->vm, &cancel_result);
            runtime_lock(runtime);
            if (rc == 0) {
                runtime_cancel_commit_locked(runtime, task, &cancel_result);
            } else {
                if (runtime->lifecycle != FLAT_RUNTIME_CANCELLING)
                    task->cancel_requested = 0;
                task->cleanup_owned = 0;
                scheduler_error = 1;
            }
        } else if (runtime_task_is_terminal(task)) {
            task->cancel_requested = 0;
        }
        if (runtime_task_is_terminal(task)) {
#ifdef FLAT_WASM_BUILD
            runtime_wasm_record_task_history_locked(task);
#endif
            runtime_waitgroup_task_finished_locked(runtime, task);
            runtime_barrier_task_finished_locked(runtime, task);
            runtime_once_task_finished_locked(runtime, task);
            task->timer_waiting = 0;
            task->wake_at_ms = 0;
            runtime_event_handler_task_finished_locked(runtime, task);
        }
        if (task->state == FLAT_TASK_COMPLETED || task->state == FLAT_TASK_FAILED) {
            runtime_abort_task_channel_transactions_locked(runtime, task->id);
            runtime_mutex_task_cleanup_locked(runtime, task);
            runtime_release_task_channel_refs_locked(runtime, task->id);
            runtime_release_task_mutex_refs_locked(runtime, task->id);
    runtime_release_task_resource_refs_locked(runtime, task->id);
            runtime_release_task_rw_refs_locked(runtime, task->id);
            runtime_wake_waiters_locked(runtime, task->id);
        }
        if (task->state == FLAT_TASK_COMPLETED || task->state == FLAT_TASK_FAILED ||
            task->state == FLAT_TASK_CANCELLED || task->state == FLAT_TASK_WAITING)
            task->dispatch.wake_pending = 0;
        if (flat_task_dispatch_release(&task->dispatch, dispatch_token, &requeue) != 0) {
            scheduler_error = 1;
            runtime_unlock(runtime);
            break;
        }
        if (task->state == FLAT_TASK_RUNNABLE) {
            int publish_rc;
            if (requeue) {
                publish_rc = flat_ready_queue_push(&runtime->ready_queue, task->id);
                if (publish_rc != 0) task->dispatch.queued = 0;
            } else {
                publish_rc = runtime_dispatch_enqueue_locked(runtime, task);
            }
            if (publish_rc < 0) scheduler_error = 1;
        }
        runtime_unlock(runtime);
        if (scheduler_error) break;
        turns++;
    }

    runtime_lock(runtime);
    if (runtime->active_runs > 0) runtime->active_runs--;
    if (runtime->schedule_active > 0) runtime->schedule_active--;
    runtime_refresh_lifecycle_locked(runtime);
    runtime_unlock(runtime);
    if (out_quanta) *out_quanta = turns;
    return scheduler_error ? -1 : 0;
}

int flat_runtime_schedule(FlatRuntime *runtime, uint64_t quantum,
                          uint64_t max_quanta, uint64_t *out_quanta) {
    return runtime_schedule_internal(runtime, quantum, max_quanta, out_quanta, 0);
}

static void *runtime_worker_main(void *opaque) {
    FlatRuntimeWorker *worker = (FlatRuntimeWorker *)opaque;
    FlatRuntime *runtime;
    if (!worker || !worker->runtime) return NULL;
    runtime = worker->runtime;
    /* Startup barrier: no task can execute until every requested worker has
     * been created successfully. Epoch capture prevents a lost launch/abort wake. */
    for (;;) {
        uint64_t epoch = flat_ready_queue_wake_epoch(&runtime->ready_queue);
        int launch, stop;
        runtime_lock(runtime);
        launch = runtime->worker_launch;
        stop = runtime->worker_stop;
        runtime_unlock(runtime);
        if (stop) return NULL;
        if (launch) break;
        if (flat_ready_queue_wait_since(&runtime->ready_queue, epoch) < 0) return NULL;
    }
    for (;;) {
        uint64_t quanta = 0;
        uint64_t wake_epoch = flat_ready_queue_wake_epoch(&runtime->ready_queue);
        FlatRuntimeLifecycle lifecycle;
        int wait_rc;
        runtime_lock(runtime);
        lifecycle = runtime->lifecycle;
        if (runtime->worker_stop || lifecycle == FLAT_RUNTIME_STOPPED) {
            runtime_unlock(runtime);
            break;
        }
        runtime_unlock(runtime);

        if (runtime_schedule_internal(runtime, worker->quantum, 1, &quanta, 1) != 0) {
            int intentional_stop;
            runtime_lock(runtime);
            intentional_stop = runtime->worker_stop ||
                               runtime->lifecycle == FLAT_RUNTIME_STOPPED;
            if (!intentional_stop) runtime->worker_error = 1;
            runtime_unlock(runtime);
            if (!intentional_stop)
                (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            break;
        }
        if (quanta != 0) continue;

        /* Timer-waiting tasks do not occupy the ready queue. Workers use a
         * bounded idle sleep while the nearest timer is pending, then re-enter
         * the scheduler to publish due tasks. */
        {
            uint64_t timer_delay;
            runtime_lock(runtime);
            timer_delay = runtime_next_sleep_delay_locked(runtime, runtime_monotonic_ms());
            runtime_unlock(runtime);
            if (timer_delay != UINT64_MAX) {
                runtime_idle_wait_ms(timer_delay > 10u ? 10u :
                                     (timer_delay == 0 ? 1u : timer_delay));
                continue;
            }
        }
#if FLAT_WITH_UIBASH
        if (runtime_uibash_has_pollable_session(runtime)) {
            /* Worker mode schedules one quantum per pass. When no FlatL task is
             * runnable, periodically re-enter the scheduler so the same
             * runtime-owned nonblocking terminal/render pump remains active. */
            runtime_idle_wait_ms(10u);
            continue;
        }
#endif
        /* Wait without consuming the queue item. Queue lock is released before
         * the next scheduler_mutex acquisition, preserving lock order. */
        wait_rc = flat_ready_queue_wait_since(&runtime->ready_queue, wake_epoch);
        if (wait_rc < 0) {
            runtime_lock(runtime);
            runtime->worker_error = 1;
            runtime_unlock(runtime);
            (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            break;
        }
        if (wait_rc == 0) break;
        /* An explicit wake may mean cancellation or STOPPED; re-check state. */
    }
    return NULL;
}

int flat_runtime_workers_start(FlatRuntime *runtime, size_t worker_count,
                               uint64_t quantum) {
    size_t i;
    int worker_mode_entered = 0;
    if (!runtime || !flat_threads_supported() || worker_count == 0 ||
        worker_count > 256 || quantum == 0) return -1;
    runtime_lock(runtime);
    if (runtime->workers_started || runtime->workers_joined ||
        runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->schedule_active != 0 ||
        runtime->active_runs != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime->workers = (FlatRuntimeWorker *)calloc(worker_count, sizeof *runtime->workers);
    if (!runtime->workers) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime->worker_count = worker_count;
    runtime->workers_started = 1;
    runtime->worker_launch = 0;
    runtime->worker_starting = 1;
    runtime->workers_joined = 0;
    runtime->worker_mode_entered = 0;
    runtime->worker_start_failed = 0;
    runtime->worker_stop = 0;
    runtime->worker_error = 0;
    for (i = 0; i < worker_count; ++i) {
        runtime->workers[i].runtime = runtime;
        runtime->workers[i].quantum = quantum;
    }
    /* Preflight every currently registered VM while task destruction and new
     * admission are excluded. This loads permitted optional plugins before freeze. */
    {
        FlatTaskRecord *task;
        char preflight_error[256];
        for (task = runtime->tasks; task; task = task->next) {
            if (flat_vm_worker_preflight(task->vm, preflight_error,
                                         sizeof preflight_error) != 0) {
                free(runtime->workers);
                runtime->workers = NULL;
                runtime->worker_count = 0;
                runtime->workers_started = 0;
                runtime->worker_starting = 0;
                runtime_unlock(runtime);
                return -1;
            }
        }
    }
    runtime_unlock(runtime);

    /* Freeze plugin/capability metadata before any worker can invoke native code. */
    if (flat_native_runtime_freeze_worker_capabilities() != 0 ||
        flat_native_worker_mode_enter() != 0) goto fail;
    worker_mode_entered = 1;
    runtime_lock(runtime);
    runtime->worker_mode_entered = 1;
    runtime_unlock(runtime);
    for (i = 0; i < worker_count; ++i) {
        if (runtime_worker_thread_create(&runtime->workers[i].thread, runtime_worker_main,
                                         &runtime->workers[i]) != 0) goto fail;
        runtime->workers[i].started = 1;
    }
    runtime_lock(runtime);
    runtime->worker_launch = 1;
    runtime->worker_starting = 0;
    runtime_unlock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;

fail:
    runtime_lock(runtime);
    runtime->worker_stop = 1;
    runtime->worker_launch = 0;
    runtime_unlock(runtime);
    (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    {
        int join_failed = 0;
        for (i = 0; i < worker_count; ++i) {
            if (runtime->workers[i].started) {
                if (runtime_worker_thread_join(&runtime->workers[i].thread) != 0) join_failed = 1;
                else runtime->workers[i].started = 0;
            }
        }
        if (join_failed) {
            /* Keep every handle and runtime-owned worker argument alive. The
             * caller may retry workers_join(); destroy remains rejected. */
            runtime_lock(runtime);
            runtime->worker_start_failed = 1;
            runtime_unlock(runtime);
            return -1;
        }
    }
    runtime_lock(runtime);
    free(runtime->workers);
    runtime->workers = NULL;
    runtime->worker_count = 0;
    runtime->workers_started = 0;
    runtime->worker_launch = 0;
    runtime->worker_starting = 0;
    runtime->worker_stop = 0;
    runtime->worker_mode_entered = 0;
    runtime->worker_start_failed = 0;
    runtime_unlock(runtime);
    if (worker_mode_entered) (void)flat_native_worker_mode_leave();
    return -1;
}

int flat_runtime_workers_join(FlatRuntime *runtime) {
    size_t i;
    int join_error = 0;
    int worker_error;
    int mode_entered;
    if (!runtime) return -1;
    runtime_lock(runtime);
    runtime_refresh_lifecycle_locked(runtime);
    if (runtime->workers_joining || !runtime->workers_started || runtime->workers_joined ||
        (!runtime->worker_start_failed && runtime->lifecycle != FLAT_RUNTIME_STOPPED &&
         !runtime->worker_error) || runtime->schedule_active != 0) {
        runtime_unlock(runtime);
        return -1;
    }
    /* Exactly one host caller owns this runtime's worker handles at a time. */
    runtime->workers_joining = 1;
    runtime_unlock(runtime);
    for (i = 0; i < runtime->worker_count; ++i) {
        if (runtime->workers[i].started) {
            if (runtime_worker_thread_join(&runtime->workers[i].thread) != 0) join_error = 1;
            else runtime->workers[i].started = 0;
        }
    }
    if (join_error) {
        /* Preserve failed handles and pool state for retry, but release the
         * operation claim so a later caller can retry the remaining handles. */
        runtime_lock(runtime);
        runtime->workers_joining = 0;
        runtime_unlock(runtime);
        return -1;
    }

    runtime_lock(runtime);
    worker_error = runtime->worker_error;
    mode_entered = runtime->worker_mode_entered;
    free(runtime->workers);
    runtime->workers = NULL;
    runtime->worker_count = 0;
    runtime->workers_started = 0;
    runtime->workers_joined = 1;
    runtime->workers_joining = 0;
    runtime->worker_launch = 0;
    runtime->worker_starting = 0;
    runtime->worker_stop = 0;
    runtime->worker_mode_entered = 0;
    runtime->worker_start_failed = 0;
    runtime_unlock(runtime);
    if (mode_entered && flat_native_worker_mode_leave() != 0) worker_error = 1;
    return worker_error ? -1 : 0;
}

FlatTaskState flat_runtime_task_state(const FlatRuntime *runtime_const, FlatTaskId id) {
    FlatRuntime *runtime = (FlatRuntime *)runtime_const;
    FlatTaskRecord *task;
    FlatTaskState state = (FlatTaskState)0;
    if (!runtime || id == 0) return state;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (task) state = task->state;
    runtime_unlock(runtime);
    return state;
}

int flat_runtime_task_result(const FlatRuntime *runtime_const, FlatTaskId id,
                             FlatVmResult *out_result) {
    FlatRuntime *runtime = (FlatRuntime *)runtime_const;
    FlatTaskRecord *task;
    if (!runtime || !out_result || id == 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, id);
    if (!task || task->cleanup_owned ||
        (task->state != FLAT_TASK_COMPLETED && task->state != FLAT_TASK_FAILED &&
         task->state != FLAT_TASK_CANCELLED)) {
        runtime_unlock(runtime);
        return -1;
    }
    *out_result = task->result;
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_task_destroy(FlatRuntime *runtime, FlatTaskId id) {
    FlatTaskRecord *task;
    FlatTaskRecord *prev;
    if (!runtime || id == 0) return -1;
    runtime_lock(runtime);
    for (prev = NULL, task = runtime->tasks; task; prev = task, task = task->next) {
        if (task->id == id) break;
    }
    if (!task || runtime->worker_starting || task->cleanup_owned || task->cancel_requested || runtime_has_waiters(runtime, id) ||
        (task->state != FLAT_TASK_CREATED && task->state != FLAT_TASK_COMPLETED &&
         task->state != FLAT_TASK_FAILED && task->state != FLAT_TASK_CANCELLED) ||
        task->dispatch.worker_owned) {
        runtime_unlock(runtime);
        return -1;
    }
    task->cleanup_owned = 1;
    runtime_unlock(runtime);

    /* VM teardown may enter serialized native-module gates (notably DOM). */
    if (flat_vm_destroy(task->vm) != 0) {
        runtime_lock(runtime);
        task = runtime_find_task(runtime, id);
        if (task) task->cleanup_owned = 0;
        runtime_unlock(runtime);
        return -1;
    }

    runtime_lock(runtime);
    for (prev = NULL, task = runtime->tasks; task; prev = task, task = task->next) {
        if (task->id == id) break;
    }
    if (!task || !task->cleanup_owned) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_abort_task_channel_transactions_locked(runtime, id);
    runtime_release_task_channel_refs_locked(runtime, id);
    runtime_release_task_mutex_refs_locked(runtime, id);
    runtime_release_task_resource_refs_locked(runtime, id);
    runtime_release_task_rw_refs_locked(runtime, id);
    if (prev) prev->next = task->next;
    else runtime->tasks = task->next;
    if (runtime->tasks_tail == task) runtime->tasks_tail = prev;
    if (runtime->task_count > 0) runtime->task_count--;
    free(task);
    runtime_unlock(runtime);
    return 0;
}

static int runtime_channel_create_owned(FlatRuntime *runtime, FlatTaskId owner_id,
                                        FlatChannelId *out_id) {
    FlatChannel *channel;
    FlatChannelId id;
    if (!runtime || !out_id) return -1;
    channel = flat_channel_create(0);
    if (!channel) return -1;
    runtime_lock(runtime);
    if (runtime->next_channel_id == 0) {
        runtime_unlock(runtime);
        flat_channel_destroy(channel);
        return -1;
    }
    id = runtime->next_channel_id++;
    channel->id = id;
    channel->next = runtime->channels;
    runtime->channels = channel;
    runtime->channel_count++;
    runtime_unlock(runtime);
    *out_id = id;
    runtime_log_channel(owner_id, id, "create", NULL, NULL, "created", NULL);
    return 0;
}

int flat_runtime_channel_create(FlatRuntime *runtime, FlatChannelId *out_id) {
    return runtime_channel_create_owned(runtime, 0, out_id);
}

static int runtime_channel_add_user_locked(FlatChannel *channel, FlatTaskId task_id) {
    FlatChannelTaskRef *user;
    if (!channel || task_id == 0) return -1;
    for (user = channel->users; user; user = user->next)
        if (user->task_id == task_id) return 0;
    user = (FlatChannelTaskRef *)calloc(1, sizeof *user);
    if (!user) return -1;
    user->task_id = task_id;
    user->next = channel->users;
    channel->users = user;
    return 0;
}

/* Caller holds scheduler_mutex. */
static void runtime_release_task_channel_refs_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatChannel *channel;
    if (!runtime || task_id == 0) return;
    runtime_release_task_mq_refs_locked(runtime, task_id);
    for (channel = runtime->channels; channel; channel = channel->next) {
        FlatChannelTaskRef **link;
        flat_channel_lock(channel);
        for (link = &channel->users; *link; ) {
            FlatChannelTaskRef *user = *link;
            if (user->task_id == task_id) {
                *link = user->next;
                free(user);
            } else {
                link = &user->next;
            }
        }
        flat_channel_unlock(channel);
    }
}

static void runtime_release_task_channel_refs(FlatRuntime *runtime, FlatTaskId task_id) {
    if (!runtime || task_id == 0) return;
    runtime_lock(runtime);
    runtime_release_task_channel_refs_locked(runtime, task_id);
    runtime_release_task_mutex_refs_locked(runtime, task_id);
    runtime_release_task_resource_refs_locked(runtime, task_id);
    runtime_release_task_rw_refs_locked(runtime, task_id);
    runtime_unlock(runtime);
}

static FlatChannel *runtime_channel_acquire(FlatRuntime *runtime, FlatChannelId id) {
    FlatChannel *channel;
    runtime_lock(runtime);
    channel = runtime_find_channel(runtime, id);
    if (channel) flat_channel_lock(channel);
    runtime_unlock(runtime);
    return channel;
}

/* Atomically validate a task reference and pin the Channel while the registry is locked. */
static FlatChannel *runtime_channel_acquire_for_owner(FlatRuntime *runtime, FlatChannelId id,
                                                       FlatTaskId owner_id) {
    FlatChannel *channel;
    FlatTaskRecord *owner;
    int active;
    if (!runtime || id == 0) return NULL;
    runtime_lock(runtime);
    owner = owner_id ? runtime_find_task(runtime, owner_id) : NULL;
    if (owner && owner->cleanup_owned) {
        runtime_unlock(runtime);
        return NULL;
    }
    active = owner && owner->state != FLAT_TASK_COMPLETED &&
             owner->state != FLAT_TASK_FAILED && owner->state != FLAT_TASK_CANCELLED;
    channel = runtime_find_channel(runtime, id);
    if (channel) {
        flat_channel_lock(channel);
        if (active && runtime_channel_add_user_locked(channel, owner_id) != 0) {
            flat_channel_unlock(channel);
            channel = NULL;
        }
    }
    runtime_unlock(runtime);
    return channel;
}

/* Park a running task until the TCP I/O service reports matching readiness.
 * The reactor is level-triggered, so readiness that races registration remains
 * observable on the next poll; callers retry the native after wake. */
static int runtime_task_wait_tcp(FlatRuntime *runtime, FlatTaskId task_id,
                                 uint64_t socket_id, unsigned events) {
    FlatTaskRecord *task;
    if (!runtime || !task_id || !socket_id || !events) return -1;
    runtime_lock(runtime);
    if (runtime_task_owns_channel_transaction(runtime, task_id)) {
        runtime_unlock(runtime);
        return -10; /* tcp.wait.channel-transaction */
    }
    task = runtime_find_task(runtime, task_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING ||
        task->waiting_tcp_socket_id) {
        runtime_unlock(runtime);
        return -1;
    }
    task->waiting_tcp_socket_id = socket_id;
    task->waiting_tcp_events = events;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

int flat_runtime_tcp_notify_io(FlatRuntime *runtime, uint64_t socket_id,
                               unsigned events) {
    FlatTaskRecord *task;
    int woke = 0;
    if (!runtime || !socket_id || !events) return -1;
    runtime_lock(runtime);
    for (task = runtime->tasks; task; task = task->next) {
        if (task->state == FLAT_TASK_WAITING && !task->cleanup_owned &&
            task->waiting_tcp_socket_id == socket_id &&
            ((task->waiting_tcp_events & events) ||
             (events & (FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP)))) {
            task->waiting_tcp_socket_id = 0;
            task->waiting_tcp_events = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            if (runtime_dispatch_wake_locked(runtime, task) < 0) {
                runtime_unlock(runtime);
                return -1;
            }
            woke++;
        }
    }
    runtime_unlock(runtime);
    if (woke) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return woke;
}

#ifdef FLAT_RUNTIME_TESTING
int flat_runtime_test_tcp_wait_roundtrip(FlatRuntime *runtime, uint64_t socket_id,
                                         unsigned wait_events, unsigned wrong_events) {
    FlatTaskRecord *task, **link;
    FlatTaskId task_id;
    int rc = -1;
    if (!runtime || !socket_id || !wait_events || !wrong_events ||
        (wait_events & wrong_events)) return -1;
    task = (FlatTaskRecord *)calloc(1, sizeof *task);
    if (!task) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->next_task_id == 0) {
        runtime_unlock(runtime); free(task); return -1;
    }
    task_id = runtime->next_task_id++;
    task->id = task_id;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNING);
    flat_task_dispatch_init(&task->dispatch);
    task->next = runtime->tasks;
    runtime->tasks = task;
    runtime_unlock(runtime);

    if (runtime_task_wait_tcp(runtime, task_id, socket_id, wait_events) != 1 ||
        flat_runtime_tcp_notify_io(runtime, socket_id, wrong_events) != 0) goto cleanup;
    runtime_lock(runtime);
    if (task->state != FLAT_TASK_WAITING ||
        task->waiting_tcp_socket_id != socket_id) {
        runtime_unlock(runtime); goto cleanup;
    }
    runtime_unlock(runtime);
    if (flat_runtime_tcp_notify_io(runtime, socket_id, wait_events) != 1) goto cleanup;
    runtime_lock(runtime);
    if (task->state == FLAT_TASK_RUNNABLE && task->waiting_tcp_socket_id == 0 &&
        task->dispatch.queued) rc = 0;
    runtime_unlock(runtime);
cleanup:
    runtime_lock(runtime);
    runtime_dispatch_dequeue_locked(runtime, task);
    for (link = &runtime->tasks; *link && *link != task; link = &(*link)->next) { }
    if (*link == task) *link = task->next;
    runtime_unlock(runtime);
    free(task);
    return rc;
}
#endif

/* Register a scheduler dependency on the task that currently owns a Channel
 * transaction. Return 1 when the caller must yield/retry, 0 if the lock was
 * released before registration (caller may retry immediately), or -1 on an
 * invalid owner/dependency/cycle. */
static int runtime_task_wait_channel(FlatRuntime *runtime, FlatTaskId task_id,
                                     FlatChannelId channel_id) {
    FlatTaskRecord *task;
    FlatTaskRecord *transaction_owner;
    FlatChannel *channel;
    FlatTaskId owner_id;
    int rc = -1;
    if (!runtime || task_id == 0 || channel_id == 0) return -1;
    /* A retry is a suspension just like task.wait(): never park while this
     * task owns another Channel transaction. The scheduler mutex protects the
     * Channel registry while the ownership scan acquires individual Channel gates. */
    runtime_lock(runtime);
    if (runtime_task_owns_channel_transaction(runtime, task_id)) {
        runtime_unlock(runtime);
        return -1;
    }
    task = runtime_find_task(runtime, task_id);
    channel = runtime_find_channel(runtime, channel_id);
    if (!task || task->cleanup_owned || task->state != FLAT_TASK_RUNNING || !channel) {
        runtime_unlock(runtime);
        return -1;
    }
    flat_channel_lock(channel);
    if (!channel->transaction_locked) {
        rc = 0;
    } else {
        owner_id = channel->transaction_owner;
        transaction_owner = runtime_find_task(runtime, owner_id);
        if (owner_id != 0 && owner_id != task_id && transaction_owner &&
            !transaction_owner->cleanup_owned &&
            !runtime_wait_would_cycle(runtime, task_id, owner_id) &&
            runtime_channel_add_user_locked(channel, task_id) == 0) {
            task->waiting_on = owner_id;
            task->waiting_channel_id = channel_id;
            task->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
            runtime_dispatch_dequeue_locked(runtime, task);
            rc = 1;
        }
    }
    flat_channel_unlock(channel);
    runtime_unlock(runtime);
    return rc;
}

static int runtime_channel_destroy_owned(FlatRuntime *runtime, FlatChannelId id,
                                         FlatTaskId owner_id) {
    FlatChannel **link;
    FlatChannel *channel;
    FlatChannelTaskRef *user;
    if (!runtime || id == 0) return -1;
    runtime_lock(runtime);
    for (link = &runtime->channels; *link && (*link)->id != id; link = &(*link)->next) { }
    channel = *link;
    if (!channel) {
        runtime_unlock(runtime);
        runtime_log_channel(owner_id, id, "destroy", NULL, NULL, "rejected", "unknown-channel");
        return -1;
    }
    flat_channel_lock(channel);
    if (channel->transaction_locked) {
        flat_channel_unlock(channel);
        runtime_unlock(runtime);
        runtime_log_channel(owner_id, id, "destroy", NULL, NULL, "rejected", "transaction-active");
        return -1;
    }
    for (user = channel->users; user; user = user->next) {
        if (user->task_id != owner_id) {
            flat_channel_unlock(channel);
            runtime_unlock(runtime);
            runtime_log_channel(owner_id, id, "destroy", NULL, NULL, "rejected", "active-task-reference");
            return -1;
        }
    }
    *link = channel->next;
    if (runtime->channel_count > 0) runtime->channel_count--;
    flat_channel_unlock(channel);
    runtime_unlock(runtime);
    runtime_log_channel(owner_id, id, "destroy", NULL, NULL, "destroyed", NULL);
    flat_channel_destroy(channel);
    return 0;
}

int flat_runtime_channel_set(FlatRuntime *runtime, FlatChannelId id, FlatTaskId owner_id,
                             const char *name, const FlatValue *value,
                             FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                             FlatFileTable *source_files) {
    FlatChannel *channel;
    int rc;
    if (!runtime) return -1;
    channel = runtime_channel_acquire_for_owner(runtime, id, owner_id);
    if (!channel) return -1;
    rc = flat_channel_set(channel, owner_id, name, value, source_coll, source_pool, source_files);
    flat_channel_unlock(channel);
    runtime_log_channel(owner_id, id, "set", name, runtime_value_type_name(value),
                        rc == 0 ? "stored" : (rc == -2 ? "busy" : "rejected"),
                        rc == -2 ? "transaction-owned" : (rc ? "invalid-or-copy-failed" : NULL));
    return rc;
}

int flat_runtime_channel_var(FlatRuntime *runtime, FlatChannelId id, FlatTaskId owner_id,
                             const char *name, FlatCollectionPool *destination_coll,
                             FlatStringPool *destination_pool, FlatFileTable *destination_files,
                             FlatValue *out_value) {
    FlatChannel *channel;
    int rc;
    if (!runtime) return -1;
    channel = runtime_channel_acquire_for_owner(runtime, id, owner_id);
    if (!channel) return -1;
    rc = flat_channel_var(channel, owner_id, name, destination_coll, destination_pool,
                          destination_files, out_value);
    flat_channel_unlock(channel);
    runtime_log_channel(owner_id, id, "var", name, rc == 0 ? runtime_value_type_name(out_value) : NULL,
                        rc == 0 ? "read" : (rc == -2 ? "busy" : "rejected"),
                        rc == -2 ? "transaction-owned" : (rc ? "missing-or-copy-failed" : NULL));
    return rc;
}

int flat_runtime_channel_lock(FlatRuntime *runtime, FlatChannelId id, FlatTaskId owner_id) {
    FlatChannel *channel;
    FlatTaskRecord *owner;
    int rc;
    int owns_transaction;
    if (!runtime || owner_id == 0) return -1;
    /* Avoid a cooperative wait while holding a different Channel transaction.
     * Compute this before acquiring runtime/channel gates (the scan locks each
     * Channel itself). */
    runtime_lock(runtime);
    owns_transaction = runtime_task_owns_channel_transaction(runtime, owner_id);
    owner = runtime_find_task(runtime, owner_id);
    channel = runtime_find_channel(runtime, id);
    if (!owner || owner->cleanup_owned || owner->state == FLAT_TASK_COMPLETED ||
        owner->state == FLAT_TASK_FAILED || owner->state == FLAT_TASK_CANCELLED || !channel) {
        runtime_unlock(runtime);
        return -1;
    }
    flat_channel_lock(channel);
    if (channel->transaction_locked && channel->transaction_owner != owner_id) {
        FlatTaskId transaction_owner = channel->transaction_owner;
        if (owner->state == FLAT_TASK_RUNNING && !owns_transaction &&
            transaction_owner != 0 && runtime_find_task(runtime, transaction_owner) &&
            !runtime_find_task(runtime, transaction_owner)->cleanup_owned &&
            !runtime_wait_would_cycle(runtime, owner_id, transaction_owner)) {
            if (runtime_channel_add_user_locked(channel, owner_id) != 0) {
                flat_channel_unlock(channel);
                runtime_unlock(runtime);
                return -1;
            }
            owner->waiting_on = transaction_owner;
            owner->waiting_channel_id = id;
            owner->waiting_mutex_id = 0;
            RUNTIME_TASK_SET_STATE(owner, FLAT_TASK_WAITING);
            flat_channel_unlock(channel);
            runtime_unlock(runtime);
            runtime_log_channel(owner_id, id, "lock", NULL, NULL, "waiting", "transaction-owned");
            return 1;
        }
        flat_channel_unlock(channel);
        runtime_unlock(runtime);
        runtime_log_channel(owner_id, id, "lock", NULL, NULL, "rejected", "transaction-owned-or-cycle");
        return -1;
    }
    runtime_unlock(runtime);
    rc = runtime_channel_add_user_locked(channel, owner_id);
    if (rc == 0) rc = flat_channel_tx_lock(channel, owner_id);
    flat_channel_unlock(channel);
    runtime_log_channel(owner_id, id, "lock", NULL, NULL,
                        rc == 0 ? "locked" : "rejected", rc ? "transaction-unavailable" : NULL);
    return rc;
}

int flat_runtime_channel_unlock(FlatRuntime *runtime, FlatChannelId id, FlatTaskId owner_id) {
    FlatChannel *channel;
    int rc;
    if (!runtime) return -1;
    channel = runtime_channel_acquire(runtime, id);
    if (!channel) return -1;
    rc = flat_channel_tx_unlock(channel, owner_id);
    flat_channel_unlock(channel);
    if (rc == 0) runtime_wake_channel_waiters(runtime, id);
    runtime_log_channel(owner_id, id, "unlock", NULL, NULL,
                        rc == 0 ? "committed" : "rejected", rc ? "not-owner" : NULL);
    return rc;
}

int flat_runtime_channel_revert(FlatRuntime *runtime, FlatChannelId id, FlatTaskId owner_id) {
    FlatChannel *channel;
    int rc;
    if (!runtime) return -1;
    channel = runtime_channel_acquire(runtime, id);
    if (!channel) return -1;
    rc = flat_channel_tx_revert(channel, owner_id);
    flat_channel_unlock(channel);
    runtime_log_channel(owner_id, id, "revert", NULL, NULL,
                        rc == 0 ? "rolled-back" : "rejected", rc ? "not-owner-or-copy-failed" : NULL);
    return rc;
}

int flat_runtime_channel_destroy(FlatRuntime *runtime, FlatChannelId id) {
    return runtime_channel_destroy_owned(runtime, id, 0);
}

static int runtime_task_is_ui_owner(FlatRuntime *runtime, uint64_t task_id) {
    FlatTaskRecord *task;
    int result = 0;
    if (!runtime || !task_id) return 0;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (task && task->is_ui_task && !task->cleanup_owned) result = 1;
    runtime_unlock(runtime);
    return result;
}

static int runtime_task_native_uiweb_create(void *user, uint64_t task_id, uint64_t *out_window_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_ui_owner(runtime, task_id)) return -1;
#ifdef FLAT_WASM_BUILD
    int id = flat_wasm_uiweb_host_create();
    if (!out_window_id || id <= 0) return -1;
    *out_window_id = (uint64_t)(unsigned)id;
    return 0;
#else
    return flat_uiweb_native_create(out_window_id);
#endif
}
static int runtime_task_native_uiweb_start(void *user, uint64_t task_id, uint64_t *out_ui_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime_task_is_ui_owner(runtime, task_id)) return -1;
#ifdef FLAT_WASM_BUILD
    if (!out_ui_id || flat_wasm_uiweb_host_start() != 0) return -1;
    *out_ui_id = 1; return 0;
#else
    if (!out_ui_id || flat_uiweb_native_start() != 0) return -1;
    *out_ui_id = 1; return 0;
#endif
}
static int runtime_task_native_uiweb_html(void *user, uint64_t task_id, uint64_t window_id, const char *html) {
    (void)user; (void)task_id;
#ifdef FLAT_WASM_BUILD
    if (window_id > UINT32_MAX) return -1;
    return flat_wasm_uiweb_host_html((uint32_t)window_id, html);
#else
    return flat_uiweb_native_html(window_id, html);
#endif
}
static int runtime_task_native_uiweb_title(void *user, uint64_t task_id, uint64_t window_id, const char *title) {
    (void)user; (void)task_id;
#ifdef FLAT_WASM_BUILD
    if (window_id > UINT32_MAX) return -1;
    return flat_wasm_uiweb_host_title((uint32_t)window_id, title);
#else
    return flat_uiweb_native_title(window_id, title);
#endif
}
static int runtime_task_native_uiweb_evaljs(void *user, uint64_t task_id, uint64_t window_id, const char *javascript) {
    (void)user; (void)task_id;
#ifdef FLAT_WASM_BUILD
    if (window_id > UINT32_MAX) return -1;
    return flat_wasm_uiweb_host_evaljs((uint32_t)window_id, javascript);
#else
    return flat_uiweb_native_evaljs(window_id, javascript);
#endif
}
static int runtime_task_native_uiweb_close(void *user, uint64_t task_id, uint64_t window_id) {
    (void)user; (void)task_id;
#ifdef FLAT_WASM_BUILD
    if (window_id > UINT32_MAX) return -1;
    return flat_wasm_uiweb_host_close((uint32_t)window_id);
#else
    return flat_uiweb_native_close(window_id);
#endif
}
static int runtime_task_native_uiweb_stop(void *user, uint64_t task_id, uint64_t ui_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    (void)task_id; if (ui_id != 1) return -1;
#ifdef FLAT_WASM_BUILD
    FlatTaskRecord *task;
    int woke = 0;
    if (flat_wasm_uiweb_host_stop() != 0 || !runtime) return -1;
    runtime_lock(runtime);
    for (task = runtime->tasks; task; task = task->next) {
        if (task->waiting_uiweb && task->state == FLAT_TASK_WAITING &&
            !task->cleanup_owned && !task->dispatch.worker_owned) {
            task->waiting_uiweb = 0;
            RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
            (void)runtime_dispatch_wake_locked(runtime, task);
            woke = 1;
        }
    }
    runtime_unlock(runtime);
    if (woke) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return 0;
#else
    {
        FlatTaskRecord *task;
        int woke = 0;
        int stop_rc = flat_uiweb_native_stop();
        if (stop_rc != 0 || !runtime) return -1;
        runtime_lock(runtime);
        for (task = runtime->tasks; task; task = task->next) {
            if (task->waiting_uiweb && task->state == FLAT_TASK_WAITING &&
                !task->cleanup_owned && !task->dispatch.worker_owned) {
                task->waiting_uiweb = 0;
                RUNTIME_TASK_SET_STATE(task, FLAT_TASK_RUNNABLE);
                (void)runtime_dispatch_wake_locked(runtime, task);
                woke = 1;
            }
        }
        runtime_unlock(runtime);
        if (woke) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
        return 0;
    }
#endif
}
static int runtime_task_native_uiweb_state(void *user, uint64_t task_id, uint64_t ui_id, int *out_state) {
    (void)user; (void)task_id; if (ui_id != 1 || !out_state) return -1;
#ifdef FLAT_WASM_BUILD
    *out_state = flat_wasm_uiweb_host_state(); return *out_state < 0 ? -1 : 0;
#else
    return flat_uiweb_native_state(out_state);
#endif
}
static int runtime_task_native_uiweb_wait(void *user, uint64_t task_id, uint64_t ui_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTaskRecord *task;
    int state;
    if (!runtime || runtime_task_native_uiweb_state(user, task_id, ui_id, &state) != 0) return -1;
    runtime_lock(runtime);
    task = runtime_find_task(runtime, task_id);
    if (!task || !task->is_ui_task || task->cleanup_owned) {
        runtime_unlock(runtime);
        return -1;
    }
    if (state == 2) { runtime_unlock(runtime); return 0; }
    if (state == 0) { runtime_unlock(runtime); return -1; } /* wait is meaningful only after start(). */
    if (task->state != FLAT_TASK_RUNNING ||
        task->waiting_uiweb) {
        runtime_unlock(runtime);
        return -1;
    }
    task->waiting_uiweb = 1;
    RUNTIME_TASK_SET_STATE(task, FLAT_TASK_WAITING);
    runtime_dispatch_dequeue_locked(runtime, task);
    runtime_unlock(runtime);
    return 1;
}

static int runtime_task_native_socket_supported(void *user) {
    (void)user;
    return flat_runtime_ws_supported();
}
static int runtime_task_native_socket_connect(void *user, const char *url, long connect_timeout_ms,
                                              size_t max_frame_bytes, uint64_t *out_id) {
    char error[256];
    return flat_runtime_ws_connect((FlatRuntime *)user, url, connect_timeout_ms, max_frame_bytes,
                                   out_id, error, sizeof error);
}
static int runtime_task_native_socket_send(void *user, uint64_t socket_id, int opcode,
                                           const void *data, size_t length) {
    char error[256];
    return flat_runtime_ws_send((FlatRuntime *)user, socket_id, opcode, data, length,
                                10000, error, sizeof error);
}
static int runtime_task_native_socket_close(void *user, uint64_t socket_id) {
    return flat_runtime_ws_close((FlatRuntime *)user, socket_id);
}
static int runtime_task_native_socket_listen(void *user, const char *host, uint16_t port,
                                             int backlog, uint64_t *id, uint16_t *bound) {
    char error[256];
    return flat_runtime_ws_server_listen((FlatRuntime *)user, host, port, backlog,
                                         id, bound, error, sizeof error);
}
static int runtime_task_native_socket_stop(void *user, uint64_t listener_id) {
    return flat_runtime_ws_server_close_listener((FlatRuntime *)user, listener_id);
}
static int runtime_task_native_socket_listener_source(void *user, uint64_t listener_id,
                                                      uint64_t *source_id) {
    return flat_runtime_ws_server_listener_source_id((FlatRuntime *)user, listener_id, source_id);
}
static int runtime_task_native_socket_server_send(void *user, uint64_t peer_id, int opcode,
                                                  const void *data, size_t length) {
    return flat_runtime_ws_server_send_queued((FlatRuntime *)user, peer_id,
        (FlatWsServerOpcode)opcode, data, (unsigned long)length, NULL, 0);
}
static int runtime_task_native_socket_server_close(void *user, uint64_t peer_id) {
    return flat_runtime_ws_server_close_peer_queued((FlatRuntime *)user, peer_id, NULL, 0);
}
static int runtime_task_native_socket_server_close_all(void *user, uint64_t listener_id) {
    return flat_runtime_ws_server_close_all((FlatRuntime *)user, listener_id);
}
static int runtime_task_native_socket_peer_state(void *user, uint64_t peer_id) {
    return flat_runtime_ws_server_peer_state((FlatRuntime *)user, peer_id);
}
static int runtime_task_native_socket_listener_state(void *user, uint64_t listener_id) {
    return flat_runtime_ws_server_listener_state((FlatRuntime *)user, listener_id);
}
static int runtime_task_native_socket_listener_peers(void *user, uint64_t listener_id, uint64_t **ids, size_t *count) {
    return flat_runtime_ws_server_listener_peers((FlatRuntime *)user, listener_id, ids, count);
}
static int runtime_task_native_tcp_peer_source(void *user, uint64_t socket_id, uint64_t *source_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp)
        return flat_runtime_virtual_tcp_peer_source(runtime->virtual_tcp, socket_id, source_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_peer_source(runtime, socket_id, source_id);
#endif
}
static int runtime_task_native_tcp_connect(void *user, const char *host, uint16_t port,
                                            uint32_t timeout_ms, uint64_t *socket_id,
                                            uint64_t *source_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp)
        return flat_runtime_virtual_tcp_connect(runtime->virtual_tcp, host, port,
                                                timeout_ms, socket_id, source_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_connect(runtime, host, port, timeout_ms, socket_id, source_id);
#endif
}
static int runtime_task_native_tls_connect(void *user, const char *host, uint16_t port,
                                            uint32_t timeout_ms, const char *peer_hostname,
                                            const char *ca_file, uint64_t *socket_id,
                                            uint64_t *source_id) {
#if FLAT_WITH_TLS && !defined(FLAT_WASM_BUILD)
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTlsContext *context;
    int rc;
    if (!runtime || runtime->virtual_tcp || !host || !peer_hostname) return -1;
    context = flat_tls_client_context_create(1, ca_file);
    if (!context) return -1;
    rc = flat_runtime_tls_connect(runtime, host, port, timeout_ms, context,
                                  peer_hostname, socket_id, source_id);
    /* The TLS stream's SSL object retains its SSL_CTX reference. */
    flat_tls_context_destroy(context);
    return rc;
#else
    (void)user; (void)host; (void)port; (void)timeout_ms;
    (void)peer_hostname; (void)ca_file; (void)socket_id; (void)source_id;
    return -1;
#endif
}
static int runtime_task_native_tls_listen(void *user, const char *host, uint16_t port,
                                           int backlog, const char *certificate_file,
                                           const char *private_key_file,
                                           uint64_t *listener_id, uint64_t *source_id,
                                           uint16_t *bound_port) {
#if FLAT_WITH_TLS && !defined(FLAT_WASM_BUILD)
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTlsContext *context;
    int rc;
    if (!runtime || runtime->virtual_tcp || !host || !certificate_file ||
        !private_key_file || !listener_id || !source_id || !bound_port) return -1;
    context = flat_tls_server_context_create(certificate_file, private_key_file, 0, NULL);
    if (!context) return -1;
    rc = flat_runtime_tls_listen(runtime, host, port, backlog, context,
                                 listener_id, source_id, bound_port);
    /* The listener owns an independent immutable context snapshot. */
    flat_tls_context_destroy(context);
    return rc;
#else
    (void)user; (void)host; (void)port; (void)backlog;
    (void)certificate_file; (void)private_key_file;
    (void)listener_id; (void)source_id; (void)bound_port;
    return -1;
#endif
}

static int runtime_task_native_wss_listen(void *user, const char *host, uint16_t port,
                                           int backlog, const char *certificate_file,
                                           const char *private_key_file,
                                           uint64_t *listener_id, uint16_t *bound_port) {
#if FLAT_WITH_TLS && FLAT_WITH_WS_SERVER && !defined(FLAT_WASM_BUILD)
    FlatRuntime *runtime = (FlatRuntime *)user;
    FlatTlsContext *context;
    int rc;
    if (!runtime || runtime->virtual_tcp || !host || !certificate_file ||
        !private_key_file || !listener_id || !bound_port) return -1;
    context = flat_tls_server_context_create(certificate_file, private_key_file, 0, NULL);
    if (!context) return -1;
    rc = flat_runtime_ws_server_listen_tls(runtime, host, port, backlog, context,
                                            listener_id, bound_port, NULL, 0);
    /* The registry clones the immutable context before this temporary owner ends. */
    flat_tls_context_destroy(context);
    return rc;
#else
    (void)user; (void)host; (void)port; (void)backlog;
    (void)certificate_file; (void)private_key_file;
    (void)listener_id; (void)bound_port;
    return -1;
#endif
}

static int runtime_task_native_tcp_listen(void *user, const char *host, uint16_t port,
                                          int backlog, uint64_t *listener_id,
                                          uint64_t *source_id, uint16_t *bound_port) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp)
        return flat_runtime_virtual_tcp_listen(runtime->virtual_tcp, host, port, backlog,
                                               listener_id, source_id, bound_port);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_listen(runtime, host, port, backlog,
                                   listener_id, source_id, bound_port);
#endif
}
static int runtime_task_native_tcp_listener_source(void *user, uint64_t listener_id,
                                                    uint64_t *source_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp)
        return flat_runtime_virtual_tcp_listener_source(runtime->virtual_tcp, listener_id, source_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_listener_source(runtime, listener_id, source_id);
#endif
}
static int runtime_task_native_tcp_listener_port(void *user, uint64_t listener_id,
                                                  uint16_t *bound_port) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp)
        return flat_runtime_virtual_tcp_listener_port(runtime->virtual_tcp, listener_id, bound_port);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_listener_port(runtime, listener_id, bound_port);
#endif
}
static int runtime_task_native_tcp_stop(void *user, uint64_t listener_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_stop(runtime->virtual_tcp, listener_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_stop(runtime, listener_id);
#endif
}
static int runtime_task_native_tcp_send(void *user, uint64_t peer_id,
                                        const void *data, size_t length) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_send(runtime->virtual_tcp, peer_id, data, length);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_send(runtime, peer_id, data, length);
#endif
}
static int runtime_task_native_tcp_shutdown_write(void *user, uint64_t peer_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_shutdown_write(runtime->virtual_tcp, peer_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_shutdown_write(runtime, peer_id);
#endif
}
static int runtime_task_native_tcp_close(void *user, uint64_t peer_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_close(runtime->virtual_tcp, peer_id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_tcp_close(runtime, peer_id);
#endif
}
static int runtime_task_native_tcp_peer_state(void *user, uint64_t peer_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return 0;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_peer_state(runtime->virtual_tcp, peer_id);
#ifdef FLAT_WASM_BUILD
    return 0;
#else
    return flat_runtime_tcp_peer_state(runtime, peer_id);
#endif
}
static int runtime_task_native_tcp_wait_io(void *user, uint64_t task_id,
                                           uint64_t peer_id, unsigned events) {
    return runtime_task_wait_tcp((FlatRuntime *)user, task_id, peer_id, events);
}
static int runtime_task_native_tcp_listener_state(void *user, uint64_t listener_id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return 0;
    if (runtime->virtual_tcp) return flat_runtime_virtual_tcp_listener_state(runtime->virtual_tcp, listener_id);
#ifdef FLAT_WASM_BUILD
    return 0;
#else
    return flat_runtime_tcp_listener_state(runtime, listener_id);
#endif
}
static int runtime_task_native_udp_bind(void *user, const char *host, uint16_t port, uint64_t *id, uint64_t *source, uint16_t *bound) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp)
        return flat_runtime_virtual_udp_bind(runtime->virtual_udp, host, port, id, source, bound);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_udp_bind(runtime, host, port, id, source, bound);
#endif
}
static int runtime_task_native_udp_source(void *user, uint64_t id, uint64_t *source) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp) return flat_runtime_virtual_udp_source(runtime->virtual_udp, id, source);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_udp_source(runtime, id, source);
#endif
}
static int runtime_task_native_udp_bound_port(void *user, uint64_t id, uint16_t *port) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp) return flat_runtime_virtual_udp_bound_port(runtime->virtual_udp, id, port);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_udp_bound_port(runtime, id, port);
#endif
}
static int runtime_task_native_udp_send_to(void *user, uint64_t id, const char *host, uint16_t port, const void *data, size_t length) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp) return flat_runtime_virtual_udp_send_to(runtime->virtual_udp, id, host, port, data, length);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_udp_send_to(runtime, id, host, port, data, length);
#endif
}
static int runtime_task_native_udp_close(void *user, uint64_t id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp) return flat_runtime_virtual_udp_close(runtime->virtual_udp, id);
#ifdef FLAT_WASM_BUILD
    return -1;
#else
    return flat_runtime_udp_close(runtime, id);
#endif
}
static int runtime_task_native_udp_state(void *user, uint64_t id) {
    FlatRuntime *runtime = (FlatRuntime *)user;
    if (!runtime) return -1;
    if (runtime->virtual_udp) return flat_runtime_virtual_udp_state(runtime->virtual_udp, id);
#ifdef FLAT_WASM_BUILD
    return 0;
#else
    return flat_runtime_udp_state(runtime, id);
#endif
}

#if FLAT_WITH_WEBSOCKET
int flat_runtime_ws_supported(void) { return flat_ws_supported(); }

int flat_runtime_ws_connect(FlatRuntime *runtime, const char *url,
                            long connect_timeout_ms, size_t max_frame_bytes,
                            uint64_t *out_socket_id, char *error,
                            size_t error_capacity) {
    FlatRuntimeSocketEntry *entry;
    uint64_t id;
    if (out_socket_id) *out_socket_id = 0;
    if (!runtime || !url || !out_socket_id || connect_timeout_ms <= 0 ||
        max_frame_bytes == 0) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime);
        return -1;
    }
    runtime_unlock(runtime);
    entry = (FlatRuntimeSocketEntry *)calloc(1, sizeof *entry);
    if (!entry) return -1;
    if (flat_runtime_allocate_socket_source_id(runtime, &id) != 0) {
        free(entry);
        return -1;
    }
    flat_mutex_lock(&runtime->socket_mutex);
    /* A caller may have passed the first lifecycle check and then waited
     * behind another connect on socket_mutex. Recheck after acquiring the
     * registry lock so queued connects cannot begin TLS/Upgrade after CANCEL. */
    runtime_lock(runtime);
    {
        int still_running = runtime->lifecycle == FLAT_RUNTIME_RUNNING;
        runtime_unlock(runtime);
        if (!still_running) {
            flat_mutex_unlock(&runtime->socket_mutex);
            free(entry);
            return -1;
        }
    }
    if (flat_ws_event_client_start(runtime, id, url, connect_timeout_ms,
                                   max_frame_bytes, &entry->client,
                                   error, error_capacity) != 0) {
        flat_mutex_unlock(&runtime->socket_mutex);
        free(entry);
        return -1;
    }
    entry->id = id;
    entry->next = runtime->sockets;
    runtime->sockets = entry;
    runtime->socket_count++;
    flat_mutex_unlock(&runtime->socket_mutex);
    /* Shutdown may have started while DNS/TCP/TLS/Upgrade was in progress.
     * Publish the entry first, then recheck lifecycle: either this check closes
     * it, or a later shutdown participant will see it in the registry. */
    runtime_lock(runtime);
    {
        int still_running = runtime->lifecycle == FLAT_RUNTIME_RUNNING;
        runtime_unlock(runtime);
        if (!still_running) {
            (void)flat_runtime_ws_close(runtime, id);
            return -1;
        }
    }
    *out_socket_id = id;
    return 0;
}

int flat_runtime_ws_send(FlatRuntime *runtime, uint64_t socket_id,
                         int opcode, const void *data, size_t length,
                         long timeout_ms, char *error, size_t error_capacity) {
    FlatRuntimeSocketEntry *entry;
    int rc = -1;
    if (!runtime || !socket_id || timeout_ms <= 0) return -1;
    flat_mutex_lock(&runtime->socket_mutex);
    for (entry = runtime->sockets; entry && entry->id != socket_id; entry = entry->next) { }
    if (entry)
        rc = flat_ws_event_client_send(entry->client, (FlatWsOpcode)opcode,
                                       data, length, timeout_ms, error, error_capacity);
    flat_mutex_unlock(&runtime->socket_mutex);
    return rc;
}

int flat_runtime_ws_close(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeSocketEntry **link, *entry;
    if (!runtime || !socket_id) return -1;
    flat_mutex_lock(&runtime->socket_mutex);
    for (link = &runtime->sockets; *link && (*link)->id != socket_id;
         link = &(*link)->next) { }
    entry = *link;
    if (!entry) {
        flat_mutex_unlock(&runtime->socket_mutex);
        return -1;
    }
    *link = entry->next;
    if (runtime->socket_count) runtime->socket_count--;
    flat_mutex_unlock(&runtime->socket_mutex);
    flat_ws_event_client_stop(entry->client);
    free(entry);
    return 0;
}

/* Runtime shutdown owns every registered WebSocket client. Detach one entry
 * under socket_mutex, then stop/join its reader outside the lock: the reader
 * may publish its terminal close event back into this runtime. */
static int runtime_ws_close_all_clients(FlatRuntime *runtime) {
    if (!runtime) return -1;
    for (;;) {
        FlatRuntimeSocketEntry *entry;
        flat_mutex_lock(&runtime->socket_mutex);
        entry = runtime->sockets;
        if (entry) {
            runtime->sockets = entry->next;
            if (runtime->socket_count) runtime->socket_count--;
        }
        flat_mutex_unlock(&runtime->socket_mutex);
        if (!entry) break;
        flat_ws_event_client_stop(entry->client);
        free(entry);
    }
    return 0;
}

size_t flat_runtime_socket_count(FlatRuntime *runtime) {
    size_t count;
    if (!runtime) return 0;
    flat_mutex_lock(&runtime->socket_mutex);
    count = runtime->socket_count;
    flat_mutex_unlock(&runtime->socket_mutex);
    return count;
}
#else
int flat_runtime_ws_supported(void) { return 0; }
int flat_runtime_ws_connect(FlatRuntime *runtime, const char *url, long timeout,
                            size_t max_frame, uint64_t *out_id, char *error, size_t cap) {
    (void)runtime; (void)url; (void)timeout; (void)max_frame; (void)error; (void)cap;
    if (out_id) *out_id = 0;
    return -1;
}
int flat_runtime_ws_send(FlatRuntime *runtime, uint64_t id, int opcode,
                         const void *data, size_t length, long timeout,
                         char *error, size_t cap) {
    (void)runtime; (void)id; (void)opcode; (void)data; (void)length;
    (void)timeout; (void)error; (void)cap; return -1;
}
int flat_runtime_ws_close(FlatRuntime *runtime, uint64_t id) {
    (void)runtime; (void)id; return -1;
}
size_t flat_runtime_socket_count(FlatRuntime *runtime) { (void)runtime; return 0; }
#endif

#if FLAT_WITH_WS_SERVER
static int runtime_ws_server_listen_internal(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  const FlatTlsContext *tls_context,
                                  uint64_t *out_listener_id, uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity) {
    intptr_t descriptor = (intptr_t)-1;
    FlatRuntimeWsListenerLifecycle *listener_state;
    int rc;
    if (out_listener_id) *out_listener_id = 0;
    if (!runtime || !runtime->ws_server_registry || !runtime->io_service ||
        !out_listener_id || !out_bound_port ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    listener_state = (FlatRuntimeWsListenerLifecycle *)calloc(1, sizeof *listener_state);
    if (!listener_state) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        runtime->next_socket_source_id == 0 ||
        runtime->next_socket_source_id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime);
        free(listener_state);
        return -1;
    }
    rc = tls_context
        ? flat_ws_server_registry_listen_tls(runtime->ws_server_registry, host, port,
              backlog, tls_context, out_listener_id, out_bound_port, error, error_capacity)
        : flat_ws_server_registry_listen(runtime->ws_server_registry, host, port,
              backlog, out_listener_id, out_bound_port, error, error_capacity);
    if (rc == 0) {
        listener_state->listener_id = *out_listener_id;
        listener_state->source_id = runtime->next_socket_source_id++;
        listener_state->next = runtime->ws_listener_lifecycles;
        runtime->ws_listener_lifecycles = listener_state;
        if (flat_ws_server_registry_listener_descriptor(runtime->ws_server_registry,
                *out_listener_id, &descriptor) != 0 ||
            flat_io_service_add(runtime->io_service, descriptor, FLAT_IO_EVENT_READ,
                                *out_listener_id) != 0) {
            runtime->ws_listener_lifecycles = listener_state->next;
            (void)flat_ws_server_registry_close_listener(runtime->ws_server_registry,
                                                         *out_listener_id);
            *out_listener_id = 0;
            rc = -1;
        } else if (!runtime->io_service_started) {
            if (flat_io_service_start(runtime->io_service) != 0) {
                (void)flat_io_service_remove(runtime->io_service, descriptor);
                runtime->ws_listener_lifecycles = listener_state->next;
                (void)flat_ws_server_registry_close_listener(runtime->ws_server_registry,
                                                             *out_listener_id);
                *out_listener_id = 0;
                rc = -1;
            } else {
                runtime->io_service_started = 1;
                listener_state = NULL; /* Runtime owns the lifecycle record. */
            }
        } else {
            listener_state = NULL; /* Runtime owns the lifecycle record. */
        }
    }
    runtime_unlock(runtime);
    free(listener_state);
    return rc;
}

int flat_runtime_ws_server_listen(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  uint64_t *out_listener_id, uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity) {
    return runtime_ws_server_listen_internal(runtime, host, port, backlog, NULL,
        out_listener_id, out_bound_port, error, error_capacity);
}

int flat_runtime_ws_server_listen_tls(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  const FlatTlsContext *tls_context,
                                  uint64_t *out_listener_id, uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity) {
    if (!tls_context) {
        if (out_listener_id) *out_listener_id = 0;
        if (out_bound_port) *out_bound_port = 0;
        if (error && error_capacity) snprintf(error, (size_t)error_capacity,
                                               "TLS listener context is required");
        return -1;
    }
    return runtime_ws_server_listen_internal(runtime, host, port, backlog, tls_context,
        out_listener_id, out_bound_port, error, error_capacity);
}

static void runtime_ws_accept_pause_1ms(void) {
#ifdef _WIN32
    Sleep(1);
#else
    struct timespec delay;
    delay.tv_sec = 0;
    delay.tv_nsec = 1000000L;
    (void)nanosleep(&delay, NULL);
#endif
}

int flat_runtime_ws_server_accept(FlatRuntime *runtime, uint64_t listener_id,
                                  long timeout_ms, uint64_t *out_peer_id,
                                  char *error, unsigned long error_capacity) {
    long waited = 0;
    if (out_peer_id) *out_peer_id = 0;
    if (!runtime || !runtime->ws_server_registry || !out_peer_id || timeout_ms < -1 ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    for (;;) {
        FlatRuntimeWsPendingPeer **link, *node = NULL;
        runtime_lock(runtime);
        for (link = &runtime->ws_pending_peers_head; *link; link = &(*link)->next) {
            if ((*link)->listener_id == listener_id) {
                node = *link;
                *link = node->next;
                if (runtime->ws_pending_peers_tail == node) {
                    FlatRuntimeWsPendingPeer *tail = runtime->ws_pending_peers_head;
                    while (tail && tail->next) tail = tail->next;
                    runtime->ws_pending_peers_tail = tail;
                }
                if (runtime->ws_pending_peer_count) runtime->ws_pending_peer_count--;
                break;
            }
        }
        runtime_unlock(runtime);
        if (node) {
            *out_peer_id = node->peer_id;
            free(node);
            if (error && error_capacity) error[0] = '\0';
            return 0;
        }
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) {
            if (error && error_capacity)
                snprintf(error, (size_t)error_capacity, "runtime is shutting down");
            return -1;
        }
        intptr_t listener_descriptor = (intptr_t)-1;
        if (flat_ws_server_registry_listener_descriptor(runtime->ws_server_registry,
                                                        listener_id,
                                                        &listener_descriptor) != 0) {
            if (error && error_capacity)
                snprintf(error, (size_t)error_capacity, "unknown or closing listener");
            return -1;
        }
        if (timeout_ms == 0 || (timeout_ms >= 0 && waited >= timeout_ms)) {
            if (error && error_capacity)
                snprintf(error, (size_t)error_capacity, "WebSocket accept timed out");
            return -1;
        }
        runtime_ws_accept_pause_1ms();
        if (timeout_ms >= 0) waited++;
    }
}
int flat_runtime_ws_server_upgrade(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, char *error,
                                   unsigned long error_capacity) {
    if (!runtime || !runtime->ws_server_registry ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    return flat_ws_server_registry_upgrade(runtime->ws_server_registry, peer_id,
        timeout_ms, error, error_capacity);
}
int flat_runtime_ws_server_send(FlatRuntime *runtime, uint64_t peer_id,
                                FlatWsServerOpcode opcode, const void *data,
                                unsigned long length, char *error,
                                unsigned long error_capacity) {
    if (!runtime || !runtime->ws_server_registry ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    return flat_ws_server_registry_send(runtime->ws_server_registry, peer_id,
        opcode, data, length, error, error_capacity);
}
int flat_runtime_ws_server_send_queued(FlatRuntime *runtime, uint64_t peer_id,
                                       FlatWsServerOpcode opcode, const void *data,
                                       unsigned long length, char *error,
                                       unsigned long error_capacity) {
    intptr_t descriptor = (intptr_t)-1;
    int rc;
    int close_after_error = 0;
    if (!runtime || !runtime->ws_server_registry || !runtime->io_service ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING ||
        flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                                                 peer_id, &descriptor) != 0) {
        runtime_unlock(runtime);
        if (error && error_capacity)
            snprintf(error, (size_t)error_capacity, "unknown or closing WebSocket peer");
        return -1;
    }
    rc = flat_ws_server_registry_send_enqueue(runtime->ws_server_registry,
        peer_id, opcode, data, length, error, error_capacity);
    if (rc == 0
#ifdef FLAT_RUNTIME_TESTING
        && !runtime_test_ws_peer_writes_paused_locked(runtime, peer_id)
#endif
        && flat_io_service_modify(runtime->io_service, descriptor,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE,
            FLAT_RUNTIME_WS_PEER_TOKEN | peer_id) != 0) {
        (void)flat_io_service_remove(runtime->io_service, descriptor);
        rc = -1;
        close_after_error = 1;
        if (error && error_capacity)
            snprintf(error, (size_t)error_capacity, "unable to enable WebSocket write readiness");
    }
    runtime_unlock(runtime);
    if (close_after_error) {
        runtime_ws_queue_broker_error(runtime, peer_id,
            "Unable to enable WebSocket write readiness");
        runtime_ws_close_registered_peer(runtime, peer_id);
    }
    return rc;
}
int flat_runtime_ws_server_close_peer_queued(FlatRuntime *runtime, uint64_t peer_id,
                                              char *error, unsigned long error_capacity) {
    int rc;
    if (!runtime || !peer_id || !runtime->ws_server_registry || !runtime->io_service ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) {
        if (error && error_capacity)
            snprintf(error, (size_t)error_capacity, "WebSocket runtime is unavailable");
        return -1;
    }
    rc = runtime_ws_queue_control_response(runtime, peer_id, FLAT_WS_SERVER_CLOSE, NULL, 0);
    if (rc == 1) {
        if (error && error_capacity)
            snprintf(error, (size_t)error_capacity, "WebSocket outbound queue is full (backpressure)");
        return 1;
    }
    if (rc != 0 && rc < 0) {
        if (error && error_capacity)
            snprintf(error, (size_t)error_capacity, "unable to queue WebSocket CLOSE frame");
        runtime_ws_queue_broker_error(runtime, peer_id,
            "Unable to enable WebSocket CLOSE write readiness");
        runtime_ws_close_registered_peer(runtime, peer_id);
    } else if (error && error_capacity) error[0] = '\0';
    return rc;
}
static int runtime_ws_take_peer_event(FlatRuntime *runtime, uint64_t peer_id,
                                      FlatWsServerFrameEvent *out_event) {
    FlatRuntimeWsPendingEvent **link, *node = NULL;
    if (out_event) memset(out_event, 0, sizeof *out_event);
    if (!runtime || !out_event) return -1;
    runtime_lock(runtime);
    for (link = &runtime->ws_pending_events_head; *link; link = &(*link)->next) {
        if ((*link)->peer_id == peer_id) {
            node = *link;
            *link = node->next;
            if (runtime->ws_pending_events_tail == node) {
                FlatRuntimeWsPendingEvent *tail = runtime->ws_pending_events_head;
                while (tail && tail->next) tail = tail->next;
                runtime->ws_pending_events_tail = tail;
            }
            if (runtime->ws_pending_event_count) runtime->ws_pending_event_count--;
            if (runtime->ws_pending_event_bytes >= (size_t)node->event.length)
                runtime->ws_pending_event_bytes -= (size_t)node->event.length;
            else runtime->ws_pending_event_bytes = 0;
            break;
        }
    }
    runtime_unlock(runtime);
    if (!node) return 0;
    *out_event = node->event;
    memset(&node->event, 0, sizeof node->event);
    free(node);
    return 1;
}

int flat_runtime_ws_server_receive(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, unsigned long max_message_bytes,
                                   FlatWsServerMessage *out_message, char *error,
                                   unsigned long error_capacity) {
    long waited = 0;
    if (out_message) memset(out_message, 0, sizeof *out_message);
    if (!runtime || !runtime->ws_server_registry || !out_message ||
        timeout_ms < -1 || !max_message_bytes ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
    for (;;) {
        FlatWsServerFrameEvent event;
        int q = runtime_ws_take_peer_event(runtime, peer_id, &event);
        if (q < 0) return -1;
        if (q == 1) {
            if (event.opcode == FLAT_WS_SERVER_TEXT ||
                event.opcode == FLAT_WS_SERVER_BINARY) {
                if (event.length > max_message_bytes) {
                    flat_ws_server_frame_event_free(&event);
                    if (error && error_capacity)
                        snprintf(error, (size_t)error_capacity,
                                 "WebSocket message exceeds configured limit");
                    return -1;
                }
                out_message->opcode = event.opcode;
                out_message->data = event.data;
                out_message->length = event.length;
                event.data = NULL;
                flat_ws_server_frame_event_free(&event);
                if (error && error_capacity) error[0] = '\0';
                return 0;
            }
            if (event.opcode == FLAT_WS_SERVER_PING) {
                /* The I/O service has already queued the matching PONG. */
                flat_ws_server_frame_event_free(&event);
                continue;
            }
            if (event.opcode == FLAT_WS_SERVER_CLOSE) {
                /* The I/O service echoes CLOSE and closes after the queue drains. */
                flat_ws_server_frame_event_free(&event);
                return 2;
            }
            flat_ws_server_frame_event_free(&event); /* PONG is ignored by legacy receive(). */
            continue;
        }
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) {
            if (error && error_capacity)
                snprintf(error, (size_t)error_capacity, "runtime is shutting down");
            return -1;
        }
        if (timeout_ms == 0 || (timeout_ms >= 0 && waited >= timeout_ms)) {
            if (error && error_capacity)
                snprintf(error, (size_t)error_capacity, "WebSocket receive timed out");
            return 1;
        }
        runtime_ws_accept_pause_1ms();
        if (timeout_ms >= 0) waited++;
    }
}
int flat_runtime_ws_server_close_peer(FlatRuntime *runtime, uint64_t peer_id) {
    intptr_t descriptor = (intptr_t)-1;
    int rc;
    if (!runtime || !runtime->ws_server_registry) return -1;
    runtime_lock(runtime);
    rc = flat_ws_server_registry_peer_descriptor(runtime->ws_server_registry,
                                                  peer_id, &descriptor);
    runtime_unlock(runtime);
    if (rc != 0) return flat_ws_server_registry_close_peer(runtime->ws_server_registry, peer_id);
    return runtime_ws_close_registered_peer(runtime, peer_id);
}
int flat_runtime_ws_server_close_listener(FlatRuntime *runtime, uint64_t listener_id) {
    intptr_t descriptor = (intptr_t)-1;
    int rc;
    if (!runtime || !runtime->ws_server_registry) return -1;
    runtime_lock(runtime);
    if (flat_ws_server_registry_listener_descriptor(runtime->ws_server_registry,
                                                     listener_id, &descriptor) == 0)
        (void)flat_io_service_remove(runtime->io_service, descriptor);
    rc = flat_ws_server_registry_close_listener(runtime->ws_server_registry, listener_id);
    if (rc == 0) {
        FlatRuntimeWsListenerLifecycle *state =
            *runtime_ws_listener_lifecycle_link_locked(runtime, listener_id);
        if (state) state->closed = 1;
    }
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}

int flat_runtime_ws_server_close_all(FlatRuntime *runtime, uint64_t listener_id) {
    uint64_t *peer_ids = NULL;
    size_t peer_count = 0, i;
    int listener_state, rc, backpressure = 0;
    if (!runtime || !listener_id || !runtime->ws_server_registry ||
        !runtime->io_service || flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING)
        return -1;

    /* Stop accepting first. This makes the peer snapshot a shutdown boundary: no
     * new accepted sessions can be added after the listener has been removed. */
    listener_state = flat_runtime_ws_server_listener_state(runtime, listener_id);
    if (listener_state == 1) {
        if (flat_runtime_ws_server_close_listener(runtime, listener_id) != 0) return -1;
    } else if (listener_state != 2 && listener_state != 3) {
        return -1;
    }

    rc = flat_runtime_ws_server_listener_peers(runtime, listener_id, &peer_ids, &peer_count);
    if (rc != 0) { free(peer_ids); return -1; }
    for (i = 0; i < peer_count; ++i) {
        int state = flat_runtime_ws_server_peer_state(runtime, peer_ids[i]);
        if (state == 2) {
            rc = flat_runtime_ws_server_close_peer_queued(runtime, peer_ids[i], NULL, 0);
            if (rc == 1) backpressure = 1;
            else if (rc < 0) {
                /* A remote close may race this snapshot. Treat an already-closing
                 * or closed peer as complete; preserve genuine runtime errors. */
                state = flat_runtime_ws_server_peer_state(runtime, peer_ids[i]);
                if (state != 3 && state != 4 && state != 0) { free(peer_ids); return -1; }
            }
        } else if (state == 1 || state == 5) {
            /* No WebSocket CLOSE can be sent before Upgrade completes. */
            rc = flat_runtime_ws_server_close_peer(runtime, peer_ids[i]);
            if (rc != 0) {
                state = flat_runtime_ws_server_peer_state(runtime, peer_ids[i]);
                if (state != 3 && state != 4 && state != 0) { free(peer_ids); return -1; }
            }
        }
        /* States 0/3/4 are already gone or closing; nothing more to queue. */
    }
    free(peer_ids);
    return backpressure ? 1 : 0;
}

int flat_runtime_ws_server_listener_state(FlatRuntime *runtime, uint64_t listener_id) {
    if (!runtime || !runtime->ws_server_registry) return 0;
    return flat_ws_server_registry_listener_state(runtime->ws_server_registry, listener_id);
}
int flat_runtime_ws_server_peer_state(FlatRuntime *runtime, uint64_t peer_id) {
    if (!runtime || !runtime->ws_server_registry) return 0;
    return flat_ws_server_registry_peer_state(runtime->ws_server_registry, peer_id);
}
int flat_runtime_ws_server_listener_peers(FlatRuntime *runtime, uint64_t listener_id,
                                          uint64_t **out_ids, size_t *out_count) {
    size_t count = 0; uint64_t *ids = NULL; int rc, attempt;
    if (out_ids) *out_ids = NULL;
    if (out_count) *out_count = 0;
    if (!runtime || !runtime->ws_server_registry || !out_ids || !out_count) return -1;
    for (attempt = 0; attempt < 4; ++attempt) {
        rc = flat_ws_server_registry_listener_peers(runtime->ws_server_registry, listener_id, NULL, 0, &count);
        if (rc != -2 && rc != 0) return -1;
        free(ids); ids = NULL;
        if (!count) { *out_ids = NULL; *out_count = 0; return 0; }
        ids = (uint64_t *)calloc(count, sizeof *ids);
        if (!ids) return -1;
        rc = flat_ws_server_registry_listener_peers(runtime->ws_server_registry, listener_id, ids, count, &count);
        if (rc == 0) { *out_ids = ids; *out_count = count; return 0; }
        if (rc != -2) { free(ids); return -1; }
    }
    free(ids);
    return -1; /* A continuously growing listener prevented a stable snapshot. */
}

static int runtime_ws_server_next_peer_internal(FlatRuntime *runtime,
                                                 uint64_t *out_listener_id,
                                                 uint64_t *out_peer_id,
                                                 uint64_t *out_source_id) {
    FlatRuntimeWsPendingPeer *node;
    if (out_listener_id) *out_listener_id = 0;
    if (out_peer_id) *out_peer_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (!runtime || !out_listener_id || !out_peer_id) return -1;
    runtime_lock(runtime);
    node = runtime->ws_pending_peers_head;
    if (!node) {
        runtime_unlock(runtime);
        return 0;
    }
    runtime->ws_pending_peers_head = node->next;
    if (!runtime->ws_pending_peers_head) runtime->ws_pending_peers_tail = NULL;
    if (runtime->ws_pending_peer_count) runtime->ws_pending_peer_count--;
    runtime_unlock(runtime);
    *out_listener_id = node->listener_id;
    *out_peer_id = node->peer_id;
    if (out_source_id) *out_source_id = node->source_id;
    free(node);
    return 1;
}

int flat_runtime_ws_server_next_peer(FlatRuntime *runtime, uint64_t *out_listener_id,
                                     uint64_t *out_peer_id) {
    return runtime_ws_server_next_peer_internal(runtime, out_listener_id, out_peer_id, NULL);
}

int flat_runtime_ws_server_next_peer_ex(FlatRuntime *runtime, uint64_t *out_listener_id,
                                        uint64_t *out_peer_id, uint64_t *out_source_id) {
    if (out_source_id) *out_source_id = 0;
    if (!out_source_id) return -1;
    return runtime_ws_server_next_peer_internal(runtime, out_listener_id, out_peer_id,
                                                out_source_id);
}

int flat_runtime_ws_server_peer_source_id(FlatRuntime *runtime, uint64_t peer_id,
                                          uint64_t *out_source_id) {
    FlatRuntimeWsPeerLifecycle *state;
    if (out_source_id) *out_source_id = 0;
    if (!runtime || !peer_id || !out_source_id) return -1;
    runtime_lock(runtime);
    state = *runtime_ws_peer_lifecycle_link_locked(runtime, peer_id);
    if (state) *out_source_id = state->source_id;
    runtime_unlock(runtime);
    return state ? 0 : -1;
}

int flat_runtime_ws_server_listener_source_id(FlatRuntime *runtime, uint64_t listener_id,
                                              uint64_t *out_source_id) {
    FlatRuntimeWsListenerLifecycle *state;
    if (out_source_id) *out_source_id = 0;
    if (!runtime || !listener_id || !out_source_id) return -1;
    runtime_lock(runtime);
    state = *runtime_ws_listener_lifecycle_link_locked(runtime, listener_id);
    if (state) *out_source_id = state->source_id;
    runtime_unlock(runtime);
    return state ? 0 : -1;
}

int flat_runtime_ws_server_next_event(FlatRuntime *runtime, uint64_t *out_peer_id,
                                      FlatWsServerFrameEvent *out_event) {
    FlatRuntimeWsPendingEvent *node;
    if (out_peer_id) *out_peer_id = 0;
    if (out_event) memset(out_event, 0, sizeof *out_event);
    if (!runtime || !out_peer_id || !out_event) return -1;
    runtime_lock(runtime);
    node = runtime->ws_pending_events_head;
    if (!node) { runtime_unlock(runtime); return 0; }
    runtime->ws_pending_events_head = node->next;
    if (!runtime->ws_pending_events_head) runtime->ws_pending_events_tail = NULL;
    if (runtime->ws_pending_event_count) runtime->ws_pending_event_count--;
    if (runtime->ws_pending_event_bytes >= (size_t)node->event.length)
        runtime->ws_pending_event_bytes -= (size_t)node->event.length;
    else runtime->ws_pending_event_bytes = 0;
    runtime_unlock(runtime);
    *out_peer_id = node->peer_id;
    *out_event = node->event;
    memset(&node->event, 0, sizeof node->event);
    free(node);
    return 1;
}
#else
int flat_runtime_ws_server_listen(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  uint64_t *out_listener_id, uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity) {
    (void)runtime; (void)host; (void)port; (void)backlog;
    (void)out_bound_port; (void)error; (void)error_capacity;
    if (out_listener_id) *out_listener_id = 0;
    return -1;
}
int flat_runtime_ws_server_listen_tls(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  const FlatTlsContext *tls_context,
                                  uint64_t *out_listener_id, uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity) {
    (void)runtime; (void)host; (void)port; (void)backlog; (void)tls_context;
    (void)out_bound_port; (void)error; (void)error_capacity;
    if (out_listener_id) *out_listener_id = 0;
    return -1;
}
int flat_runtime_ws_server_accept(FlatRuntime *runtime, uint64_t listener_id,
                                  long timeout_ms, uint64_t *out_peer_id,
                                  char *error, unsigned long error_capacity) {
    (void)runtime; (void)listener_id; (void)timeout_ms;
    (void)error; (void)error_capacity;
    if (out_peer_id) *out_peer_id = 0;
    return -1;
}
int flat_runtime_ws_server_upgrade(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, char *error,
                                   unsigned long error_capacity) {
    (void)runtime; (void)peer_id; (void)timeout_ms; (void)error; (void)error_capacity;
    return -1;
}
int flat_runtime_ws_server_send(FlatRuntime *runtime, uint64_t peer_id,
                                FlatWsServerOpcode opcode, const void *data,
                                unsigned long length, char *error,
                                unsigned long error_capacity) {
    (void)runtime; (void)peer_id; (void)opcode; (void)data; (void)length;
    (void)error; (void)error_capacity; return -1;
}
int flat_runtime_ws_server_send_queued(FlatRuntime *runtime, uint64_t peer_id,
                                       FlatWsServerOpcode opcode, const void *data,
                                       unsigned long length, char *error,
                                       unsigned long error_capacity) {
    (void)runtime; (void)peer_id; (void)opcode; (void)data; (void)length;
    (void)error; (void)error_capacity; return -1;
}
int flat_runtime_ws_server_close_peer_queued(FlatRuntime *runtime, uint64_t peer_id,
                                              char *error, unsigned long error_capacity) {
    (void)runtime; (void)peer_id; (void)error; (void)error_capacity; return -1;
}
int flat_runtime_ws_server_receive(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, unsigned long max_message_bytes,
                                   FlatWsServerMessage *out_message, char *error,
                                   unsigned long error_capacity) {
    (void)runtime; (void)peer_id; (void)timeout_ms; (void)max_message_bytes;
    (void)error; (void)error_capacity;
    if (out_message) memset(out_message, 0, sizeof *out_message);
    return -1;
}
int flat_runtime_ws_server_close_peer(FlatRuntime *runtime, uint64_t peer_id) {
    (void)runtime; (void)peer_id; return -1;
}
int flat_runtime_ws_server_close_listener(FlatRuntime *runtime, uint64_t listener_id) {
    (void)runtime; (void)listener_id; return -1;
}
int flat_runtime_ws_server_close_all(FlatRuntime *runtime, uint64_t listener_id) {
    (void)runtime; (void)listener_id; return -1;
}
int flat_runtime_ws_server_listener_state(FlatRuntime *runtime, uint64_t listener_id) {
    (void)runtime; (void)listener_id; return 0;
}
int flat_runtime_ws_server_peer_state(FlatRuntime *runtime, uint64_t peer_id) {
    (void)runtime; (void)peer_id; return 0;
}
int flat_runtime_ws_server_listener_peers(FlatRuntime *runtime, uint64_t listener_id, uint64_t **ids, size_t *count) {
    (void)runtime; (void)listener_id; if (ids) *ids = NULL; if (count) *count = 0; return -1;
}
int flat_runtime_ws_server_next_peer(FlatRuntime *runtime, uint64_t *out_listener_id,
                                     uint64_t *out_peer_id) {
    (void)runtime;
    if (out_listener_id) *out_listener_id = 0;
    if (out_peer_id) *out_peer_id = 0;
    return -1;
}
int flat_runtime_ws_server_next_peer_ex(FlatRuntime *runtime, uint64_t *out_listener_id,
                                        uint64_t *out_peer_id, uint64_t *out_source_id) {
    (void)runtime;
    if (out_listener_id) *out_listener_id = 0;
    if (out_peer_id) *out_peer_id = 0;
    if (out_source_id) *out_source_id = 0;
    return -1;
}
int flat_runtime_ws_server_peer_source_id(FlatRuntime *runtime, uint64_t peer_id,
                                          uint64_t *out_source_id) {
    (void)runtime; (void)peer_id;
    if (out_source_id) *out_source_id = 0;
    return -1;
}
int flat_runtime_ws_server_listener_source_id(FlatRuntime *runtime, uint64_t listener_id,
                                              uint64_t *out_source_id) {
    (void)runtime; (void)listener_id;
    if (out_source_id) *out_source_id = 0;
    return -1;
}

int flat_runtime_ws_server_next_event(FlatRuntime *runtime, uint64_t *out_peer_id,
                                      FlatWsServerFrameEvent *out_event) {
    (void)runtime;
    if (out_peer_id) *out_peer_id = 0;
    if (out_event) memset(out_event, 0, sizeof *out_event);
    return -1;
}
#endif


static int runtime_mq_add_user_locked(FlatRuntimeMqEntry *entry, FlatTaskId task_id) {
    FlatRuntimeMqTaskRef *ref;
    if (!entry || !task_id) return -1;
    for (ref = entry->users; ref; ref = ref->next)
        if (ref->task_id == task_id) return 0;
    ref = (FlatRuntimeMqTaskRef *)calloc(1, sizeof *ref);
    if (!ref) return -1;
    ref->task_id = task_id;
    ref->next = entry->users;
    entry->users = ref;
    return 0;
}

static void runtime_release_task_mq_refs_locked(FlatRuntime *runtime, FlatTaskId task_id) {
    FlatRuntimeMqEntry *entry;
    if (!runtime || !task_id) return;
    for (entry = runtime->mq_queues; entry; entry = entry->next) {
        FlatRuntimeMqTaskRef **link = &entry->users;
        while (*link) {
            FlatRuntimeMqTaskRef *ref = *link;
            if (ref->task_id == task_id) {
                *link = ref->next;
                free(ref);
            } else link = &ref->next;
        }
    }
}

static int runtime_register_task_mq_refs(FlatRuntime *runtime, FlatTaskId task_id,
                                         const FlatValue *args, size_t arg_count) {
    size_t i;
    int rc = 0;
    if (!runtime || !task_id || (!args && arg_count)) return -1;
    runtime_lock(runtime);
    for (i = 0; i < arg_count; ++i) {
        if (args[i].tag == VAL_NUMBER) {
            double number = flat_number_as_f64(&args[i]);
            if (isfinite(number) && number >= 1.0 && number <= 9007199254740991.0 &&
                floor(number) == number) {
                FlatRuntimeMqEntry *entry = runtime_mq_find_locked(runtime, (FlatMqId)number);
                if (entry && runtime_mq_add_user_locked(entry, task_id) != 0) {
                    rc = -1;
                    break;
                }
            }
        }
    }
    if (rc != 0) runtime_release_task_mq_refs_locked(runtime, task_id);
    runtime_unlock(runtime);
    return rc;
}

static FlatRuntimeMqEntry *runtime_mq_find_locked(FlatRuntime *runtime, FlatMqId id) {
    FlatRuntimeMqEntry *entry;
    for (entry = runtime ? runtime->mq_queues : NULL; entry; entry = entry->next)
        if (entry->id == id) return entry;
    return NULL;
}

int flat_runtime_mq_create(FlatRuntime *runtime, size_t capacity, FlatMqId *out_id) {
    FlatRuntimeMqEntry *entry;
    FlatMq *queue;
    FlatMqId id;
    if (out_id) *out_id = 0;
    if (!runtime || !out_id || capacity == 0) return -1;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING || runtime->next_mq_id == 0 ||
        runtime->next_mq_id > UINT64_C(9007199254740991)) {
        runtime_unlock(runtime); return -1;
    }
    id = runtime->next_mq_id++;
    runtime_unlock(runtime);
    queue = flat_mq_create(id, capacity);
    entry = queue ? (FlatRuntimeMqEntry *)calloc(1, sizeof *entry) : NULL;
    if (!queue || !entry) { flat_mq_destroy(queue); free(entry); return -1; }
    entry->id = id; entry->queue = queue;
    runtime_lock(runtime);
    if (runtime->lifecycle != FLAT_RUNTIME_RUNNING) {
        runtime_unlock(runtime); flat_mq_destroy(queue); free(entry); return -1;
    }
    entry->next = runtime->mq_queues;
    runtime->mq_queues = entry;
    runtime->mq_count++;
    runtime_unlock(runtime);
    *out_id = id;
    return 0;
}

int flat_runtime_mq_send(FlatRuntime *runtime, FlatMqId id, uint64_t sender_id,
                         const FlatValue *payload, FlatCollectionPool *source_coll,
                         FlatStringPool *source_pool, FlatFileTable *source_files,
                         uint64_t *out_message_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_send(entry->queue, sender_id, payload, source_coll, source_pool,
                              source_files, out_message_id) : -1;
    if (rc == 0) {
        /* Enqueue and receiver deadline arbitration are one scheduler-mutex
         * transition: the sender cannot publish READY after a timeout won. */
        runtime_wake_mq_waiters_locked(runtime, id, 2, 0);
        runtime_wake_mq_waiters_locked(runtime, id, 1, 0);
    }
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}
int flat_runtime_mq_try_send(FlatRuntime *runtime, FlatMqId id, uint64_t sender_id,
                             const FlatValue *payload, FlatCollectionPool *source_coll,
                             FlatStringPool *source_pool, FlatFileTable *source_files,
                             uint64_t *out_message_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_try_send(entry->queue, sender_id, payload, source_coll, source_pool,
                                  source_files, out_message_id) : -1;
    if (rc == 0) {
        runtime_wake_mq_waiters_locked(runtime, id, 2, 0);
        runtime_wake_mq_waiters_locked(runtime, id, 1, 0);
    }
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}
int flat_runtime_mq_receive(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id,
                            FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                            FlatFileTable *destination_files, uint64_t *out_message_id,
                            FlatValue *out_payload) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_receive(entry->queue, consumer_id, destination_coll, destination_pool,
                                 destination_files, out_message_id, out_payload) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_try_receive(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id,
                                FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                FlatFileTable *destination_files, uint64_t *out_message_id,
                                FlatValue *out_payload) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_try_receive(entry->queue, consumer_id, destination_coll, destination_pool,
                                     destination_files, out_message_id, out_payload) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_transfer_consumer(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                                      uint64_t from_consumer, uint64_t to_consumer) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_transfer_consumer(entry->queue, message_id, from_consumer, to_consumer) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_release_delivery(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                                     uint64_t consumer_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_release_delivery(entry->queue, message_id, consumer_id) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_ack(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_ack(entry->queue, message_id, consumer_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) { runtime_wake_mq_waiters(runtime, id, 1, 0); (void)flat_ready_queue_wake_all(&runtime->ready_queue); }
    return rc;
}
int flat_runtime_mq_nack(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id, int requeue) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_nack(entry->queue, message_id, consumer_id, requeue) : -1;
    runtime_unlock(runtime);
    if (rc == 0) { runtime_wake_mq_waiters(runtime, id, requeue ? 2 : 1, 0); if (!requeue) runtime_wake_mq_waiters(runtime, id, 1, 0); (void)flat_ready_queue_wake_all(&runtime->ready_queue); }
    return rc;
}
int flat_runtime_mq_no_reply(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    if (entry) {
        FlatRuntimeMqEntry *dlq_entry = entry->dead_letter_queue_id
            ? runtime_mq_find_locked(runtime, entry->dead_letter_queue_id) : NULL;
        rc = flat_mq_no_reply_with_dlq(entry->queue, dlq_entry ? dlq_entry->queue : NULL,
                                       message_id, consumer_id, FLAT_MQ_NO_REPLY_FAIL);
    } else rc = -1;
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}
int flat_runtime_mq_set_dead_letter_queue(FlatRuntime *runtime, FlatMqId source_id,
                                          FlatMqId dead_letter_queue_id) {
    FlatRuntimeMqEntry *source, *target, *cursor;
    if (!runtime || !source_id) return -1;
    runtime_lock(runtime);
    source = runtime_mq_find_locked(runtime, source_id);
    target = dead_letter_queue_id ? runtime_mq_find_locked(runtime, dead_letter_queue_id) : NULL;
    if (!source || (dead_letter_queue_id && !target) ||
        (target && (source == target || source->queue == target->queue))) {
        runtime_unlock(runtime);
        return -1;
    }
    /* Reject cycles so automatic forwarding can never recurse through queues. */
    cursor = target;
    while (cursor && cursor->dead_letter_queue_id) {
        if (cursor->dead_letter_queue_id == source_id) {
            runtime_unlock(runtime);
            return -1;
        }
        cursor = runtime_mq_find_locked(runtime, cursor->dead_letter_queue_id);
    }
    source->dead_letter_queue_id = dead_letter_queue_id;
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_mq_dead_letter(FlatRuntime *runtime, FlatMqId source_id,
                                uint64_t message_id) {
    FlatRuntimeMqEntry *source, *target;
    int rc;
    if (!runtime || !source_id || !message_id) return -1;
    runtime_lock(runtime);
    source = runtime_mq_find_locked(runtime, source_id);
    target = source && source->dead_letter_queue_id
        ? runtime_mq_find_locked(runtime, source->dead_letter_queue_id) : NULL;
    rc = (source && target)
        ? flat_mq_dead_letter_no_reply(source->queue, target->queue, message_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) {
        runtime_wake_mq_waiters(runtime, source_id, 1, 0);
        if (target) runtime_wake_mq_waiters(runtime, target->id, 2, 0);
        (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    }
    return rc;
}

static int runtime_mq_is_dlq_locked(FlatRuntime *runtime, FlatMqId id) {
    FlatRuntimeMqEntry *entry;
    for (entry = runtime ? runtime->mq_queues : NULL; entry; entry = entry->next)
        if (entry->dead_letter_queue_id == id) return 1;
    return 0;
}

int flat_runtime_mq_dlq_count(FlatRuntime *runtime, FlatMqId id, size_t *out_count) {
    FlatRuntimeMqEntry *entry;
    if (out_count) *out_count = 0;
    if (!runtime || !id || !out_count) return -1;
    runtime_lock(runtime);
    entry = runtime_mq_find_locked(runtime, id);
    if (!entry || !runtime_mq_is_dlq_locked(runtime, id)) {
        runtime_unlock(runtime); return -1;
    }
    *out_count = flat_mq_count(entry->queue);
    runtime_unlock(runtime);
    return 0;
}

int flat_runtime_mq_get_dlq(FlatRuntime *runtime, FlatMqId id, size_t index, FlatMqNoReplyInfo *out_info) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !id || !out_info) return -1;
    runtime_lock(runtime);
    entry = runtime_mq_find_locked(runtime, id);
    rc = (entry && runtime_mq_is_dlq_locked(runtime, id))
        ? flat_mq_copy_ready_info_at(entry->queue, index, out_info) : -1;
    runtime_unlock(runtime);
    return rc;
}

int flat_runtime_mq_get_dlq_by_id(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                                  FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                  FlatFileTable *destination_files, FlatValue *out_payload) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !id || !message_id || !destination_coll || !destination_pool || !out_payload) return -1;
    runtime_lock(runtime);
    entry = runtime_mq_find_locked(runtime, id);
    rc = (entry && runtime_mq_is_dlq_locked(runtime, id))
        ? flat_mq_copy_by_id(entry->queue, message_id, destination_coll, destination_pool,
                             destination_files, out_payload) : -1;
    runtime_unlock(runtime);
    return rc;
}

int flat_runtime_mq_requeue_from_dlq(FlatRuntime *runtime, FlatMqId dlq_id,
                                     uint64_t message_id, FlatMqId destination_id) {
    FlatRuntimeMqEntry *source, *destination; int rc;
    if (!runtime || !dlq_id || !message_id || !destination_id || dlq_id == destination_id) return -1;
    runtime_lock(runtime);
    source = runtime_mq_find_locked(runtime, dlq_id);
    destination = runtime_mq_find_locked(runtime, destination_id);
    rc = (source && destination && runtime_mq_is_dlq_locked(runtime, dlq_id))
        ? flat_mq_requeue_ready_to(source->queue, destination->queue, message_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}

int flat_runtime_mq_discard_dlq(FlatRuntime *runtime, FlatMqId dlq_id, uint64_t message_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !dlq_id || !message_id) return -1;
    runtime_lock(runtime);
    entry = runtime_mq_find_locked(runtime, dlq_id);
    rc = (entry && runtime_mq_is_dlq_locked(runtime, dlq_id))
        ? flat_mq_discard_ready(entry->queue, message_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) { runtime_wake_mq_waiters(runtime, dlq_id, 1, 0); (void)flat_ready_queue_wake_all(&runtime->ready_queue); }
    return rc;
}

int flat_runtime_mq_no_reply_count(FlatRuntime *runtime, FlatMqId id, size_t *out_count) {
    FlatRuntimeMqEntry *entry;
    if (out_count) *out_count = 0;
    if (!runtime || !out_count) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    if (entry) *out_count = flat_mq_no_reply_count(entry->queue);
    runtime_unlock(runtime); return entry ? 0 : -1;
}
int flat_runtime_mq_get_no_reply(FlatRuntime *runtime, FlatMqId id, size_t index, FlatMqNoReplyInfo *out_info) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !out_info) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_copy_no_reply_at(entry->queue, index, out_info) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_get_by_id(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                              FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                              FlatFileTable *destination_files, FlatValue *out_payload) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_copy_by_id(entry->queue, message_id, destination_coll, destination_pool,
                                    destination_files, out_payload) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_requeue(FlatRuntime *runtime, FlatMqId id, uint64_t message_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_requeue_no_reply(entry->queue, message_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) { runtime_wake_mq_waiters(runtime, id, 2, 0); (void)flat_ready_queue_wake_all(&runtime->ready_queue); }
    return rc;
}
int flat_runtime_mq_discard(FlatRuntime *runtime, FlatMqId id, uint64_t message_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_discard_no_reply(entry->queue, message_id) : -1;
    runtime_unlock(runtime);
    if (rc == 0) { runtime_wake_mq_waiters(runtime, id, 1, 0); (void)flat_ready_queue_wake_all(&runtime->ready_queue); }
    return rc;
}

int flat_runtime_mq_set_retry_policy(FlatRuntime *runtime, FlatMqId id, uint64_t max_attempts) {
    return flat_runtime_mq_set_retry_policy_ex(runtime, id, max_attempts, 0, 2, 0);
}

int flat_runtime_mq_set_retry_policy_ex(FlatRuntime *runtime, FlatMqId id, uint64_t max_attempts,
                                        uint64_t retry_delay_ms, uint64_t backoff,
                                        uint64_t max_retry_delay_ms) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !id) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_set_retry_policy_ex(entry->queue, max_attempts, retry_delay_ms,
                                              backoff, max_retry_delay_ms) : -1;
    runtime_unlock(runtime);
    if (rc == 0) (void)flat_ready_queue_wake_all(&runtime->ready_queue);
    return rc;
}

int flat_runtime_mq_count(FlatRuntime *runtime, FlatMqId id, size_t *out_count) {
    FlatRuntimeMqEntry *entry;
    if (out_count) *out_count = 0;
    if (!runtime || !out_count) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    if (entry) *out_count = flat_mq_count(entry->queue);
    runtime_unlock(runtime); return entry ? 0 : -1;
}
int flat_runtime_mq_get(FlatRuntime *runtime, FlatMqId id, size_t index,
                        FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                        FlatFileTable *destination_files, uint64_t *out_message_id,
                        FlatValue *out_payload) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_copy_ready_at(entry->queue, index, destination_coll, destination_pool,
                                       destination_files, out_message_id, out_payload) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_drop(FlatRuntime *runtime, FlatMqId id, size_t *out_dropped) {
    FlatRuntimeMqEntry *entry;
    if (out_dropped) *out_dropped = 0;
    if (!runtime || !out_dropped) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    if (entry) *out_dropped = flat_mq_drop_ready(entry->queue);
    runtime_unlock(runtime); if (entry && *out_dropped) runtime_wake_mq_waiters(runtime, id, 1, 1); return entry ? 0 : -1;
}
int flat_runtime_mq_state(FlatRuntime *runtime, FlatMqId id, FlatMqState *out_state) {
    FlatRuntimeMqEntry *entry;
    FlatTaskRecord *task;
    int rc;
    if (!runtime || !out_state) return -1;
    runtime_lock(runtime);
    entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_state(entry->queue, out_state) : -1;
    if (rc == 0) {
        out_state->send_waiters = 0;
        out_state->receive_waiters = 0;
        for (task = runtime->tasks; task; task = task->next) {
            if (task->state != FLAT_TASK_WAITING || task->waiting_mq_queue_id != id) continue;
            if (task->waiting_mq_send == 1) out_state->send_waiters++;
            else if (task->waiting_mq_send == 2) out_state->receive_waiters++;
        }
    }
    runtime_unlock(runtime);
    return rc;
}
int flat_runtime_mq_consumer_stats(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id,
                                   FlatMqConsumerStats *out_stats) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !consumer_id || !out_stats) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_consumer_stats(entry->queue, consumer_id, out_stats) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_retry_stats(FlatRuntime *runtime, FlatMqId id, FlatMqRetryStats *out_stats) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !out_stats) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_retry_stats(entry->queue, out_stats) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_dlq_stats(FlatRuntime *runtime, FlatMqId id, FlatMqDlqStats *out_stats) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime || !out_stats) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_dlq_stats(entry->queue, out_stats) : -1;
    runtime_unlock(runtime); return rc;
}
int flat_runtime_mq_send_lock(FlatRuntime *runtime, FlatMqId id, uint64_t owner_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_send_lock(entry->queue, owner_id) : -1;
    runtime_unlock(runtime); if (rc == 0) runtime_wake_mq_waiters(runtime, id, 1, 1); return rc;
}
int flat_runtime_mq_send_unlock(FlatRuntime *runtime, FlatMqId id, uint64_t owner_id) {
    FlatRuntimeMqEntry *entry; int rc;
    if (!runtime) return -1;
    runtime_lock(runtime); entry = runtime_mq_find_locked(runtime, id);
    rc = entry ? flat_mq_send_unlock(entry->queue, owner_id) : -1;
    runtime_unlock(runtime); if (rc == 0) runtime_wake_mq_waiters(runtime, id, 1, 0); return rc;
}
static int runtime_mq_close_internal(FlatRuntime *runtime, FlatMqId id, FlatTaskId owner_id) {
    FlatRuntimeMqEntry **link, *entry;
    FlatRuntimeMqTaskRef *ref;
    int owner_found = owner_id == 0;
    if (!runtime) return -1;
    runtime_lock(runtime);
    for (link = &runtime->mq_queues; *link && (*link)->id != id; link = &(*link)->next) { }
    entry = *link;
    if (!entry || flat_mq_can_close(entry->queue) != 0) { runtime_unlock(runtime); return -1; }
    for (ref = entry->users; ref; ref = ref->next) {
        if (ref->task_id == owner_id) owner_found = 1;
        else { runtime_unlock(runtime); return -1; }
    }
    if (!owner_found) { runtime_unlock(runtime); return -1; }
    {
        FlatTaskRecord *task;
        for (task = runtime->tasks; task; task = task->next) {
            if (task->state == FLAT_TASK_WAITING && task->waiting_mq_queue_id == id) {
                runtime_unlock(runtime);
                return -1;
            }
        }
    }
    {
        FlatRuntimeMqEntry *owner;
        FlatRuntimeEventSubscription *sub;
        for (owner = runtime->mq_queues; owner; owner = owner->next) {
            if (owner != entry && owner->dead_letter_queue_id == id) {
                runtime_unlock(runtime);
                return -1;
            }
        }
        for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
            if (sub->source_id == id && strcmp(sub->source_kind, "mq") == 0) {
                runtime_unlock(runtime);
                return -1;
            }
        }
    }
    *link = entry->next;
    if (runtime->mq_count) runtime->mq_count--;
    runtime_unlock(runtime);
    while (entry->users) {
        FlatRuntimeMqTaskRef *ref = entry->users;
        entry->users = ref->next;
        free(ref);
    }
    flat_mq_destroy(entry->queue); free(entry); return 0;
}

static int runtime_task_native_mq_close_owned(FlatRuntime *runtime, FlatTaskId task_id,
                                              FlatMqId queue_id) {
    return runtime_mq_close_internal(runtime, queue_id, task_id);
}

int flat_runtime_mq_close(FlatRuntime *runtime, FlatMqId id) {
    return runtime_mq_close_internal(runtime, id, 0);
}

int flat_runtime_destroy(FlatRuntime *runtime) {
    int busy;
#if FLAT_WITH_WEBSOCKET
    size_t active_socket_count;
#endif
    if (!runtime) return -1;
#if FLAT_WITH_WEBSOCKET
    active_socket_count = flat_runtime_socket_count(runtime);
#endif
    runtime_lock(runtime);
    runtime_refresh_lifecycle_locked(runtime);
    busy = runtime->activity_lease_count != 0 || runtime->active_runs != 0 || runtime->task_count != 0 || runtime->channel_count != 0 || runtime->mq_count != 0 ||
           runtime->mutex_count != 0 || runtime->named_lock_count != 0 ||
           runtime->resource_lock_count != 0 || runtime->event_subscription_count != 0 ||
#if FLAT_WITH_WEBSOCKET
           active_socket_count != 0 ||
#endif
           runtime->workers_started || runtime->worker_starting || runtime->workers_joining ||
           runtime->worker_count != 0 ||
           (runtime->lifecycle != FLAT_RUNTIME_RUNNING &&
            runtime->lifecycle != FLAT_RUNTIME_STOPPED);
    runtime_unlock(runtime);
    if (busy) return -1;
    if (runtime->shutdown_coordinator) {
        flat_shutdown_coordinator_destroy(runtime->shutdown_coordinator);
        runtime->shutdown_coordinator = NULL;
    }
#ifndef FLAT_WASM_BUILD
    /* The optional native UI backend owns OS threads and WebView instances.
     * Always stop/join it before releasing the FlatRuntime it may reference. */
    flat_uiweb_native_shutdown();
#endif
    while (runtime->uiweb_events_head) {
        FlatRuntimeUiWebEvent *next = runtime->uiweb_events_head->next;
        runtime_uiweb_event_free(runtime->uiweb_events_head);
        runtime->uiweb_events_head = next;
    }
    runtime->uiweb_events_tail = NULL;
    runtime->uiweb_event_count = 0;
    runtime->uiweb_event_bytes = 0;

#ifndef FLAT_RUNTIME_DISABLE_TCP
    if (runtime->virtual_tcp) {
        if (flat_runtime_virtual_tcp_destroy(runtime->virtual_tcp) != 0) return -1;
        runtime->virtual_tcp = NULL;
    }
#endif

#ifndef FLAT_RUNTIME_DISABLE_UDP
    if (runtime->virtual_udp) {
        if (flat_runtime_virtual_udp_destroy(runtime->virtual_udp) != 0) return -1;
        runtime->virtual_udp = NULL;
    }
#endif

#if !defined(FLAT_WASM_BUILD) && !defined(FLAT_RUNTIME_DISABLE_UDP)
    if (runtime->udp) {
        if (flat_runtime_udp_destroy(runtime->udp) != 0) return -1;
        runtime->udp = NULL;
    }
#endif

#if !defined(FLAT_WASM_BUILD) && !defined(FLAT_RUNTIME_DISABLE_TCP)
    if (runtime->tcp) {
        if (flat_runtime_tcp_destroy(runtime->tcp) != 0) return -1;
        runtime->tcp = NULL;
    }
#endif

#if FLAT_WITH_WS_SERVER
    /* Stop acceptance and join every callback before tearing down runtime state. */
    if (runtime->io_service) {
        if (flat_io_service_destroy(runtime->io_service) != 0) return -1;
        runtime->io_service = NULL;
        runtime->io_service_started = 0;
    }
#endif

    if (flat_ready_queue_close(&runtime->ready_queue) != 0) return -1;
    for (;;) {
        uint64_t ignored_id = 0;
        int pop_rc = flat_ready_queue_try_pop(&runtime->ready_queue, &ignored_id);
        if (pop_rc < 0) return -1;
        if (pop_rc == 0) break;
    }
    if (flat_ready_queue_destroy(&runtime->ready_queue) != 0) return -1;
    while (runtime->open_socket_events) {
        FlatRuntimeOpenSocketEvent *next = runtime->open_socket_events->next;
        free(runtime->open_socket_events);
        runtime->open_socket_events = next;
    }
    while (runtime->pending_socket_events) {
        FlatRuntimePendingSocketEvents *entry = runtime->pending_socket_events;
        runtime->pending_socket_events = entry->next;
        while (entry->head) {
            FlatRuntimeEventNode *next = entry->head->next;
            runtime_event_node_destroy(entry->head);
            entry->head = next;
        }
        free(entry);
    }
#if FLAT_WITH_WS_SERVER
    while (runtime->ws_pending_peers_head) {
        FlatRuntimeWsPendingPeer *next = runtime->ws_pending_peers_head->next;
        if (runtime->ws_server_registry)
            (void)flat_ws_server_registry_close_peer(runtime->ws_server_registry,
                                                     runtime->ws_pending_peers_head->peer_id);
        free(runtime->ws_pending_peers_head);
        runtime->ws_pending_peers_head = next;
    }
    runtime->ws_pending_peers_tail = NULL;
    runtime->ws_pending_peer_count = 0;
    while (runtime->ws_pending_events_head) {
        FlatRuntimeWsPendingEvent *next = runtime->ws_pending_events_head->next;
        flat_ws_server_frame_event_free(&runtime->ws_pending_events_head->event);
        free(runtime->ws_pending_events_head);
        runtime->ws_pending_events_head = next;
    }
    runtime->ws_pending_events_tail = NULL;
    runtime->ws_pending_event_count = 0;
    runtime->ws_pending_event_bytes = 0;
    while (runtime->ws_broker_events_head) {
        FlatRuntimeWsBrokerEvent *next = runtime->ws_broker_events_head->next;
        runtime_ws_broker_event_free(runtime->ws_broker_events_head);
        runtime->ws_broker_events_head = next;
    }
    runtime->ws_broker_events_tail = NULL;
    runtime->ws_broker_event_count = 0;
    runtime->ws_broker_event_bytes = 0;
    while (runtime->ws_peer_lifecycles) {
        FlatRuntimeWsPeerLifecycle *next = runtime->ws_peer_lifecycles->next;
        free(runtime->ws_peer_lifecycles);
        runtime->ws_peer_lifecycles = next;
    }
    while (runtime->ws_listener_lifecycles) {
        FlatRuntimeWsListenerLifecycle *next = runtime->ws_listener_lifecycles->next;
        free(runtime->ws_listener_lifecycles);
        runtime->ws_listener_lifecycles = next;
    }
    if (runtime->ws_server_registry) {
        if (flat_ws_server_registry_destroy(runtime->ws_server_registry) != 0) return -1;
        runtime->ws_server_registry = NULL;
    }
#endif
    while (runtime->barriers) {
        FlatRuntimeBarrierEntry *barrier = runtime->barriers;
        runtime->barriers = barrier->next;
        while (barrier->users) {
            FlatRuntimeBarrierRef *ref = barrier->users;
            barrier->users = ref->next;
            free(ref);
        }
        flat_runtime_barrier_destroy(barrier->state);
        free(barrier);
    }
    runtime->barrier_count = 0;
    while (runtime->wait_groups) {
        FlatRuntimeWaitGroup *group = runtime->wait_groups;
        FlatRuntimeWaitGroupTask *entry;
        FlatRuntimeWaitGroupWaiter *waiter;
        runtime->wait_groups = group->next;
        while ((entry = group->tasks) != NULL) {
            group->tasks = entry->next;
            free(entry);
        }
        while ((waiter = group->waiters_head) != NULL) {
            group->waiters_head = waiter->next;
            free(waiter);
        }
        free(group);
    }
    runtime->wait_group_count = 0;
    /* Once and Atomic handles are runtime-owned resources just like
     * WaitGroups. Their public Close operations are optional at the end of a
     * runtime: destroy must release every remaining registry entry regardless
     * of whether the host used flat_runtime_run_scheduled() or the direct
     * FlatRuntime lifecycle API. */
    while (runtime->once_values) {
        FlatRuntimeOnce *once = runtime->once_values;
        FlatRuntimeOnceWaiter *waiter;
        runtime->once_values = once->next;
        while ((waiter = once->waiters_head) != NULL) {
            once->waiters_head = waiter->next;
            free(waiter);
        }
        free(once);
    }
    runtime->once_count = 0;
    while (runtime->atomic_values) {
        FlatRuntimeAtomic *item = runtime->atomic_values;
        runtime->atomic_values = item->next;
        free(item);
    }
    runtime->atomic_count = 0;
    flat_runtime_topic_destroy_all(runtime);
#if FLAT_WITH_UIBASH
    /* Restore process terminal attributes before releasing runtime-owned UIBASH state. */
    (void)flat_uibash_terminal_release_core(runtime->uibash_core);
    flat_uibash_core_destroy(runtime->uibash_core);
    runtime->uibash_core = NULL;
#endif
    flat_host_config_destroy(&runtime->host);
#if FLAT_WITH_WEBSOCKET
    if (flat_mutex_destroy(&runtime->socket_mutex) != 0) return -1;
#endif
    if (flat_mutex_destroy(&runtime->scheduler_mutex) != 0) return -1;
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
    flat_native_proc_owner_destroy((void *)runtime);
#endif
    memset(runtime, 0, sizeof *runtime);
    free(runtime);
    return 0;
}

#ifdef FLAT_WASM_BUILD
int flat_runtime_wasm_topic_telemetry(FlatRuntimeTopicTelemetry *out_items, size_t capacity,
                                      size_t *out_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    if (!runtime) return -1;
    return flat_runtime_topic_telemetry(runtime, out_items, capacity, out_count);
}

int flat_runtime_wasm_topic_event_telemetry(FlatRuntimeTopicEventTelemetry *out_items,
                                            size_t capacity, size_t *out_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    if (!runtime) return -1;
    return flat_runtime_topic_event_telemetry(runtime, out_items, capacity, out_count);
}
#endif

#ifdef FLAT_WASM_BUILD
/* A FLEditor run may finish its root task while event subscriptions are still
 * serving browser callbacks. Keep the one-shot runtime alive until subscriptions,
 * sockets and their handler tasks have all been explicitly drained. */
static int runtime_wasm_has_async_work(FlatRuntime *runtime) {
    FlatTaskRecord *task;
    FlatRuntimeEventSubscription *sub;
    int pending = 0;
    if (!runtime) return 0;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; !pending && sub; sub = sub->next) {
        if ((!sub->source_closed && !sub->cancel_requested) || sub->queued != 0 ||
            sub->dispatching || sub->handler_dispatching || sub->active_handlers != 0)
            pending = 1;
    }
    for (task = runtime->tasks; !pending && task; task = task->next) {
        if (!runtime_task_is_terminal(task)) pending = 1;
    }
    runtime_unlock(runtime);
#if FLAT_WITH_WEBSOCKET
    if (!pending && flat_runtime_socket_count(runtime) != 0) pending = 1;
#endif
    return pending;
}

/* Closed-source subscriptions are no longer useful once their queued close
 * event and all dispatched handlers have completed. Remove them before the
 * one-shot runtime teardown so persistent subscriptions cannot keep WASM alive. */
static int runtime_wasm_prune_closed_subscriptions(FlatRuntime *runtime) {
    for (;;) {
        FlatEventSubscriptionId id = 0;
        FlatRuntimeEventSubscription *sub;
        runtime_lock(runtime);
        for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
            if (sub->source_closed && sub->queued == 0 && !sub->dispatching &&
                !sub->handler_dispatching && sub->active_handlers == 0) {
                id = sub->id;
                break;
            }
        }
        runtime_unlock(runtime);
        if (!id) return 0;
        if (flat_runtime_event_unsubscribe(runtime, id) != 0) return -1;
    }
}
#endif

#ifdef FLAT_WASM_BUILD
int flat_runtime_wasm_mq_telemetry(FlatRuntimeMqTelemetry *out_items,
                                   size_t capacity, size_t *out_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    FlatRuntimeMqEntry *entry;
    size_t count = 0;
    if (out_count) *out_count = 0;
    if (!runtime || !out_count || (capacity && !out_items)) return -1;
    runtime_lock(runtime);
    for (entry = runtime->mq_queues; entry; entry = entry->next) {
        FlatRuntimeMqTelemetry item;
        FlatMqState state;
        FlatMqConsumerStats consumers;
        FlatMqRetryStats retry;
        FlatMqDlqStats dlq;
        memset(&item, 0, sizeof item);
        item.id = entry->id;
        if (flat_mq_state(entry->queue, &state) == 0) {
            item.capacity = state.capacity; item.ready = state.ready;
            item.in_flight = state.in_flight; item.delayed = state.delayed;
            item.no_reply = state.no_reply; item.total = state.total;
            item.available = state.available;
        }
        if (flat_mq_consumer_stats_total(entry->queue, &consumers) == 0) {
            item.delivered = consumers.delivered; item.acked = consumers.acked;
            item.nacked = consumers.nacked; item.failed = consumers.failed;
            item.panicked = consumers.panicked; item.cancelled = consumers.cancelled;
            item.retried = consumers.retried;
        }
        if (flat_mq_retry_stats(entry->queue, &retry) == 0) {
            item.retry_scheduled = retry.scheduled; item.retry_promoted = retry.promoted;
            item.retry_exhausted = retry.exhausted;
        }
        if (flat_mq_dlq_stats(entry->queue, &dlq) == 0) {
            item.dlq_received = dlq.received; item.dlq_pending = dlq.pending;
            item.dlq_requeued = dlq.requeued; item.dlq_discarded = dlq.discarded;
        }
        item.is_dead_letter_queue = runtime_mq_is_dlq_locked(runtime, entry->id);
        if (count < capacity) out_items[count] = item;
        ++count;
    }
    runtime_unlock(runtime);
    *out_count = count;
    return count > capacity ? -2 : 0;
}
int flat_runtime_wasm_channel_telemetry(FlatRuntimeChannelTelemetry *out_items,
                                        size_t capacity, size_t *out_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    FlatChannel *channel;
    size_t count = 0;
    if (out_count) *out_count = 0;
    if (!runtime || !out_count || (capacity && !out_items)) return -1;
    runtime_lock(runtime);
    for (channel = runtime->channels; channel; channel = channel->next) {
        FlatRuntimeChannelTelemetry item;
        FlatChannelEntry *entry;
        FlatChannelTaskRef *user;
        FlatTaskRecord *task;
        memset(&item, 0, sizeof item);
        item.id = channel->id;
        flat_channel_lock(channel);
        for (entry = channel->entries; entry; entry = entry->next) item.variables++;
        for (user = channel->users; user; user = user->next) item.participants++;
        item.transaction_locked = channel->transaction_locked ? 1 : 0;
        item.transaction_owner = channel->transaction_locked ? channel->transaction_owner : 0;
        flat_channel_unlock(channel);
        for (task = runtime->tasks; task; task = task->next) {
            if (task->waiting_channel_id == channel->id && task->state == FLAT_TASK_WAITING)
                item.waiting_tasks++;
        }
        if (count < capacity) out_items[count] = item;
        ++count;
    }
    runtime_unlock(runtime);
    *out_count = count;
    return count > capacity ? -2 : 0;
}

int flat_runtime_wasm_shutdown_request(FlatRuntimeShutdownMode mode) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    if (!runtime) return -1;
    if (flat_runtime_shutdown_request(runtime, mode) != 0) return -1;
    /* Both shutdown modes close event admission and discard queued deliveries.
     * DRAIN lets already-dispatched handlers finish; CANCEL also requests
     * scheduler-owned cancellation/cleanup for every nonterminal task. */
    return runtime_event_cancel_all(runtime);
}

int flat_runtime_wasm_subscription_telemetry(FlatRuntimeSubscriptionTelemetry *out_items,
                                                size_t capacity, size_t *out_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    FlatRuntimeEventSubscription *sub;
    size_t count = 0;
    if (out_count) *out_count = 0;
    if (!runtime || !out_count || (capacity && !out_items)) return -1;
    runtime_lock(runtime);
    for (sub = runtime->event_subscriptions; sub; sub = sub->next) {
        FlatRuntimeSubscriptionTelemetry item;
        memset(&item, 0, sizeof item);
        item.id = sub->id; item.source_id = sub->source_id;
        item.queued = (uint64_t)sub->queued;
        item.active_handlers = (uint64_t)sub->active_handlers;
        item.max_active = (uint64_t)sub->max_active;
        item.queue_capacity = (uint64_t)sub->queue_capacity;
        item.cancel_requested = sub->cancel_requested ? 1 : 0;
        item.source_closed = sub->source_closed ? 1 : 0;
        memcpy(item.source_kind, sub->source_kind, sizeof item.source_kind);
        item.source_kind[sizeof item.source_kind - 1] = '\0';
        memcpy(item.event_name, sub->event_name, sizeof item.event_name);
        item.event_name[sizeof item.event_name - 1] = '\0';
        if (count < capacity) out_items[count] = item;
        ++count;
    }
    runtime_unlock(runtime);
    *out_count = count;
    return count > capacity ? -2 : 0;
}

int flat_runtime_wasm_runtime_telemetry(FlatRuntimeTelemetry *out_stats,
                                        FlatRuntimeTaskTelemetry *out_tasks,
                                        size_t task_capacity, size_t *out_task_count) {
    FlatRuntime *runtime = runtime_wasm_active_mq_runtime;
    FlatTaskRecord *task;
    size_t count = 0;
    if (out_task_count) *out_task_count = 0;
    if (!runtime || !out_stats || !out_task_count || (task_capacity && !out_tasks)) return -1;
    memset(out_stats, 0, sizeof *out_stats);
    runtime_lock(runtime);
    out_stats->channel_count = runtime->channel_count;
    out_stats->queue_count = runtime->mq_count;
    out_stats->subscription_count = runtime->event_subscription_count;
    out_stats->active_runs = runtime->active_runs;
    out_stats->schedule_active = runtime->schedule_active;
    out_stats->lifecycle = (int)runtime->lifecycle;
    for (task = runtime->tasks; task; task = task->next) {
        FlatRuntimeTaskTelemetry item;
        memset(&item, 0, sizeof item);
        item.id = task->id;
        item.waiting_on = task->waiting_on;
        item.source_subscription_id = task->event_handler_accounted ? task->event_subscription_id : 0;
        item.state = (int)task->state;
        item.cancel_requested = task->cancel_requested ? 1 : 0;
        item.timer_waiting = task->timer_waiting ? 1 : 0;
        item.mq_delivery = task->mq_delivery_queue_id != 0 ? 1 : 0;
        item.event_handler = task->event_handler_accounted ? 1 : 0;
        item.wait_reason = task->state == FLAT_TASK_WAITING ?
            (task->timer_waiting ? 1 : (task->mq_delivery_queue_id ? 2 :
            (task->event_handler_accounted ? 3 : (task->waiting_on ? 4 : 0)))) : 0;
        switch (task->state) {
            case FLAT_TASK_CREATED: out_stats->task_created++; break;
            case FLAT_TASK_RUNNABLE: out_stats->task_runnable++; break;
            case FLAT_TASK_RUNNING: out_stats->task_running++; break;
            case FLAT_TASK_WAITING: out_stats->task_waiting++; break;
            case FLAT_TASK_COMPLETED: out_stats->task_completed++; break;
            case FLAT_TASK_FAILED: out_stats->task_failed++; break;
            case FLAT_TASK_CANCELLED: out_stats->task_cancelled++; break;
            default: break;
        }
        if (count < task_capacity) out_tasks[count] = item;
        ++count;
    }
    out_stats->task_count = count;
    runtime_unlock(runtime);
    *out_task_count = count;
    return count > task_capacity ? -2 : 0;
}

int flat_runtime_wasm_task_history(FlatRuntimeTaskHistoryTelemetry *out_items,
                                   size_t capacity, size_t *out_count, uint64_t *out_dropped) {
    size_t i;
    if (out_count) *out_count = 0;
    if (out_dropped) *out_dropped = runtime_wasm_task_history_dropped;
    if (!out_count || (capacity && !out_items)) return -1;
    *out_count = runtime_wasm_task_history_count;
    if (out_dropped) *out_dropped = runtime_wasm_task_history_dropped;
    for (i = 0; i < runtime_wasm_task_history_count && i < capacity; ++i) {
        size_t index = (runtime_wasm_task_history_next + i) % FLAT_WASM_TASK_HISTORY_CAPACITY;
        out_items[i] = runtime_wasm_task_history[index];
    }
    return runtime_wasm_task_history_count > capacity ? -2 : 0;
}
#endif

/* One-shot host helper used by environments (such as FLEditor WASM) that need
 * FlatL Task/Channel natives without exposing the full runtime lifecycle API. */
static int runtime_run_managed(const FlatBytecode *bc, const FlatVmOptions *opts,
                               FlatVmResult *out_result, size_t worker_count) {
    enum { FLAT_RUNTIME_RUN_QUANTUM = 8 };
    FlatRuntime *runtime = NULL;
    FlatTaskId root_id = 0;
    FlatVmResult root_result;
    FlatTaskRecord *task;
    int schedule_rc = 0;
    int cleanup_rc = 0;
    int rc = 1;
    int have_root_result = 0;
#ifdef FLAT_WASM_BUILD
    /* The browser build always uses the cooperative scheduler below; it has
     * no native worker pool, so the host-provided worker count is unused. */
    (void)worker_count;
    FlatRuntimeVirtualTcp *wasm_remote_tcp = NULL;
    FlatRuntimeVirtualUdp *wasm_remote_udp = NULL;
    int wasm_remote_attached = 0;
    int wasm_remote_udp_attached = 0;
#endif

    memset(&root_result, 0, sizeof root_result);
    root_result.exit_code = 1;
    root_result.termination = FLAT_TERM_ERROR;
    root_result.state = FLAT_VM_FAILED;
    snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
             "runtime task execution was not started");
    if (out_result) *out_result = root_result;
    if (!bc) return 1;

    runtime = flat_runtime_create(NULL);
    if (!runtime) {
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "runtime initialization failed");
        goto done;
    }
#ifndef FLAT_WASM_BUILD
    runtime_native_active_uiweb_runtime = runtime;
    if (flat_uiweb_native_available()) {
        FlatUiWebNativeConfig uiweb_config;
        uiweb_config.on_event = runtime_native_uiweb_event_callback;
        uiweb_config.event_user = runtime;
        if (flat_uiweb_native_configure(&uiweb_config) != 0) {
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "native UIWeb event bridge initialization failed");
            goto cleanup;
        }
    }
#endif
#ifdef FLAT_WASM_BUILD
    runtime_wasm_active_mq_runtime = runtime;
    runtime_wasm_active_uiweb_runtime = runtime;
    if (runtime_wasm_virtual_net_enabled || runtime_wasm_tcp_remote_attach ||
        runtime_wasm_udp_remote_attach) {
        FlatVirtualNet *network = runtime_wasm_virtual_net_get();
        if (!network ||
            ((runtime_wasm_virtual_net_enabled && runtime_wasm_udp_enabled) ||
             runtime_wasm_udp_remote_attach ?
             flat_runtime_virtual_udp_attach(runtime, network) != 0 : 0) ||
            (((runtime_wasm_virtual_net_enabled && runtime_wasm_tcp_enabled) ||
              runtime_wasm_tcp_remote_attach) &&
             flat_runtime_virtual_tcp_attach(runtime, network) != 0)) {
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "virtual socket network initialization failed");
            goto cleanup;
        }
        if (runtime_wasm_tcp_remote_attach) {
            wasm_remote_tcp = flat_runtime_virtual_tcp_get(runtime);
            if (!wasm_remote_tcp ||
                runtime_wasm_tcp_remote_attach(runtime, wasm_remote_tcp,
                    runtime_wasm_tcp_remote_context) != 0) {
                snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                         "Remote Tunnel TCP bridge initialization failed");
                goto cleanup;
            }
            wasm_remote_attached = 1;
        }
        if (runtime_wasm_udp_remote_attach) {
            wasm_remote_udp = flat_runtime_virtual_udp_get(runtime);
            if (!wasm_remote_udp || runtime_wasm_udp_remote_attach(runtime,
                    wasm_remote_udp, runtime_wasm_udp_remote_context) != 0) {
                snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                         "Remote Tunnel UDP bridge initialization failed");
                goto cleanup;
            }
            wasm_remote_udp_attached = 1;
        }
    }
#endif
    if (flat_runtime_task_create(runtime, bc, opts, &root_id) != 0) {
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "root task initialization failed");
        goto cleanup;
    }
    if (flat_runtime_task_start(runtime, root_id) != 0) {
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "root task start failed");
        goto cleanup;
    }

#ifdef FLAT_WASM_BUILD
    /* Browser transports (WebSocket, Fetch completion, timers) publish events
     * on the JS thread. Keep the runtime alive while the root task is waiting;
     * Asyncify yields to the browser so those callbacks can enqueue work. */
    {
        int cancel_requested = 0;
        for (;;) {
            if (!cancel_requested && flat_wasm_cancel_requested()) {
                cancel_requested = 1;
                (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            }
            schedule_rc = flat_runtime_schedule(runtime, FLAT_RUNTIME_RUN_QUANTUM, 0, NULL);
            if (schedule_rc != 0) break;
            if (!have_root_result && flat_runtime_task_result(runtime, root_id, &root_result) == 0) {
                have_root_result = 1;
                rc = root_result.exit_code;
            }
            if (runtime_wasm_prune_closed_subscriptions(runtime) != 0) {
                schedule_rc = -1;
                break;
            }
            if (have_root_result && !runtime_wasm_has_async_work(runtime)) break;
            emscripten_sleep(10);
        }
    }
#else
    if (worker_count != 0) {
#ifdef FLAT_WASM_BUILD
        schedule_rc = -1;
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "native worker threads are unavailable in this build");
#else
        if (flat_runtime_workers_start(runtime, worker_count, FLAT_RUNTIME_RUN_QUANTUM) != 0) {
            schedule_rc = -1;
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "runtime worker pool initialization failed");
        } else {
            /* Workers own scheduling. Wait for the root result, then drain the
             * remaining task tree before joining the pool. */
            while (flat_runtime_task_result(runtime, root_id, &root_result) != 0) {
                runtime_idle_wait_ms(1u);
            }
            have_root_result = 1;
            rc = root_result.exit_code;
            if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
                schedule_rc = -1;
            } else {
                for (;;) {
                    FlatRuntimeShutdownStatus shutdown_status =
                        flat_runtime_shutdown_status(runtime);
                    if (shutdown_status == FLAT_RUNTIME_SHUTDOWN_COMPLETE) break;
                    if (shutdown_status == FLAT_RUNTIME_SHUTDOWN_BLOCKED) {
                        /* The root has returned; remaining waiters cannot make
                         * progress without new root-owned work. Cancel them so
                         * their native cleanup runs on the worker pool. */
                        if (flat_runtime_shutdown_request(runtime,
                                FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0) {
                            schedule_rc = -1;
                            break;
                        }
                    }
                    runtime_idle_wait_ms(1u);
                }
            }
            if (flat_runtime_workers_join(runtime) != 0) schedule_rc = -1;
        }
#endif
    } else {
        schedule_rc = flat_runtime_schedule(runtime, FLAT_RUNTIME_RUN_QUANTUM, 0, NULL);
        if (schedule_rc == 0 &&
            flat_runtime_task_result(runtime, root_id, &root_result) == 0) {
            have_root_result = 1;
            rc = root_result.exit_code;
        }
    }
#endif
    if (!have_root_result) {
        if (schedule_rc != 0) {
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "cooperative scheduler failed");
        } else {
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "root task stopped before reaching a terminal state");
        }
        root_result.exit_code = 1;
        root_result.termination = FLAT_TERM_ERROR;
        root_result.state = FLAT_VM_FAILED;
        rc = 1;
    }

    /* Event-driven browser runs may outlive the root task. At this point all
     * registered subscriptions, sockets and handler tasks have drained. Cancel
     * only unrelated leftovers. */
    runtime_lock(runtime);
    for (task = runtime->tasks; task; task = task->next) {
        if (!runtime_task_is_terminal(task)) break;
    }
    runtime_unlock(runtime);
    if (task) {
        if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0 ||
            flat_runtime_schedule(runtime, FLAT_RUNTIME_RUN_QUANTUM, 0, NULL) != 0) {
            cleanup_rc = -1;
        }
        if (!have_root_result && root_id != 0 &&
            flat_runtime_task_result(runtime, root_id, &root_result) == 0) {
            have_root_result = 1;
            rc = root_result.exit_code;
        }
    }

cleanup:
#if FLAT_WITH_WEBSOCKET
    /* A completed root task may leave runtime-owned WebSocket clients behind.
     * Stop their readers before pruning subscriptions and before runtime_destroy. */
    if (runtime_ws_close_all_clients(runtime) != 0) {
        cleanup_rc = -1;
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "runtime WebSocket client cleanup failed");
    }
#endif
    /* The run is ending, so no script remains that could call task.stopFor().
     * Remove idle subscriptions after cancellation has drained their handlers;
     * otherwise event_subscription_count makes runtime_destroy fail even when
     * every task and Channel has already been released. */
    if (runtime_event_unsubscribe_all_idle(runtime) != 0) {
        cleanup_rc = -1;
        snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                 "runtime event subscription cleanup failed");
    }
    /* At this point all tasks should be terminal. Destroy them before Channels
     * so task-held Channel references and uncommitted transactions are released. */
    while (runtime->tasks) {
        FlatTaskId id = runtime->tasks->id;
        if (flat_runtime_task_destroy(runtime, id) != 0) {
            cleanup_rc = -1;
            break;
        }
    }
    while (runtime->channels) {
        FlatChannelId id = runtime->channels->id;
        if (flat_runtime_channel_destroy(runtime, id) != 0) {
            cleanup_rc = -1;
            break;
        }
    }
    while (runtime->mq_queues) {
        FlatRuntimeMqEntry *entry = runtime->mq_queues;
        runtime->mq_queues = entry->next;
        if (runtime->mq_count) runtime->mq_count--;
        while (entry->users) {
            FlatRuntimeMqTaskRef *ref = entry->users;
            entry->users = ref->next;
            free(ref);
        }
        flat_mq_destroy(entry->queue);
        free(entry);
    }
    while (runtime->mutexes) {
        uint64_t id = runtime->mutexes->id;
        if (runtime_mutex_close_internal(runtime, 0, id) != 0) {
            cleanup_rc = -1;
            break;
        }
    }
    while (runtime->named_locks) {
        FlatRuntimeNamedLock *lock = runtime->named_locks;
        runtime->named_locks = lock->next;
        if (runtime->named_lock_count) runtime->named_lock_count--;
        runtime_named_lock_free(lock);
    }
    while (runtime->rw_locks) {
        FlatRuntimeRWLock *lock = runtime->rw_locks;
        runtime->rw_locks = lock->next;
        if (runtime->rw_lock_count) runtime->rw_lock_count--;
        runtime_rw_lock_free(lock);
    }
    while (runtime->resource_locks) {
        FlatRuntimeResourceLock *lock = runtime->resource_locks;
        runtime->resource_locks = lock->next;
        if (runtime->resource_lock_count) runtime->resource_lock_count--;
        runtime_resource_lock_free(lock);
    }
#ifdef FLAT_WASM_BUILD
    if (wasm_remote_attached && runtime_wasm_tcp_remote_detach) {
        runtime_wasm_tcp_remote_detach(runtime, wasm_remote_tcp,
                                       runtime_wasm_tcp_remote_context);
        wasm_remote_attached = 0;
    }
    if (wasm_remote_udp_attached && runtime_wasm_udp_remote_detach) {
        runtime_wasm_udp_remote_detach(runtime, wasm_remote_udp,
                                       runtime_wasm_udp_remote_context);
        wasm_remote_udp_attached = 0;
    }
#endif
#ifndef FLAT_WASM_BUILD
    if (runtime_native_active_uiweb_runtime == runtime)
        runtime_native_active_uiweb_runtime = NULL;
#endif
#ifdef FLAT_WASM_BUILD
    if (runtime_wasm_active_mq_runtime == runtime) runtime_wasm_active_mq_runtime = NULL;
    if (runtime_wasm_active_uiweb_runtime == runtime) runtime_wasm_active_uiweb_runtime = NULL;
#endif
    if (flat_runtime_destroy(runtime) != 0) {
        cleanup_rc = -1;
    }
    if (cleanup_rc != 0) {
        rc = 1;
        root_result.exit_code = 1;
        root_result.termination = FLAT_TERM_ERROR;
        root_result.state = FLAT_VM_FAILED;
        if (root_result.diagnostic[0] == '\0')
            snprintf(root_result.diagnostic, sizeof root_result.diagnostic,
                     "runtime task/channel cleanup failed");
    }

done:
    if (opts && opts->out_termination)
        *opts->out_termination = (int)root_result.termination;
    if (opts && opts->out_panic_msg && opts->out_panic_msg_sz) {
        snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "%s",
                 root_result.diagnostic);
    }
    if (out_result) *out_result = root_result;
    return rc;
}



int flat_runtime_run_scheduled(const FlatBytecode *bc, const FlatVmOptions *opts,
                               FlatVmResult *out_result) {
    return runtime_run_managed(bc, opts, out_result, 0);
}

int flat_runtime_run_workers(const FlatBytecode *bc, const FlatVmOptions *opts,
                             size_t worker_count, FlatVmResult *out_result) {
    if (worker_count == 0 || worker_count > 256) return 1;
    return runtime_run_managed(bc, opts, out_result, worker_count);
}
