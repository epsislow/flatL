#include "flat_tcp_transport.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "flat_sync.h"

#include <stdlib.h>
#include <string.h>
#include <limits.h>

#ifdef _WIN32
typedef SOCKET TcpSocket;
#define TCP_INVALID INVALID_SOCKET
#define tcp_close closesocket
static FlatMutex g_winsock_mutex = FLAT_MUTEX_INITIALIZER;
static unsigned g_winsock_refs;
#else
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
typedef int TcpSocket;
#define TCP_INVALID (-1)
#define tcp_close close
#endif

typedef struct FlatTcpBufferImpl {
    unsigned char *data;
    size_t capacity;
    size_t head;
    size_t length;
} FlatTcpBufferImpl;

struct FlatTcpBuffer { FlatTcpBufferImpl impl; };

static TcpSocket tcp_native(FlatTcpDescriptor descriptor) {
#ifdef _WIN32
    return (SOCKET)(uintptr_t)descriptor;
#else
    return (int)descriptor;
#endif
}
static FlatTcpDescriptor tcp_public(TcpSocket socket) {
#ifdef _WIN32
    return (FlatTcpDescriptor)(uintptr_t)socket;
#else
    return (FlatTcpDescriptor)socket;
#endif
}
static int tcp_would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EALREADY;
#endif
}
static int tcp_set_nonblocking(TcpSocket socket) {
#ifdef _WIN32
    u_long enabled = 1;
    return ioctlsocket(socket, FIONBIO, &enabled) == 0 ? 0 : -1;
#else
    int flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0 || fcntl(socket, F_SETFL, flags | O_NONBLOCK) != 0) return -1;
    (void)fcntl(socket, F_SETFD, FD_CLOEXEC);
    return 0;
#endif
}
static int tcp_configure_socket(TcpSocket socket) {
#ifndef _WIN32
    (void)socket;
#ifdef SO_NOSIGPIPE
    int enabled = 1;
    if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof enabled) != 0) return -1;
#endif
#else
    (void)socket;
#endif
    return 0;
}
static int tcp_address_to_native(const FlatTcpAddress *address,
                                 struct sockaddr_storage *storage,
                                 size_t *length) {
    if (!address || !storage || !length) return -1;
    memset(storage, 0, sizeof *storage);
    if (address->family == 4) {
        struct sockaddr_in *v4 = (struct sockaddr_in *)storage;
        v4->sin_family = AF_INET;
        v4->sin_port = htons(address->port);
        memcpy(&v4->sin_addr, address->address, 4);
        *length = sizeof *v4;
        return 0;
    }
    if (address->family == 6) {
        struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)storage;
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(address->port);
        memcpy(&v6->sin6_addr, address->address, 16);
        *length = sizeof *v6;
        return 0;
    }
    return -1;
}
static int tcp_address_from_native(const struct sockaddr *native,
                                   FlatTcpAddress *out) {
    if (!native || !out) return -1;
    memset(out, 0, sizeof *out);
    if (native->sa_family == AF_INET) {
        const struct sockaddr_in *v4 = (const struct sockaddr_in *)native;
        out->family = 4;
        out->port = ntohs(v4->sin_port);
        memcpy(out->address, &v4->sin_addr, 4);
        return 0;
    }
    if (native->sa_family == AF_INET6) {
        const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)native;
        out->family = 6;
        out->port = ntohs(v6->sin6_port);
        memcpy(out->address, &v6->sin6_addr, 16);
        return 0;
    }
    return -1;
}

int flat_tcp_platform_init(void) {
#ifdef _WIN32
    WSADATA data;
    int rc = -1;
    if (flat_mutex_lock(&g_winsock_mutex) != 0) return -1;
    if (g_winsock_refs == 0 && WSAStartup(MAKEWORD(2, 2), &data) != 0) goto done;
    if (g_winsock_refs == UINT_MAX) goto done;
    g_winsock_refs++;
    rc = 0;
done:
    flat_mutex_unlock(&g_winsock_mutex);
    return rc;
#else
    return 0;
#endif
}
int flat_tcp_platform_cleanup(void) {
#ifdef _WIN32
    int rc = -1;
    if (flat_mutex_lock(&g_winsock_mutex) != 0) return -1;
    if (!g_winsock_refs) goto done;
    g_winsock_refs--;
    if (!g_winsock_refs && WSACleanup() != 0) { g_winsock_refs++; goto done; }
    rc = 0;
done:
    flat_mutex_unlock(&g_winsock_mutex);
    return rc;
#else
    return 0;
#endif
}

int flat_tcp_address_parse(const char *host, uint16_t port, FlatTcpAddress *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (!host || !*host || strcmp(host, "*") == 0) {
        struct in_addr any4;
        any4.s_addr = htonl(INADDR_ANY);
        out->family = 4; out->port = port;
        memcpy(out->address, &any4, 4);
        return 0;
    }
    if (inet_pton(AF_INET, host, out->address) == 1) {
        out->family = 4; out->port = port; return 0;
    }
    if (inet_pton(AF_INET6, host, out->address) == 1) {
        out->family = 6; out->port = port; return 0;
    }
    return -1;
}

static int tcp_create_family(int family, TcpSocket *out);


int flat_tcp_socket_create_for_address(const FlatTcpAddress *address,
                                       FlatTcpDescriptor *out_socket) {
    TcpSocket s;
    int family;
    if (!out_socket || !address || (address->family != 4 && address->family != 6)) return -1;
    *out_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    family = address->family == 4 ? AF_INET : AF_INET6;
    if (tcp_create_family(family, &s) != 0) return -1;
    *out_socket = tcp_public(s);
    return 0;
}

int flat_tcp_socket_connect(FlatTcpDescriptor descriptor,
                            const FlatTcpAddress *address) {
    TcpSocket s = tcp_native(descriptor);
    struct sockaddr_storage storage;
    size_t length;
    int rc;
    if (s == TCP_INVALID || tcp_address_to_native(address, &storage, &length) != 0) return -1;
    rc = connect(s, (struct sockaddr *)&storage, (int)length);
    if (rc == 0) return 0;
    if (tcp_would_block()) return 1;
    return -1;
}

static int tcp_create_family(int family, TcpSocket *out) {
    TcpSocket s;
    if (!out) return -1;
    s = socket(family, SOCK_STREAM, IPPROTO_TCP);
    if (s == TCP_INVALID) return -1;
    if (tcp_set_nonblocking(s) != 0 || tcp_configure_socket(s) != 0) { tcp_close(s); return -1; }
    *out = s;
    return 0;
}

int flat_tcp_socket_listen(const FlatTcpAddress *address, int backlog,
                           FlatTcpDescriptor *out_listener,
                           FlatTcpAddress *out_bound_address) {
    struct sockaddr_storage storage, bound;
    size_t length;
#ifdef _WIN32
    int bound_length = (int)sizeof bound;
#else
    socklen_t bound_length = (socklen_t)sizeof bound;
#endif
    TcpSocket s;
    int yes = 1;
    if (!out_listener || backlog < 1 || tcp_address_to_native(address, &storage, &length) != 0) return -1;
    *out_listener = FLAT_TCP_INVALID_DESCRIPTOR;
    if (tcp_create_family(((struct sockaddr *)&storage)->sa_family, &s) != 0) return -1;
#ifdef _WIN32
    if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof yes) != 0) goto fail;
#else
    if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) != 0) goto fail;
#endif
    if (bind(s, (struct sockaddr *)&storage, (int)length) != 0 || listen(s, backlog) != 0) goto fail;
    if (out_bound_address) {
        if (getsockname(s, (struct sockaddr *)&bound, &bound_length) != 0 ||
            tcp_address_from_native((struct sockaddr *)&bound, out_bound_address) != 0) goto fail;
    }
    *out_listener = tcp_public(s);
    return 0;
fail:
    tcp_close(s);
    return -1;
}

int flat_tcp_socket_accept(FlatTcpDescriptor listener,
                           FlatTcpDescriptor *out_socket,
                           FlatTcpAddress *out_remote_address) {
    struct sockaddr_storage remote;
#ifdef _WIN32
    int remote_length = (int)sizeof remote;
#else
    socklen_t remote_length = (socklen_t)sizeof remote;
#endif
    TcpSocket accepted;
    if (!out_socket) return -1;
    *out_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    accepted = accept(tcp_native(listener), (struct sockaddr *)&remote, &remote_length);
    if (accepted == TCP_INVALID) return tcp_would_block() ? 1 : -1;
    if (tcp_set_nonblocking(accepted) != 0 || tcp_configure_socket(accepted) != 0) { tcp_close(accepted); return -1; }
    if (out_remote_address && tcp_address_from_native((struct sockaddr *)&remote, out_remote_address) != 0) {
        tcp_close(accepted); return -1;
    }
    *out_socket = tcp_public(accepted);
    return 0;
}

long flat_tcp_socket_read(FlatTcpDescriptor descriptor, void *buffer, size_t capacity) {
    int rc;
    if (!buffer || !capacity || capacity > INT_MAX) return FLAT_TCP_IO_ERROR;
#ifdef _WIN32
    rc = recv(tcp_native(descriptor), (char *)buffer, (int)capacity, 0);
    if (rc == SOCKET_ERROR) return tcp_would_block() ? FLAT_TCP_IO_WOULD_BLOCK : FLAT_TCP_IO_ERROR;
#else
    rc = (int)recv(tcp_native(descriptor), buffer, capacity, 0);
    if (rc < 0) return tcp_would_block() ? FLAT_TCP_IO_WOULD_BLOCK : FLAT_TCP_IO_ERROR;
#endif
    return (long)rc;
}
long flat_tcp_socket_write(FlatTcpDescriptor descriptor, const void *buffer, size_t length) {
    int rc;
    if ((!buffer && length) || length > INT_MAX) return FLAT_TCP_IO_ERROR;
    if (!length) return 0;
#ifdef _WIN32
    rc = send(tcp_native(descriptor), (const char *)buffer, (int)length, 0);
    if (rc == SOCKET_ERROR) return tcp_would_block() ? FLAT_TCP_IO_WOULD_BLOCK : FLAT_TCP_IO_ERROR;
#else
#ifdef MSG_NOSIGNAL
    rc = (int)send(tcp_native(descriptor), buffer, length, MSG_NOSIGNAL);
#else
    rc = (int)send(tcp_native(descriptor), buffer, length, 0);
#endif
    if (rc < 0) return tcp_would_block() ? FLAT_TCP_IO_WOULD_BLOCK : FLAT_TCP_IO_ERROR;
#endif
    return (long)rc;
}
int flat_tcp_socket_shutdown_write(FlatTcpDescriptor descriptor) {
#ifdef _WIN32
    return shutdown(tcp_native(descriptor), SD_SEND) == 0 ? 0 : -1;
#else
    return shutdown(tcp_native(descriptor), SHUT_WR) == 0 ? 0 : -1;
#endif
}
int flat_tcp_socket_get_error(FlatTcpDescriptor descriptor, int *out_error) {
    int error = 0;
#ifdef _WIN32
    int length = sizeof error;
    if (!out_error || getsockopt(tcp_native(descriptor), SOL_SOCKET, SO_ERROR,
                                 (char *)&error, &length) != 0) return -1;
#else
    socklen_t length = (socklen_t)sizeof error;
    if (!out_error || getsockopt(tcp_native(descriptor), SOL_SOCKET, SO_ERROR,
                                 &error, &length) != 0) return -1;
#endif
    *out_error = error;
    return 0;
}
static int tcp_get_address(FlatTcpDescriptor descriptor, FlatTcpAddress *out, int remote) {
    struct sockaddr_storage storage;
#ifdef _WIN32
    int length = (int)sizeof storage;
#else
    socklen_t length = (socklen_t)sizeof storage;
#endif
    int rc;
    if (!out) return -1;
    rc = remote ? getpeername(tcp_native(descriptor), (struct sockaddr *)&storage, &length)
                : getsockname(tcp_native(descriptor), (struct sockaddr *)&storage, &length);
    return rc == 0 ? tcp_address_from_native((struct sockaddr *)&storage, out) : -1;
}
int flat_tcp_socket_get_local_address(FlatTcpDescriptor descriptor, FlatTcpAddress *out) {
    return tcp_get_address(descriptor, out, 0);
}
int flat_tcp_socket_get_remote_address(FlatTcpDescriptor descriptor, FlatTcpAddress *out) {
    return tcp_get_address(descriptor, out, 1);
}
int flat_tcp_address_format(const FlatTcpAddress *address, char *output, size_t capacity) {
    const void *source;
    int family;
    if (!address || !output || !capacity) return -1;
    if (address->family == 4) { family = AF_INET; source = address->address; }
    else if (address->family == 6) { family = AF_INET6; source = address->address; }
    else return -1;
    #ifdef _WIN32
    return inet_ntop(family, source, output, capacity) ? 0 : -1;
#else
    return inet_ntop(family, source, output, (socklen_t)capacity) ? 0 : -1;
#endif
}
int flat_tcp_socket_close(FlatTcpDescriptor descriptor) {
    if (descriptor == FLAT_TCP_INVALID_DESCRIPTOR) return -1;
    return tcp_close(tcp_native(descriptor)) == 0 ? 0 : -1;
}

FlatTcpBuffer *flat_tcp_buffer_create(size_t capacity) {
    FlatTcpBuffer *buffer;
    if (!capacity) return NULL;
    buffer = (FlatTcpBuffer *)calloc(1, sizeof *buffer);
    if (!buffer) return NULL;
    buffer->impl.data = (unsigned char *)malloc(capacity);
    if (!buffer->impl.data) { free(buffer); return NULL; }
    buffer->impl.capacity = capacity;
    return buffer;
}
void flat_tcp_buffer_destroy(FlatTcpBuffer *buffer) {
    if (!buffer) return;
    free(buffer->impl.data);
    free(buffer);
}
size_t flat_tcp_buffer_size(const FlatTcpBuffer *buffer) { return buffer ? buffer->impl.length : 0; }
size_t flat_tcp_buffer_capacity(const FlatTcpBuffer *buffer) { return buffer ? buffer->impl.capacity : 0; }
int flat_tcp_buffer_append(FlatTcpBuffer *buffer, const void *data, size_t length) {
    FlatTcpBufferImpl *b;
    size_t tail, first;
    if (!buffer || (!data && length)) return -1;
    b = &buffer->impl;
    if (length > b->capacity - b->length) return 1;
    tail = (b->head + b->length) % b->capacity;
    first = length < b->capacity - tail ? length : b->capacity - tail;
    if (first) memcpy(b->data + tail, data, first);
    if (length > first) memcpy(b->data, (const unsigned char *)data + first, length - first);
    b->length += length;
    return 0;
}
static size_t tcp_buffer_copy(const FlatTcpBuffer *buffer, void *out, size_t capacity, int consume) {
    FlatTcpBufferImpl *b;
    size_t count, first;
    if (!buffer || (!out && capacity)) return 0;
    b = (FlatTcpBufferImpl *)&buffer->impl;
    count = capacity < b->length ? capacity : b->length;
    first = count < b->capacity - b->head ? count : b->capacity - b->head;
    if (first) memcpy(out, b->data + b->head, first);
    if (count > first) memcpy((unsigned char *)out + first, b->data, count - first);
    if (consume) { b->head = (b->head + count) % b->capacity; b->length -= count; }
    return count;
}
size_t flat_tcp_buffer_read(FlatTcpBuffer *buffer, void *out, size_t capacity) {
    return tcp_buffer_copy(buffer, out, capacity, 1);
}
size_t flat_tcp_buffer_peek(const FlatTcpBuffer *buffer, void *out, size_t capacity) {
    return tcp_buffer_copy(buffer, out, capacity, 0);
}
