#ifndef FLAT_WS_SERVER_TRANSPORT_H
#define FLAT_WS_SERVER_TRANSPORT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatWsServerListener FlatWsServerListener;
typedef struct FlatWsServerUpgrade FlatWsServerUpgrade;
typedef int (*FlatWsServerUpgradeReadFn)(void *context, unsigned char *buffer,
                                         size_t capacity, size_t *out_read);
typedef int (*FlatWsServerUpgradeWriteFn)(void *context, const unsigned char *data,
                                          size_t length, size_t *out_written);

typedef enum FlatWsServerOpcode {
    FLAT_WS_SERVER_TEXT = 1, FLAT_WS_SERVER_BINARY = 2,
    FLAT_WS_SERVER_CLOSE = 8, FLAT_WS_SERVER_PING = 9, FLAT_WS_SERVER_PONG = 10
} FlatWsServerOpcode;
typedef struct FlatWsServerMessage {
    FlatWsServerOpcode opcode;
    unsigned char *data;
    unsigned long length;
} FlatWsServerMessage;

/* Incremental client-frame decoder. feed() consumes only bytes needed to
 * produce at most one event; callers retain any unconsumed suffix. It accepts
 * masked client frames, validates RFC 6455 framing/UTF-8, reassembles fragmented
 * data messages, and exposes PING/PONG/CLOSE as control events. Returns
 * 1=event produced, 0=more bytes required, -1=protocol/resource error. */
typedef struct FlatWsServerFrameReader FlatWsServerFrameReader;
typedef struct FlatWsServerFrameEvent {
    FlatWsServerOpcode opcode;
    unsigned char *data;
    unsigned long length;
} FlatWsServerFrameEvent;
FlatWsServerFrameReader *flat_ws_server_frame_reader_create(unsigned long max_message_bytes);
void flat_ws_server_frame_reader_destroy(FlatWsServerFrameReader *reader);
int flat_ws_server_frame_reader_feed(FlatWsServerFrameReader *reader,
                                     const unsigned char *data, size_t length,
                                     size_t *out_consumed,
                                     FlatWsServerFrameEvent *out_event,
                                     char *error, unsigned long error_capacity);
void flat_ws_server_frame_event_free(FlatWsServerFrameEvent *event);

/* Native TCP listening socket used by the WebSocket server transport.
 * This low-level layer only owns the listening endpoint; accepted peers are
 * upgraded and managed by the WebSocket protocol layer. */
int flat_ws_server_listener_open(const char *host, uint16_t port, int backlog,
                                 FlatWsServerListener **out_listener,
                                 uint16_t *out_bound_port,
                                 char *error, unsigned long error_capacity);
/* Borrowed native descriptor for readiness registration. The listener remains
 * owned by its transport/registry and must not be closed by the caller. */
intptr_t flat_ws_server_listener_descriptor(FlatWsServerListener *listener);
/* Accept one TCP peer. timeout_ms: 0 = non-blocking, -1 = wait indefinitely. */
int flat_ws_server_listener_accept(FlatWsServerListener *listener,
                                   long timeout_ms, intptr_t *out_peer,
                                   char *error, unsigned long error_capacity);
/* Read and validate one RFC 6455 HTTP/1.1 upgrade request and write the
 * 101 Switching Protocols response. Reads exactly through CRLFCRLF so any
 * following WebSocket frame bytes remain available to the protocol layer.
 * timeout_ms: 0 = non-blocking, -1 = wait indefinitely. Returns 0 on success. */
int flat_ws_server_peer_accept_upgrade(intptr_t peer, long timeout_ms,
                                       char *error, unsigned long error_capacity);
/* Incremental, nonblocking HTTP Upgrade. begin() temporarily makes the peer
 * socket nonblocking. step() consumes whatever input is currently available
 * and writes as much of the 101 response as possible: 0=pending, 1=complete,
 * -1=protocol/I/O error. destroy() restores the socket's previous blocking
 * mode and releases state. The caller owns the peer descriptor throughout. */
FlatWsServerUpgrade *flat_ws_server_upgrade_begin(intptr_t peer,
                                                   char *error,
                                                   unsigned long error_capacity);
/* Transport-backed variant. The caller configures the underlying descriptor
 * as nonblocking and retains ownership of both descriptor and transport. */
FlatWsServerUpgrade *flat_ws_server_upgrade_begin_io(
                                                   intptr_t peer, void *io_context,
                                                   FlatWsServerUpgradeReadFn read_fn,
                                                   FlatWsServerUpgradeWriteFn write_fn,
                                                   char *error,
                                                   unsigned long error_capacity);
int flat_ws_server_upgrade_step(FlatWsServerUpgrade *upgrade,
                               char *error, unsigned long error_capacity);
/* Readiness mask for the next step: 1=read, 2=write. */
unsigned flat_ws_server_upgrade_wanted_events(const FlatWsServerUpgrade *upgrade);
void flat_ws_server_upgrade_destroy(FlatWsServerUpgrade *upgrade);
/* Send one unfragmented, unmasked server frame. Control payloads <= 125 bytes. */
int flat_ws_server_peer_send(intptr_t peer, FlatWsServerOpcode opcode,
                             const void *data, unsigned long length,
                             char *error, unsigned long error_capacity);
/* Receive/reassemble one client text or binary message. Client frames must be
 * masked. Ping is answered automatically; pong is ignored; close is echoed
 * and returns 2. Returns 0=message, 1=timeout, -1=error. */
int flat_ws_server_peer_receive(intptr_t peer, long timeout_ms,
                                unsigned long max_message_bytes,
                                FlatWsServerMessage *out_message,
                                char *error, unsigned long error_capacity);
void flat_ws_server_message_free(FlatWsServerMessage *message);
/* Runtime reactor helpers. set_nonblocking() changes the descriptor mode;
 * recv_nonblocking() returns 1 for bytes, 0 for would-block, and -1 for EOF/error. */
int flat_ws_server_peer_set_nonblocking(intptr_t peer, int enabled);
int flat_ws_server_peer_recv_nonblocking(intptr_t peer, unsigned char *buffer,
                                         size_t capacity, size_t *out_received);
void flat_ws_server_peer_shutdown(intptr_t peer);
void flat_ws_server_peer_close(intptr_t peer);
void flat_ws_server_listener_shutdown(FlatWsServerListener *listener);
void flat_ws_server_listener_close(FlatWsServerListener *listener);

#ifdef __cplusplus
}
#endif
#endif
