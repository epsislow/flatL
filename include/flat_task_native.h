#ifndef FLAT_TASK_NATIVE_H
#define FLAT_TASK_NATIVE_H

#include "fb_format.h"
#include "flat_value.h"
#include "flat_mq.h"
#include "vm.h"
#include <stdint.h>
#include <stddef.h>

#include "flat_runtime_event.h"

struct FlatFileTable;

typedef struct FlatSyncKey {
    int type; /* 1 = number, 2 = string */
    double number;
    const char *string;
    size_t string_length;
} FlatSyncKey;

typedef struct FlatSyncWaitGroupResult {
    size_t total;
    size_t completed;
    size_t failed;
    size_t cancelled;
    size_t panicked;
} FlatSyncWaitGroupResult;

/* A native may request that the VM call a bytecode block and resume the
 * native's caller when that block returns normally. The VM owns the call
 * frame; the runtime owns the opaque continuation token. */
typedef enum FlatTaskEventWaitKind {
    FLAT_TASK_EVENT_WAIT_STARTED = 1,
    FLAT_TASK_EVENT_WAIT_COMPLETED = 2,
    FLAT_TASK_EVENT_WAIT_ALL = 3,
    FLAT_TASK_EVENT_WAIT_IDLE = 4
} FlatTaskEventWaitKind;

typedef enum FlatTaskNativeContinuationKind {
    FLAT_TASK_NATIVE_CONTINUATION_NONE = 0,
    FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE = 1,
    /* Synchronous FFI callback; token identifies one pending invocation. */
    FLAT_TASK_NATIVE_CONTINUATION_FFI_CALLBACK = 2
} FlatTaskNativeContinuationKind;

typedef struct FlatTaskDblmResizeSnapshot {
    uint64_t resize_id;
    uint64_t old_map_size;
    uint64_t new_map_size;
    unsigned mode;
    char status[16];
    char err_msg[128];
} FlatTaskDblmResizeSnapshot;

typedef struct FlatTaskNativeBridge {
    void *user;
    uint64_t task_id;
    int yield_requested;
    /* Retry the current native instruction after a scheduler wakeup. Unlike
     * yield_requested alone, this keeps the VM IP on the OP_NATIVE instruction. */
    int retry_requested;
    int call_block_requested;
    /* True when this task has a pending cooperative cancellation request. */
    int (*is_cancelled)(void *user, uint64_t task_id);
    uint32_t call_block_id;
    uint64_t call_block_token;
    int (*spawn)(void *user, uint64_t parent_id, const FlatBytecode *bc,
                 const char *entry_label, const FlatValue *args, size_t arg_count,
                 FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                 struct FlatFileTable *source_files, uint64_t *out_id);
    int (*spawn_ui)(void *user, uint64_t parent_id, const FlatBytecode *bc,
                    const char *entry_label, const FlatValue *args, size_t arg_count,
                    FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                    struct FlatFileTable *source_files, uint64_t *out_id);
    int (*event_publish)(void *user, uint64_t task_id, uint64_t source_id,
                         const char *source_kind, const char *event_name,
                         const FlatValue *value, FlatCollectionPool *source_coll,
                         FlatStringPool *source_pool, struct FlatFileTable *source_files);
    int (*spawn_for)(void *user, uint64_t parent_id, const FlatBytecode *bc,
                     uint64_t source_id, const char *source_kind, const char *event_name,
                     const char *handler_label, const FlatValue *args, size_t arg_count,
                     FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                     struct FlatFileTable *source_files,
                     const FlatEventSubscriptionOptions *options,
                     uint64_t *out_subscription_id);
    int (*stop_for)(void *user, uint64_t parent_id, uint64_t subscription_id);
    int (*cancel_for)(void *user, uint64_t parent_id, uint64_t subscription_id);
    int (*cancel_task)(void *user, uint64_t parent_id, uint64_t target_id);
    int (*shutdown)(void *user, uint64_t parent_id);
    int (*wait)(void *user, uint64_t waiter_id, uint64_t target_id);
    /* event_wait: 0=condition met, 1=parked, 2=timeout, -1=invalid/error. */
    int (*event_wait)(void *user, uint64_t task_id, uint64_t subscription_id,
                      int wait_kind, uint64_t target, uint64_t idle_ms,
                      uint64_t timeout_ms);
    /* dblm_wait_register: 1=parked, 2=completion already recorded, -1=invalid. */
    int (*dblm_wait_register)(void *user, uint64_t task_id, uint64_t source_id,
                              const FlatTaskDblmResizeSnapshot *initial,
                              uint64_t timeout_ms,
                              FlatTaskDblmResizeSnapshot *out_completed);
    /* dblm_wait_take: 1=result available (terminal or timeout), 0=none, -1=invalid. */
    int (*dblm_wait_take)(void *user, uint64_t task_id,
                          FlatTaskDblmResizeSnapshot *out_result);
    int (*dblm_wait_signal)(void *user, uint64_t source_id,
                            const FlatTaskDblmResizeSnapshot *terminal);
    int (*sleep)(void *user, uint64_t task_id, uint64_t delay_ms);
    int (*state)(void *user, uint64_t task_id, int *out_state);
    int (*result)(void *user, uint64_t task_id, FlatVmResult *out_result,
                  int *out_task_state);
    int (*channel_create)(void *user, uint64_t task_id, uint64_t *out_channel_id);
    int (*channel_set)(void *user, uint64_t task_id, uint64_t channel_id,
                       const char *name, const FlatValue *value,
                       FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                       struct FlatFileTable *source_files);
    int (*channel_var)(void *user, uint64_t task_id, uint64_t channel_id,
                       const char *name, FlatCollectionPool *destination_coll,
                       FlatStringPool *destination_pool,
                       struct FlatFileTable *destination_files, FlatValue *out_value);
    int (*channel_lock)(void *user, uint64_t task_id, uint64_t channel_id);
    int (*channel_unlock)(void *user, uint64_t task_id, uint64_t channel_id);
    int (*channel_revert)(void *user, uint64_t task_id, uint64_t channel_id);
    int (*channel_destroy)(void *user, uint64_t task_id, uint64_t channel_id);
    int (*mq_create)(void *user, uint64_t task_id, size_t capacity, uint64_t *out_queue_id);
    int (*mq_send)(void *user, uint64_t task_id, uint64_t queue_id,
                   const FlatValue *payload, FlatCollectionPool *source_coll,
                   FlatStringPool *source_pool, struct FlatFileTable *source_files);
    int (*mq_try_send)(void *user, uint64_t task_id, uint64_t queue_id,
                       const FlatValue *payload, FlatCollectionPool *source_coll,
                       FlatStringPool *source_pool, struct FlatFileTable *source_files);
    /* mq_try_receive: 0=delivered, 1=empty, -1=invalid/error. */
    int (*mq_receive)(void *user, uint64_t task_id, uint64_t queue_id,
                      FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                      struct FlatFileTable *destination_files,
                      uint64_t *out_message_id, FlatValue *out_payload);
    /* mq_receive_until: 0=delivered, 1=parked/retry, 2=timeout, -1=error. */
    int (*mq_receive_until)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t timeout_ms,
                      FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                      struct FlatFileTable *destination_files, uint64_t *out_message_id,
                      FlatValue *out_payload);
    int (*mq_try_receive)(void *user, uint64_t task_id, uint64_t queue_id,
                          FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                          struct FlatFileTable *destination_files,
                          uint64_t *out_message_id, FlatValue *out_payload);
    int (*mq_ack)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
    int (*mq_nack)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id, int requeue);
    int (*mq_count)(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
    int (*mq_drop)(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_dropped);
    int (*mq_send_lock)(void *user, uint64_t task_id, uint64_t queue_id);
    int (*mq_send_unlock)(void *user, uint64_t task_id, uint64_t queue_id);
    int (*mq_close)(void *user, uint64_t task_id, uint64_t queue_id);
    int (*mq_no_reply_count)(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
    int (*mq_get_no_reply)(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info);
    int (*mq_get_by_id)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id,
                        FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                        struct FlatFileTable *destination_files, FlatValue *out_payload);
    int (*mq_requeue)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
    int (*mq_discard)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id);
    int (*mq_set_retry_policy)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t max_attempts, uint64_t retry_delay_ms, uint64_t backoff, uint64_t max_retry_delay_ms);
    int (*mq_set_dead_letter_queue)(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t dead_letter_queue_id);
    int (*mq_dead_letter)(void *user, uint64_t task_id, uint64_t source_queue_id, uint64_t message_id);
    int (*mq_dlq_count)(void *user, uint64_t task_id, uint64_t queue_id, size_t *out_count);
    int (*mq_get_dlq)(void *user, uint64_t task_id, uint64_t queue_id, size_t index, FlatMqNoReplyInfo *out_info);
    int (*mq_get_dlq_by_id)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t message_id,
                            FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                            struct FlatFileTable *destination_files, FlatValue *out_payload);
    int (*mq_requeue_from_dlq)(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id, uint64_t destination_id);
    int (*mq_discard_dlq)(void *user, uint64_t task_id, uint64_t dlq_id, uint64_t message_id);
    int (*mq_state)(void *user, uint64_t task_id, uint64_t queue_id, FlatMqState *out_state);
    int (*mq_consumer_stats)(void *user, uint64_t task_id, uint64_t queue_id, uint64_t consumer_id, FlatMqConsumerStats *out_stats);
    int (*mq_retry_stats)(void *user, uint64_t task_id, uint64_t queue_id, FlatMqRetryStats *out_stats);
    int (*mq_dlq_stats)(void *user, uint64_t task_id, uint64_t queue_id, FlatMqDlqStats *out_stats);
    int (*sync_mx_create)(void *user, uint64_t task_id, uint64_t *out_mutex_id);
    /* mx_lock: 0=acquired healthy, 1=waiting/retry, 2=acquired poisoned, -1=error. */
    int (*sync_mx_lock)(void *user, uint64_t task_id, uint64_t mutex_id);
    int (*sync_mx_unlock)(void *user, uint64_t task_id, uint64_t mutex_id);
    int (*sync_mx_close)(void *user, uint64_t task_id, uint64_t mutex_id);
    int (*sync_mx_state)(void *user, uint64_t task_id, uint64_t mutex_id, int *out_state);
    int (*sync_mx_recover)(void *user, uint64_t task_id, uint64_t mutex_id);
    /* nl_lock: 0=acquired, 1=waiting/retry, -1=error. nl_try_lock: 0=acquired, 1=busy, -1=error. */
    int (*sync_nl_lock)(void *user, uint64_t task_id, const char *name);
    int (*sync_nl_try_lock)(void *user, uint64_t task_id, const char *name);
    int (*sync_nl_unlock)(void *user, uint64_t task_id, const char *name);
    int (*sync_rl_create)(void *user, uint64_t task_id, uint64_t *out_lock_id);
    /* rl_lock: 0=acquired, 2=waiting/retry, -1=error.
     * rl_try_lock: 0=acquired, 1=busy, -1=error. */
    int (*sync_rl_lock)(void *user, uint64_t task_id, uint64_t lock_id,
                        const char *name_space, const FlatSyncKey *keys, size_t key_count);
    int (*sync_rl_try_lock)(void *user, uint64_t task_id, uint64_t lock_id,
                            const char *name_space, const FlatSyncKey *keys, size_t key_count);
    int (*sync_rl_unlock)(void *user, uint64_t task_id, uint64_t lock_id,
                          const char *name_space, const FlatSyncKey *keys, size_t key_count);
    int (*sync_rl_close)(void *user, uint64_t task_id, uint64_t lock_id);
    /* Read-only snapshots: 0=success, out_locked is 0/1, negative=panic cause. */
    int (*sync_rl_is_locked)(void *user, uint64_t task_id, uint64_t lock_id,
                             const char *name_space, const FlatSyncKey *key, int *out_locked);
    int (*sync_rl_has_lock)(void *user, uint64_t task_id, uint64_t lock_id,
                            const char *name_space, const FlatSyncKey *key, int *out_locked);
    /* rw lock operations: blocking lock returns 2 when scheduler suspension is required;
     * try operations return 1 when busy. State: 0=UNLOCKED, 1=READ, 2=WRITE,
     * 3=POISONED, 4=RECOVERING. */
    int (*sync_rw_create)(void *user, uint64_t task_id, uint64_t *out_lock_id);
    int (*sync_rw_read_lock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_try_read_lock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_read_unlock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_write_lock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_try_write_lock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_write_unlock)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_state)(void *user, uint64_t task_id, uint64_t lock_id, int *out_state);
    int (*sync_rw_recover)(void *user, uint64_t task_id, uint64_t lock_id);
    int (*sync_rw_close)(void *user, uint64_t task_id, uint64_t lock_id);
    /* wg_wait: 0=complete, 1=waiting/retry, negative=PANIC cause. */
    int (*sync_wg_create)(void *user, uint64_t task_id, uint64_t *out_wait_group_id);
    int (*sync_wg_add)(void *user, uint64_t task_id, uint64_t wait_group_id,
                       const uint64_t *task_ids, size_t task_count);
    int (*sync_wg_close)(void *user, uint64_t task_id, uint64_t wait_group_id);
    int (*sync_wg_wait)(void *user, uint64_t task_id, uint64_t wait_group_id,
                        FlatSyncWaitGroupResult *out_result);
    /* br_wait: 0=completed, 1=waiting/retry, 2=permanently broken,
     * negative=invalid participant/handle or deadlock. */
    int (*sync_br_create)(void *user, uint64_t task_id,
                          const uint64_t *participant_ids, size_t participant_count,
                          uint64_t *out_barrier_id);
    int (*sync_br_wait)(void *user, uint64_t task_id, uint64_t barrier_id);
    /* br_gen: 0=success; br_state: 0=ACTIVE, 1=BROKEN; br_close: 0=closed,
     * -2=invalid handle, -3=active barrier or waiters remain. */
    int (*sync_br_gen)(void *user, uint64_t task_id, uint64_t barrier_id, uint64_t *out_generation);
    int (*sync_br_state)(void *user, uint64_t task_id, uint64_t barrier_id, int *out_state);
    int (*sync_br_close)(void *user, uint64_t task_id, uint64_t barrier_id);
    /* oc_enter: 0=already DONE, 1=caller owns initialization, 2=waiting/retry,
     * negative=invalid/recursive/closed. oc_complete publishes successful
     * normal return from the initializer block. */
    int (*sync_oc_create)(void *user, uint64_t task_id, uint64_t *out_once_id);
    int (*sync_oc_enter)(void *user, uint64_t task_id, uint64_t once_id);
    int (*sync_oc_complete)(void *user, uint64_t task_id, uint64_t once_id);
    /* FFI callback continuation completion/failure hooks. The VM calls exactly
     * one terminal hook for a claimed callback request. */
    int (*ffi_callback_complete)(void *user, uint64_t task_id, uint64_t request_token);
    int (*ffi_callback_fail)(void *user, uint64_t task_id, uint64_t request_token,
                             const char *reason);
    int (*sync_oc_close)(void *user, uint64_t task_id, uint64_t once_id);
    /* Atomic values are signed 64-bit integers. All operations are linearized
     * under the runtime scheduler mutex (sequentially consistent order). */
    int (*sync_at_create)(void *user, uint64_t task_id, int64_t initial, uint64_t *out_id);
    int (*sync_at_load)(void *user, uint64_t task_id, uint64_t id, int64_t *out_value);
    int (*sync_at_store)(void *user, uint64_t task_id, uint64_t id, int64_t value);
    int (*sync_at_add)(void *user, uint64_t task_id, uint64_t id, int64_t delta,
                       int64_t *out_value);
    int (*sync_at_swap)(void *user, uint64_t task_id, uint64_t id, int64_t value,
                            int64_t *out_previous);
    int (*sync_at_swap_if)(void *user, uint64_t task_id, uint64_t id,
                                    int64_t expected, int64_t desired, int *out_swapped);
    int (*sync_at_close)(void *user, uint64_t task_id, uint64_t id);
    int (*socket_supported)(void *user);
    int (*socket_connect)(void *user, const char *url, long connect_timeout_ms,
                          size_t max_frame_bytes, uint64_t *out_socket_id);
    int (*socket_send)(void *user, uint64_t socket_id, int opcode,
                       const void *data, size_t length);
    int (*socket_close)(void *user, uint64_t socket_id);
    int (*socket_listen)(void *user, const char *host, uint16_t port, int backlog,
                         uint64_t *out_listener_id, uint16_t *out_bound_port);
    /* Secure WebSocket listener: TLS handshake and RFC 6455 Upgrade are automatic. */
    int (*wss_listen)(void *user, const char *host, uint16_t port, int backlog,
                      const char *certificate_file, const char *private_key_file,
                      uint64_t *out_listener_id, uint16_t *out_bound_port);
    int (*socket_stop)(void *user, uint64_t listener_id);
    int (*socket_listener_source)(void *user, uint64_t listener_id, uint64_t *out_source_id);
    /* Server peer operations are nonblocking: 0=queued, 1=backpressure, -1=error. */
    int (*socket_server_send)(void *user, uint64_t peer_id, int opcode,
                              const void *data, size_t length);
    int (*socket_server_close)(void *user, uint64_t peer_id);
    int (*socket_server_close_all)(void *user, uint64_t listener_id);
    int (*socket_server_peer_state)(void *user, uint64_t peer_id);
    int (*socket_server_listener_state)(void *user, uint64_t listener_id);
    int (*socket_server_listener_peers)(void *user, uint64_t listener_id, uint64_t **out_ids, size_t *out_count);
    /* Raw TCP server operations: send returns 0=queued, 1=backpressure, -1=error. */
    int (*tcp_connect)(void *user, const char *host, uint16_t port, uint32_t timeout_ms,
                       uint64_t *out_socket_id, uint64_t *out_source_id);
    /* TLS connect performs DNS, TCP connect, and the verified TLS handshake automatically. */
    int (*tls_connect)(void *user, const char *host, uint16_t port, uint32_t timeout_ms,
                       const char *peer_hostname, const char *ca_file,
                       uint64_t *out_socket_id, uint64_t *out_source_id);
    /* TLS listen owns an immutable server context snapshot on success. */
    int (*tls_listen)(void *user, const char *host, uint16_t port, int backlog,
                      const char *certificate_file, const char *private_key_file,
                      uint64_t *out_listener_id, uint64_t *out_source_id,
                      uint16_t *out_bound_port);
    int (*tcp_peer_source)(void *user, uint64_t socket_id, uint64_t *out_source_id);
    int (*tcp_listen)(void *user, const char *host, uint16_t port, int backlog,
                      uint64_t *out_listener_id, uint64_t *out_source_id, uint16_t *out_bound_port);
    int (*tcp_listener_source)(void *user, uint64_t listener_id, uint64_t *out_source_id);
    int (*tcp_listener_port)(void *user, uint64_t listener_id, uint16_t *out_bound_port);
    int (*tcp_stop)(void *user, uint64_t listener_id);
    int (*tcp_send)(void *user, uint64_t peer_id, const void *data, size_t length);
    int (*tcp_shutdown_write)(void *user, uint64_t peer_id);
    int (*tcp_close)(void *user, uint64_t peer_id);
    int (*tcp_peer_state)(void *user, uint64_t peer_id);
    /* tcp_wait_io: 1=parked, 0=not parked, -1=invalid, -10=Channel transaction held.
     * ERROR/HANGUP wake any waiter regardless of its requested readiness mask. */
    int (*tcp_wait_io)(void *user, uint64_t task_id, uint64_t peer_id, unsigned events);
    int (*tcp_listener_state)(void *user, uint64_t listener_id);
    int (*udp_bind)(void *user, const char *host, uint16_t port, uint64_t *out_socket_id, uint64_t *out_source_id, uint16_t *out_bound_port);
    int (*udp_source)(void *user, uint64_t socket_id, uint64_t *out_source_id);
    int (*udp_bound_port)(void *user, uint64_t socket_id, uint16_t *out_bound_port);
    int (*udp_send_to)(void *user, uint64_t socket_id, const char *host, uint16_t port, const void *data, size_t length);
    int (*udp_close)(void *user, uint64_t socket_id);
    int (*udp_state)(void *user, uint64_t socket_id);
    /* UIWeb browser/native host operations. Return 0 on success; state uses
     * 0=created, 1=running, 2=stopped. wait returns 0=stopped, 1=still running. */
    int (*uiweb_create)(void *user, uint64_t task_id, uint64_t *out_window_id);
    int (*uiweb_start)(void *user, uint64_t task_id, uint64_t *out_ui_id);
    int (*uiweb_html)(void *user, uint64_t task_id, uint64_t window_id, const char *html);
    int (*uiweb_title)(void *user, uint64_t task_id, uint64_t window_id, const char *title);
    int (*uiweb_evaljs)(void *user, uint64_t task_id, uint64_t window_id, const char *javascript);
    int (*uiweb_close)(void *user, uint64_t task_id, uint64_t window_id);
    int (*uiweb_stop)(void *user, uint64_t task_id, uint64_t ui_id);
    int (*uiweb_wait)(void *user, uint64_t task_id, uint64_t ui_id);
    int (*uiweb_state)(void *user, uint64_t task_id, uint64_t ui_id, int *out_state);
    /* Topic status codes match FlatRuntimeTopicStatus (see flat_runtime_topic.h). */
    int (*topic_create)(void *user, uint64_t task_id, uint64_t *out_topic_id);
    int (*topic_create_event)(void *user, uint64_t task_id, uint64_t topic_id,
                              const char *event_name);
    int (*topic_emit)(void *user, uint64_t task_id, uint64_t topic_id, const char *event_name,
                      const FlatValue *value, FlatCollectionPool *source_coll,
                      FlatStringPool *source_pool, struct FlatFileTable *source_files);
    int (*topic_close_event)(void *user, uint64_t task_id, uint64_t topic_id,
                             const char *event_name);
    int (*topic_close_topic)(void *user, uint64_t task_id, uint64_t topic_id);
    /* 0=live, 1=closed, -1=unknown. */
    int (*topic_resource_state)(void *user, uint64_t topic_id);
} FlatTaskNativeBridge;

#endif
