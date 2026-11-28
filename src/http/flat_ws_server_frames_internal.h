#ifndef FLAT_WS_SERVER_FRAMES_INTERNAL_H
#define FLAT_WS_SERVER_FRAMES_INTERNAL_H
#include "flat_ws_server_transport.h"
#include "flat_sync.h"
int flat_ws_server_frame_encode(FlatWsServerOpcode opcode, const void *data,
                                unsigned long length, unsigned char **out_data,
                                size_t *out_length, char *error,
                                unsigned long error_capacity);
/* Nonblocking raw send: 0=some bytes sent, 1=would block, -1=closed/error. */
int flat_ws_server_peer_send_bytes_nonblocking(intptr_t peer,
                                                const unsigned char *data,
                                                size_t length,
                                                size_t *out_sent);
int flat_ws_server_peer_receive_internal(intptr_t peer, long timeout_ms, unsigned long max_message_bytes, FlatWsServerMessage *out_message, char *error, unsigned long error_capacity, FlatMutex *send_mutex);
#endif
