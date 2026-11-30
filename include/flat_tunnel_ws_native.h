#ifndef FLAT_TUNNEL_WS_NATIVE_H
#define FLAT_TUNNEL_WS_NATIVE_H

#include "flat_tunnel_ws_adapter.h"
#include "flat_tunnel_ws_gateway.h"
#include "flat_ws_transport.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsNativeClient FlatTunnelWsNativeClient;
typedef struct FlatTunnelWsNativePeer FlatTunnelWsNativePeer;

/* Native client binding. The object owns its WebSocket connection and drives
 * the FLT1 adapter synchronously from poll(). Do not call methods concurrently.
 * timeout_ms is used for adapter-generated sends and defaults to 5000 when <=0. */
int flat_tunnel_ws_native_client_connect(
    const char *url, const unsigned char *token, size_t token_length,
    long connect_timeout_ms, long io_timeout_ms, size_t max_frame_bytes,
    const FlatTunnelWsAdapterCallbacks *callbacks, void *callback_context,
    FlatTunnelWsNativeClient **out_client, char *error, size_t error_capacity);
/* poll: 0=one event processed, 1=timeout, 2=transport closed, -1=error. */
int flat_tunnel_ws_native_client_poll(FlatTunnelWsNativeClient *client,
                                      long timeout_ms, char *error,
                                      size_t error_capacity);
int flat_tunnel_ws_native_client_send(FlatTunnelWsNativeClient *client,
                                      const FlatTunnelMessage *message);
int flat_tunnel_ws_native_client_ping(FlatTunnelWsNativeClient *client,
                                      uint64_t nonce);
int flat_tunnel_ws_native_client_close(FlatTunnelWsNativeClient *client);
FlatTunnelWsAdapterState flat_tunnel_ws_native_client_state(
    const FlatTunnelWsNativeClient *client);
void flat_tunnel_ws_native_client_destroy(FlatTunnelWsNativeClient *client);

/* Native gateway binding. The caller must accept and complete the RFC 6455
 * upgrade before creating this object. Ownership of the upgraded peer
 * descriptor transfers to the object only when creation succeeds. Calls are serialized by the caller. */
FlatTunnelWsNativePeer *flat_tunnel_ws_native_peer_create(
    intptr_t upgraded_peer, size_t max_frame_bytes,
    const FlatTunnelWsGatewayCallbacks *callbacks, void *callback_context);
/* poll: 0=one event processed, 1=timeout, 2=peer closed, -1=error. */
int flat_tunnel_ws_native_peer_poll(FlatTunnelWsNativePeer *peer,
                                    long timeout_ms, char *error,
                                    size_t error_capacity);
int flat_tunnel_ws_native_peer_send(FlatTunnelWsNativePeer *peer,
                                    const FlatTunnelMessage *message);
FlatTunnelWsGatewayState flat_tunnel_ws_native_peer_state(
    const FlatTunnelWsNativePeer *peer);
void flat_tunnel_ws_native_peer_close(FlatTunnelWsNativePeer *peer);
void flat_tunnel_ws_native_peer_destroy(FlatTunnelWsNativePeer *peer);

#ifdef __cplusplus
}
#endif
#endif
