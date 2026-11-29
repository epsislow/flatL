#ifndef FLAT_UDP_TRANSPORT_H
#define FLAT_UDP_TRANSPORT_H

#include "flat_tcp_transport.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Raw UDP datagram primitives. The descriptor is native and must never be
 * exposed to FlatL; runtime-owned numeric IDs are a later integration layer. */
typedef FlatTcpDescriptor FlatUdpDescriptor;
#define FLAT_UDP_INVALID_DESCRIPTOR FLAT_TCP_INVALID_DESCRIPTOR

typedef enum FlatUdpIoResult {
    FLAT_UDP_IO_ERROR = -1,
    FLAT_UDP_IO_WOULD_BLOCK = -2,
    /* The datagram was consumed but did not fit in the caller's buffer. */
    FLAT_UDP_IO_TRUNCATED = -3
} FlatUdpIoResult;

/* Uses the process Winsock reference count shared with the TCP transport. */
int flat_udp_platform_init(void);
int flat_udp_platform_cleanup(void);

/* Creates a nonblocking datagram socket and binds it to a numeric IPv4/IPv6
 * address. host NULL, empty or "*" selects IPv4 wildcard. Port 0 is valid.
 * out_bound_address receives the actual local address/port when requested. */
int flat_udp_socket_bind(const FlatTcpAddress *address,
                         FlatUdpDescriptor *out_socket,
                         FlatTcpAddress *out_bound_address);

/* Sends exactly one datagram. Returns its byte length (including zero for an
 * empty datagram), WOULD_BLOCK, or ERROR. A successful return is local send
 * acceptance only; it does not guarantee delivery. */
long flat_udp_socket_send_to(FlatUdpDescriptor socket,
                             const FlatTcpAddress *destination,
                             const void *data, size_t length);

/* Receives exactly one datagram. Returns its byte length, WOULD_BLOCK,
 * TRUNCATED, or ERROR. A zero return is a valid empty datagram. On success,
 * out_remote_address identifies the sender. Truncated datagrams are consumed
 * and reported distinctly; their partial bytes must not be treated as whole. */
long flat_udp_socket_receive_from(FlatUdpDescriptor socket,
                                  void *buffer, size_t capacity,
                                  FlatTcpAddress *out_remote_address);

int flat_udp_socket_get_local_address(FlatUdpDescriptor socket,
                                      FlatTcpAddress *out_address);
int flat_udp_socket_close(FlatUdpDescriptor socket);

#ifdef __cplusplus
}
#endif
#endif
