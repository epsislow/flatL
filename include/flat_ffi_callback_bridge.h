#ifndef FLAT_FFI_CALLBACK_BRIDGE_H
#define FLAT_FFI_CALLBACK_BRIDGE_H

#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatFfiCallbackBridge FlatFfiCallbackBridge;
typedef int (*FlatFfiCallbackBridgeHandler)(void *user, const void *payload,
                                             size_t payload_size, void *result,
                                             size_t result_size);

/* A native caller submits an owned byte payload and blocks until the VM-side
 * owner pumps the request. The pump callback must run only on the VM thread. */
FlatFfiCallbackBridge *flat_ffi_callback_bridge_create(void);
void flat_ffi_callback_bridge_destroy(FlatFfiCallbackBridge *bridge);
int flat_ffi_callback_bridge_invoke(FlatFfiCallbackBridge *bridge,
                                    const void *payload, size_t payload_size,
                                    void *result, size_t result_size);
/* Processes at most one queued request on the calling (VM) thread:
 * 1=request processed, 0=no request, -1=invalid/closed. */
int flat_ffi_callback_bridge_pump(FlatFfiCallbackBridge *bridge,
                                  FlatFfiCallbackBridgeHandler handler,
                                  void *user);
#ifdef __cplusplus
}
#endif
#endif
