#ifndef FLAT_TCP_TRANSPORT_H
#define FLAT_TCP_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Raw TCP primitives. Descriptors are native handles and must remain internal
 * to the host/runtime; FlatL code will receive runtime-owned numeric IDs. */
typedef intptr_t FlatTcpDescriptor;
#define FLAT_TCP_INVALID_DESCRIPTOR ((FlatTcpDescriptor)-1)

typedef struct FlatTcpAddress {
    /* family is 4 for IPv4 or 6 for IPv6. address contains 4 or 16 bytes. */
    int family;
    unsigned char address[16];
    uint16_t port;
} FlatTcpAddress;

typedef enum FlatTcpIoResult {
    FLAT_TCP_IO_ERROR = -1,
    FLAT_TCP_IO_WOULD_BLOCK = -2,
    FLAT_TCP_IO_EOF = 0
} FlatTcpIoResult;

/* Winsock startup is reference-counted per process. POSIX implementations are
 * no-ops. Pair every successful init with one cleanup. */
int flat_tcp_platform_init(void);
int flat_tcp_platform_cleanup(void);

/* Numeric IPv4/IPv6 parsing only. DNS is intentionally handled by the future
 * runtime resolver queue, never synchronously by this transport layer. A NULL
 * host or "*" selects the IPv4 wildcard address. */
int flat_tcp_address_parse(const char *host, uint16_t port, FlatTcpAddress *out);
/* Format a numeric peer address without its port. */
int flat_tcp_address_format(const FlatTcpAddress *address, char *output, size_t capacity);

/* Nonblocking TCP operations. connect returns 0 when connected immediately,
 * 1 when the handshake is in progress, and -1 on failure. */
int flat_tcp_socket_create_for_address(const FlatTcpAddress *address,
                                       FlatTcpDescriptor *out_socket);
int flat_tcp_socket_connect(FlatTcpDescriptor socket,
                            const FlatTcpAddress *address);
int flat_tcp_socket_listen(const FlatTcpAddress *address, int backlog,
                           FlatTcpDescriptor *out_listener,
                           FlatTcpAddress *out_bound_address);
/* accept returns 0 on success, 1 when no connection is ready, -1 on error. */
int flat_tcp_socket_accept(FlatTcpDescriptor listener,
                           FlatTcpDescriptor *out_socket,
                           FlatTcpAddress *out_remote_address);
/* read/write return transferred byte count, WOULD_BLOCK, or ERROR. read
 * returns EOF (0) only when the peer has performed an orderly write shutdown. */
long flat_tcp_socket_read(FlatTcpDescriptor socket, void *buffer, size_t capacity);
long flat_tcp_socket_write(FlatTcpDescriptor socket, const void *buffer, size_t length);
int flat_tcp_socket_shutdown_write(FlatTcpDescriptor socket);
int flat_tcp_socket_get_error(FlatTcpDescriptor socket, int *out_error);
int flat_tcp_socket_get_local_address(FlatTcpDescriptor socket,
                                      FlatTcpAddress *out_address);
int flat_tcp_socket_get_remote_address(FlatTcpDescriptor socket,
                                       FlatTcpAddress *out_address);
int flat_tcp_socket_close(FlatTcpDescriptor socket);

/* Bounded all-or-nothing byte queue used for stream input/output accounting.
 * append returns 0 on success, 1 when capacity is insufficient, -1 on error. */
typedef struct FlatTcpBuffer FlatTcpBuffer;
FlatTcpBuffer *flat_tcp_buffer_create(size_t capacity);
void flat_tcp_buffer_destroy(FlatTcpBuffer *buffer);
size_t flat_tcp_buffer_size(const FlatTcpBuffer *buffer);
size_t flat_tcp_buffer_capacity(const FlatTcpBuffer *buffer);
int flat_tcp_buffer_append(FlatTcpBuffer *buffer, const void *data, size_t length);
/* Copy and consume up to capacity bytes. */
size_t flat_tcp_buffer_read(FlatTcpBuffer *buffer, void *out, size_t capacity);
/* Copy without consuming. */
size_t flat_tcp_buffer_peek(const FlatTcpBuffer *buffer, void *out, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
