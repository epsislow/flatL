#include "flat_tcp_transport.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#define TEST_SLEEP() Sleep(1)
#else
#include <sys/select.h>
#include <time.h>
#define TEST_SLEEP() do { struct timespec ts = {0, 1000000L}; nanosleep(&ts, NULL); } while (0)
#endif

static int wait_connect(FlatTcpDescriptor socket) {
    int i, error = 0;
    for (i = 0; i < 1000; ++i) {
#ifdef _WIN32
        fd_set writes, errors;
        struct timeval tv = {0, 1000};
        FD_ZERO(&writes); FD_ZERO(&errors);
        FD_SET((SOCKET)(uintptr_t)socket, &writes);
        FD_SET((SOCKET)(uintptr_t)socket, &errors);
        if (select(0, NULL, &writes, &errors, &tv) > 0) break;
#else
        fd_set writes, errors;
        struct timeval tv = {0, 1000};
        FD_ZERO(&writes); FD_ZERO(&errors);
        FD_SET((int)socket, &writes); FD_SET((int)socket, &errors);
        if (select((int)socket + 1, NULL, &writes, &errors, &tv) > 0) break;
#endif
    }
    if (i == 1000 || flat_tcp_socket_get_error(socket, &error) != 0 || error != 0) return -1;
    return 0;
}
static int wait_accept(FlatTcpDescriptor listener, FlatTcpDescriptor *accepted) {
    int i, rc;
    for (i = 0; i < 1000; ++i) {
        rc = flat_tcp_socket_accept(listener, accepted, NULL);
        if (rc == 0) return 0;
        if (rc < 0) return -1;
        TEST_SLEEP();
    }
    return -1;
}
static int wait_read_exact(FlatTcpDescriptor socket, void *out, size_t length) {
    size_t total = 0;
    int i = 0;
    while (total < length && i < 1000) {
        long got = flat_tcp_socket_read(socket, (unsigned char *)out + total, length - total);
        if (got == FLAT_TCP_IO_WOULD_BLOCK) { TEST_SLEEP(); i++; continue; }
        if (got <= 0) return -1;
        total += (size_t)got;
    }
    return total == length ? 0 : -1;
}
static int wait_read_eof(FlatTcpDescriptor socket) {
    int i = 0;
    for (i = 0; i < 1000; ++i) {
        unsigned char byte;
        long got = flat_tcp_socket_read(socket, &byte, 1);
        if (got == FLAT_TCP_IO_EOF) return 0;
        if (got != FLAT_TCP_IO_WOULD_BLOCK) return -1;
        TEST_SLEEP();
    }
    return -1;
}
static int write_all(FlatTcpDescriptor socket, const void *data, size_t length) {
    size_t total = 0;
    int i = 0;
    while (total < length && i < 1000) {
        long sent = flat_tcp_socket_write(socket, (const unsigned char *)data + total, length - total);
        if (sent == FLAT_TCP_IO_WOULD_BLOCK) { TEST_SLEEP(); i++; continue; }
        if (sent <= 0) return -1;
        total += (size_t)sent;
    }
    return total == length ? 0 : -1;
}

int main(void) {
    FlatTcpAddress loopback, bound, local, remote, ipv6;
    FlatTcpDescriptor listener = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor client = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor server = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpBuffer *queue = NULL;
    unsigned char received[16];
    const unsigned char message[] = {'A', 0, 'B', 'C'};
    const unsigned char reply[] = {'O', 'K'};
    char buffer[8];
    int rc = 1;

    if (flat_tcp_platform_init() != 0) return 2;
    if (flat_tcp_address_parse("127.0.0.1", 0, &loopback) != 0 ||
        flat_tcp_address_parse("::1", 0, &ipv6) != 0 || ipv6.family != 6 ||
        flat_tcp_address_parse("localhost", 0, &ipv6) == 0) goto done;
    if (flat_tcp_socket_listen(&loopback, 16, &listener, &bound) != 0 || !bound.port) goto done;
    if (flat_tcp_socket_accept(listener, &server, NULL) != 1) goto done;
    if (flat_tcp_socket_get_local_address(listener, &local) != 0 || local.port != bound.port) goto done;
    loopback.port = bound.port;
    if (flat_tcp_socket_create_for_address(&loopback, &client) != 0) goto done;
    {
        int connect_rc = flat_tcp_socket_connect(client, &loopback);
        if (connect_rc < 0 || (connect_rc == 1 && wait_connect(client) != 0)) goto done;
    }
    if (wait_accept(listener, &server) != 0 ||
        flat_tcp_socket_get_remote_address(server, &remote) != 0 || remote.port == 0 ||
        flat_tcp_socket_get_local_address(client, &local) != 0 || local.port == 0 ||
        flat_tcp_socket_get_remote_address(client, &remote) != 0 || remote.port != bound.port) goto done;
    if (write_all(client, message, sizeof message) != 0 ||
        wait_read_exact(server, received, sizeof message) != 0 ||
        memcmp(received, message, sizeof message) != 0) goto done;

    /* A write-half shutdown sends FIN after the already accepted bytes while
     * preserving the opposite direction for a response. */
    if (flat_tcp_socket_shutdown_write(client) != 0) goto done;
    if (wait_read_eof(server) != 0) goto done;
    if (write_all(server, reply, sizeof reply) != 0 ||
        wait_read_exact(client, received, sizeof reply) != 0 ||
        memcmp(received, reply, sizeof reply) != 0) goto done;

    queue = flat_tcp_buffer_create(5);
    if (!queue || flat_tcp_buffer_append(queue, "abcd", 4) != 0 ||
        flat_tcp_buffer_append(queue, "xy", 2) != 1) goto done;
    if (flat_tcp_buffer_read(queue, buffer, 3) != 3 || memcmp(buffer, "abc", 3) != 0) goto done;
    if (flat_tcp_buffer_append(queue, "XYZ", 3) != 0) goto done;
    if (flat_tcp_buffer_peek(queue, buffer, sizeof buffer) != 4 || memcmp(buffer, "dXYZ", 4) != 0) goto done;
    if (flat_tcp_buffer_read(queue, buffer, sizeof buffer) != 4 || memcmp(buffer, "dXYZ", 4) != 0 ||
        flat_tcp_buffer_size(queue) != 0) goto done;

    rc = 0;
done:
    if (queue) flat_tcp_buffer_destroy(queue);
    if (server != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(server);
    if (client != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client);
    if (listener != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(listener);
    if (flat_tcp_platform_cleanup() != 0) rc = 1;
    if (rc == 0) puts("tcp-transport-ok");
    else fprintf(stderr, "tcp-transport-failed\n");
    return rc;
}
