#include "flat_udp_transport.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/uio.h>
#endif
#include <limits.h>
#include <string.h>

static int udp_would_block(void) {
#ifdef _WIN32
    int error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEALREADY;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EALREADY;
#endif
}
static int udp_native_address(const FlatTcpAddress *address,
                              struct sockaddr_storage *storage,
                              int *out_length) {
    if (!address || !storage || !out_length) return -1;
    memset(storage, 0, sizeof *storage);
    if (address->family == 4) {
        struct sockaddr_in *v4 = (struct sockaddr_in *)storage;
        v4->sin_family = AF_INET;
        v4->sin_port = htons(address->port);
        memcpy(&v4->sin_addr, address->address, 4);
        *out_length = (int)sizeof *v4;
        return 0;
    }
    if (address->family == 6) {
        struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)storage;
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(address->port);
        memcpy(&v6->sin6_addr, address->address, 16);
        *out_length = (int)sizeof *v6;
        return 0;
    }
    return -1;
}
static int udp_flat_address(const struct sockaddr *native, FlatTcpAddress *out) {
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
static int udp_set_nonblocking(
#ifdef _WIN32
    SOCKET socket
#else
    int socket
#endif
) {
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
#ifdef _WIN32
typedef SOCKET UdpSocket;
#define UDP_INVALID INVALID_SOCKET
#define udp_close closesocket
#else
typedef int UdpSocket;
#define UDP_INVALID (-1)
#define udp_close close
#endif
static UdpSocket udp_native_socket(FlatUdpDescriptor descriptor) {
#ifdef _WIN32
    return (SOCKET)(uintptr_t)descriptor;
#else
    return (int)descriptor;
#endif
}
static FlatUdpDescriptor udp_public_socket(UdpSocket socket_handle) {
#ifdef _WIN32
    return (FlatUdpDescriptor)(uintptr_t)socket_handle;
#else
    return (FlatUdpDescriptor)socket_handle;
#endif
}

int flat_udp_platform_init(void) { return flat_tcp_platform_init(); }
int flat_udp_platform_cleanup(void) { return flat_tcp_platform_cleanup(); }

int flat_udp_socket_bind(const FlatTcpAddress *address,
                         FlatUdpDescriptor *out_socket,
                         FlatTcpAddress *out_bound_address) {
    struct sockaddr_storage native, bound;
    int native_length;
#ifdef _WIN32
    int bound_length = (int)sizeof bound;
#else
    socklen_t bound_length = (socklen_t)sizeof bound;
#endif
    UdpSocket socket_handle;
    int family;
    if (!out_socket) return -1;
    *out_socket = FLAT_UDP_INVALID_DESCRIPTOR;
    if (udp_native_address(address, &native, &native_length) != 0) return -1;
    family = ((struct sockaddr *)&native)->sa_family;
    socket_handle = socket(family, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_handle == UDP_INVALID) return -1;
    if (udp_set_nonblocking(socket_handle) != 0 ||
        bind(socket_handle, (struct sockaddr *)&native, native_length) != 0) goto fail;
    if (out_bound_address &&
        (getsockname(socket_handle, (struct sockaddr *)&bound, &bound_length) != 0 ||
         udp_flat_address((struct sockaddr *)&bound, out_bound_address) != 0)) goto fail;
    *out_socket = udp_public_socket(socket_handle);
    return 0;
fail:
    udp_close(socket_handle);
    return -1;
}

long flat_udp_socket_send_to(FlatUdpDescriptor descriptor,
                             const FlatTcpAddress *destination,
                             const void *data, size_t length) {
    struct sockaddr_storage native;
    int native_length;
    int sent;
    UdpSocket socket = udp_native_socket(descriptor);
    if (socket == UDP_INVALID || (!data && length) || length > INT_MAX ||
        udp_native_address(destination, &native, &native_length) != 0) return FLAT_UDP_IO_ERROR;
#ifdef _WIN32
    sent = sendto(socket, (const char *)data, (int)length, 0,
                  (struct sockaddr *)&native, native_length);
    if (sent == SOCKET_ERROR) return udp_would_block() ? FLAT_UDP_IO_WOULD_BLOCK : FLAT_UDP_IO_ERROR;
#else
    sent = (int)sendto(socket, data, length, 0, (struct sockaddr *)&native,
                       (socklen_t)native_length);
    if (sent < 0) return udp_would_block() ? FLAT_UDP_IO_WOULD_BLOCK : FLAT_UDP_IO_ERROR;
#endif
    return (size_t)sent == length ? (long)sent : FLAT_UDP_IO_ERROR;
}

long flat_udp_socket_receive_from(FlatUdpDescriptor descriptor,
                                  void *buffer, size_t capacity,
                                  FlatTcpAddress *out_remote_address) {
    struct sockaddr_storage remote;
#ifdef _WIN32
    int remote_length = (int)sizeof remote;
    int received;
#else
    struct iovec iov;
    struct msghdr message;
    ssize_t received;
#endif
    UdpSocket socket = udp_native_socket(descriptor);
    if (socket == UDP_INVALID || (!buffer && capacity) || !capacity || capacity > INT_MAX)
        return FLAT_UDP_IO_ERROR;
#ifdef _WIN32
    received = recvfrom(socket, (char *)buffer, (int)capacity, 0,
                        (struct sockaddr *)&remote, &remote_length);
    if (received == SOCKET_ERROR) {
        int error = WSAGetLastError();
        if (error == WSAEMSGSIZE) return FLAT_UDP_IO_TRUNCATED;
        return udp_would_block() ? FLAT_UDP_IO_WOULD_BLOCK : FLAT_UDP_IO_ERROR;
    }
#else
    memset(&message, 0, sizeof message);
    iov.iov_base = buffer;
    iov.iov_len = capacity;
    message.msg_name = &remote;
    message.msg_namelen = sizeof remote;
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    /* Linux normally reports truncation in msg_flags, but passing MSG_TRUNC
     * also makes recvmsg return the original datagram length.  That gives us
     * a second, unambiguous signal when the payload exceeded the supplied
     * iovec (and avoids relying solely on platform-specific msg_flags details).
     */
#ifdef __linux__
    received = recvmsg(socket, &message, MSG_TRUNC);
#else
    received = recvmsg(socket, &message, 0);
#endif
    if (received < 0) return udp_would_block() ? FLAT_UDP_IO_WOULD_BLOCK : FLAT_UDP_IO_ERROR;
    if ((message.msg_flags & MSG_TRUNC) || (size_t)received > capacity)
        return FLAT_UDP_IO_TRUNCATED;
#endif
    if (out_remote_address && udp_flat_address((struct sockaddr *)&remote, out_remote_address) != 0)
        return FLAT_UDP_IO_ERROR;
    return (long)received;
}

int flat_udp_socket_get_local_address(FlatUdpDescriptor descriptor,
                                      FlatTcpAddress *out_address) {
    struct sockaddr_storage native;
#ifdef _WIN32
    int length = (int)sizeof native;
#else
    socklen_t length = (socklen_t)sizeof native;
#endif
    UdpSocket socket = udp_native_socket(descriptor);
    if (socket == UDP_INVALID || !out_address ||
        getsockname(socket, (struct sockaddr *)&native, &length) != 0) return -1;
    return udp_flat_address((struct sockaddr *)&native, out_address);
}
int flat_udp_socket_close(FlatUdpDescriptor descriptor) {
    if (descriptor == FLAT_UDP_INVALID_DESCRIPTOR) return -1;
    return udp_close(udp_native_socket(descriptor)) == 0 ? 0 : -1;
}
