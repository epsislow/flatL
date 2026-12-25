#ifndef FLAT_FFI_CALLBACK_BRIDGE_H
#define FLAT_FFI_CALLBACK_BRIDGE_H

#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatFfiCallbackBridge FlatFfiCallbackBridge;
typedef struct FlatFfiCallbackRequest FlatFfiCallbackRequest;
typedef int (*FlatFfiCallbackBridgeHandler)(void *user, const void *payload,
                                             size_t payload_size, void *result,
                                             size_t result_size);

/* A native caller submits an owned byte payload and blocks until the VM-side
 * owner pumps the request. The pump callback must run only on the VM thread. */
FlatFfiCallbackBridge *flat_ffi_callback_bridge_create(void);
/* Closes admission, rejects queued requests, and waits for both invocations
 * and VM-side pump handlers already in progress. Do not call from a handler
 * currently executing through this bridge. */
void flat_ffi_callback_bridge_destroy(FlatFfiCallbackBridge *bridge);
int flat_ffi_callback_bridge_invoke(FlatFfiCallbackBridge *bridge,
                                    const void *payload, size_t payload_size,
                                    void *result, size_t result_size);
/* Processes at most one queued request on the calling (VM) thread. Only one
 * owner thread should pump a bridge at a time. destroy() waits for an active
 * handler to return. The pump callback must not destroy its own bridge.
 *
 * 1=request processed, 0=no request, -1=invalid/closed. */
/* Split-phase API for VM continuations: take() transfers one request to the
 * VM thread without executing user code. The request remains valid until
 * complete() and keeps destroy() waiting. Payload/result buffers are owned by
 * the waiting native invocation and must not be retained after complete().
 * take: 1=request, 0=empty, -1=invalid/closed. */
int flat_ffi_callback_bridge_take(FlatFfiCallbackBridge *bridge,
                                  FlatFfiCallbackRequest **out_request);
const void *flat_ffi_callback_request_payload(const FlatFfiCallbackRequest *request,
                                               size_t *out_size);
size_t flat_ffi_callback_request_result_size(const FlatFfiCallbackRequest *request);
int flat_ffi_callback_bridge_complete(FlatFfiCallbackBridge *bridge,
                                      FlatFfiCallbackRequest *request,
                                      int status, const void *result,
                                      size_t result_size);
int flat_ffi_callback_bridge_pump(FlatFfiCallbackBridge *bridge,
                                  FlatFfiCallbackBridgeHandler handler,
                                  void *user);
#ifdef __cplusplus
}
#endif
#endif
