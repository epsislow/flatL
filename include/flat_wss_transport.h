#ifndef FLAT_WSS_TRANSPORT_H
#define FLAT_WSS_TRANSPORT_H
#include "flat_ws_transport.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct FlatWssConnection FlatWssConnection;
int flat_wss_supported(void);
int flat_wss_connect(const char *url, long timeout_ms, FlatWssConnection **out,
                     char *error, size_t error_capacity);
int flat_wss_send(FlatWssConnection *connection, FlatWsOpcode opcode,
                  const void *data, size_t length, long timeout_ms,
                  char *error, size_t error_capacity);
int flat_wss_receive(FlatWssConnection *connection, long timeout_ms,
                     size_t max_frame_bytes, FlatWsMessage *out,
                     char *error, size_t error_capacity);
void flat_wss_close(FlatWssConnection *connection, long timeout_ms);
#ifdef __cplusplus
}
#endif
#endif
