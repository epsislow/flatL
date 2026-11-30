#ifndef FLAT_TUNNEL_WS_BROWSER_H
#define FLAT_TUNNEL_WS_BROWSER_H

#include "flat_tunnel_ws_adapter.h"
#include "flat_ws_event_client.h"
#include "flat_runtime_event.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsBrowserClient FlatTunnelWsBrowserClient;

/* Browser WebSocket binding. The browser owns the actual socket; this object
 * consumes its runtime socket events from poll() and drives the FLT1 adapter.
 * Calls must be serialized on the browser/main thread. The runtime must outlive
 * this object. token is copied and securely cleared after the open event starts
 * the HELLO handshake (and on every terminal/error path).
 */
int flat_tunnel_ws_browser_client_connect(
    FlatRuntime *runtime, uint64_t socket_id, const char *url,
    const unsigned char *token, size_t token_length,
    long connect_timeout_ms, size_t max_frame_bytes,
    const FlatTunnelWsAdapterCallbacks *callbacks, void *callback_context,
    FlatTunnelWsBrowserClient **out_client, char *error, size_t error_capacity);

/* Consume at most max_events runtime events. Returns number processed, 0 when
 * no event is queued, and -1 on a terminal/protocol/transport error. */
int flat_tunnel_ws_browser_client_poll(FlatTunnelWsBrowserClient *client,
                                       size_t max_events);
int flat_tunnel_ws_browser_client_send(FlatTunnelWsBrowserClient *client,
                                        const FlatTunnelMessage *message);
int flat_tunnel_ws_browser_client_ping(FlatTunnelWsBrowserClient *client,
                                        uint64_t nonce);
int flat_tunnel_ws_browser_client_close(FlatTunnelWsBrowserClient *client);
FlatTunnelWsAdapterState flat_tunnel_ws_browser_client_state(
    const FlatTunnelWsBrowserClient *client);
void flat_tunnel_ws_browser_client_destroy(FlatTunnelWsBrowserClient *client);

#ifdef __cplusplus
}
#endif
#endif
