#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>
#endif
#ifdef _WIN32
typedef SOCKET FlatTestSocket;
#else
typedef int FlatTestSocket;
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include "flat_tcp_transport.h"
#include "flat_number.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
static int wait_ready(FlatTcpDescriptor fd, int write_ready, long timeout_ms) {
    fd_set read_set, write_set, error_set;
    struct timeval tv;
    int rc;
    FD_ZERO(&read_set); FD_ZERO(&write_set); FD_ZERO(&error_set);
    if (write_ready) FD_SET((FlatTestSocket)fd, &write_set);
    else FD_SET((FlatTestSocket)fd, &read_set);
    FD_SET((FlatTestSocket)fd, &error_set);
    tv.tv_sec = (long)(timeout_ms / 1000); tv.tv_usec = (long)((timeout_ms % 1000) * 1000);
#ifdef _WIN32
    rc = select(0, &read_set, &write_set, &error_set, &tv);
#else
    rc = select((int)fd + 1, &read_set, &write_set, &error_set, &tv);
#endif
    return rc > 0 && !FD_ISSET((FlatTestSocket)fd, &error_set) ? 0 : -1;
}
static int wait_pending(FlatRuntime *rt, uint64_t sub, int wanted) {
    int i, n;
    for (i = 0; i < 300; ++i) {
        n = flat_runtime_event_pending(rt, sub);
        if (n >= wanted) return 0;
        pause_ms(5);
    }
    return -1;
}
static int write_all(FlatTcpDescriptor fd, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    while (length) {
        long n = flat_tcp_socket_write(fd, p, length);
        if (n == FLAT_TCP_IO_WOULD_BLOCK) { if (wait_ready(fd, 1, 2000) != 0) return -1; continue; }
        if (n <= 0) return -1;
        p += (size_t)n; length -= (size_t)n;
    }
    return 0;
}
static int read_exact(FlatTcpDescriptor fd, void *data, size_t length) {
    unsigned char *p = (unsigned char *)data;
    while (length) {
        long n = flat_tcp_socket_read(fd, p, length);
        if (n == FLAT_TCP_IO_WOULD_BLOCK) { if (wait_ready(fd, 0, 2000) != 0) return -1; continue; }
        if (n <= 0) return -1;
        p += (size_t)n; length -= (size_t)n;
    }
    return 0;
}
static int get_number(FlatCollectionPool *coll, const FlatValue *obj,
                      const char *key, uint64_t *out) {
    FlatValue v;
    if (!obj || obj->tag != VAL_OBJECT || flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 ||
        v.tag != VAL_NUMBER) return -1;
    *out = (uint64_t)flat_number_as_f64(&v); return 0;
}
int main(void) {
    FlatRuntime *rt = NULL;
    FlatTcpAddress address;
    FlatTcpDescriptor client = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor client2 = FLAT_TCP_INVALID_DESCRIPTOR;
    uint64_t listener = 0, listener_source = 0, sub = 0, peer = 0, peer_source = 0, peer2 = 0;
    uint16_t port = 0;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event, value;
    unsigned char buf[64];
    uint64_t local_port = 0, remote_port = 0;
    int rc = 1, connect_rc;
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!rt || !coll || !pool) goto done;
    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 16, &listener,
                                &listener_source, &port) != 0 || !port ||
        flat_runtime_event_subscribe(rt, listener_source, "socket", "connection", &sub) != 0)
        goto done;
    if (flat_tcp_address_parse("127.0.0.1", port, &address) != 0 ||
        flat_tcp_socket_create_for_address(&address, &client) != 0) goto done;
    connect_rc = flat_tcp_socket_connect(client, &address);
    if (connect_rc < 0 || (connect_rc == 1 && wait_ready(client, 1, 2000) != 0)) goto done;
    { int socket_error = 0; if (flat_tcp_socket_get_error(client, &socket_error) != 0 || socket_error) goto done; }
    if (wait_pending(rt, sub, 1) != 0 ||
        flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) != 1 ||
        get_number(coll, &event, "socketId", &peer) != 0 ||
        get_number(coll, &event, "sourceId", &peer_source) != 0 ||
        get_number(coll, &event, "localPort", &local_port) != 0 ||
        get_number(coll, &event, "remotePort", &remote_port) != 0 ||
        flat_obj_get(coll, event.u.coll_id, "transport", &value) != 0 ||
        !flat_value_str_equal_cstr(&value, pool, "tcp", 3) ||
        !peer || !peer_source || local_port != port || !remote_port)
        goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    {
        uint64_t recv_sub = 0;
        unsigned char payload[] = {'A', 0, 'B', 0xff};
        if (flat_runtime_event_subscribe(rt, peer_source, "socket", "receive", &recv_sub) != 0 ||
            write_all(client, payload, sizeof payload) != 0 ||
            wait_pending(rt, recv_sub, 1) != 0 ||
            flat_runtime_event_next(rt, recv_sub, coll, pool, NULL, &event) != 1 ||
            event.tag != VAL_OBJECT || flat_obj_get(coll, event.u.coll_id, "data", &value) != 0 ||
            value.tag != VAL_STR_REF) goto done;
        {
            FlatValue eof_value;
            if (flat_obj_get(coll, event.u.coll_id, "eof", &eof_value) != 0 ||
                eof_value.tag != VAL_BOOL || eof_value.u.boolean) goto done;
        }
        {
            size_t len = 0; const uint8_t *bytes = flat_pool_read(pool, value.u.ref_id, &len);
            if (!bytes || len != sizeof payload || memcmp(bytes, payload, len) != 0) goto done;
        }
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        /* Fill the WAIT-policy subscriber queue, then prove TCP pauses reads
         * and resumes the retained stream chunk when one slot is consumed. */
        {
            FlatValue filler;
            unsigned i;
            unsigned char held[] = {'W', 0, 'T', 0xff};
            memset(&filler, 0, sizeof filler);
            if (flat_value_set_str_inline(&filler, "filler", 6) != 0) goto done;
            for (i = 0; i < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i) {
                int pr = flat_runtime_event_publish(rt, peer_source, "socket", "receive", &filler, coll, pool, NULL);
                if (pr != 1) { fprintf(stderr, "fill failed i=%u rc=%d\n", i, pr); goto done; }
            }
            if (write_all(client, held, sizeof held) != 0) { fprintf(stderr, "held write failed\n"); goto done; }
            pause_ms(100);
            for (i = 0; i <= FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i) {
                if (flat_runtime_event_next(rt, recv_sub, coll, pool, NULL, &event) != 1)
                    goto done;
                if (i == FLAT_RUNTIME_EVENT_QUEUE_MAX) {
                    FlatValue data_value;
                    size_t len = 0;
                    const uint8_t *bytes;
                    if (event.tag != VAL_OBJECT ||
                        flat_obj_get(coll, event.u.coll_id, "data", &data_value) != 0 ||
                        data_value.tag != VAL_STR_REF) goto done;
                    bytes = flat_pool_read(pool, data_value.u.ref_id, &len);
                    if (!bytes || len != sizeof held || memcmp(bytes, held, len) != 0)
                        goto done;
                }
                flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
            }
        }
        {
            size_t too_large_len = 1024u * 1024u + 1u;
            unsigned char *too_large = (unsigned char *)malloc(too_large_len);
            if (!too_large) goto done;
            memset(too_large, 'x', too_large_len);
            if (flat_runtime_tcp_send(rt, peer, too_large, too_large_len) != 1) {
                free(too_large); goto done;
            }
            free(too_large);
        }
        if (flat_runtime_tcp_send(rt, peer, "ack", 3) != 0 ||
            read_exact(client, buf, 3) != 0 || memcmp(buf, "ack", 3) != 0) goto done;
        if (flat_tcp_socket_shutdown_write(client) != 0 || wait_pending(rt, recv_sub, 1) != 0) goto done;
        if (flat_runtime_event_next(rt, recv_sub, coll, pool, NULL, &event) != 1 ||
            flat_obj_get(coll, event.u.coll_id, "eof", &value) != 0 ||
            value.tag != VAL_BOOL || !value.u.boolean) goto done;
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        if (flat_runtime_tcp_send(rt, peer, "bye", 3) != 0 ||
            flat_runtime_tcp_shutdown_write(rt, peer) != 0 ||
            flat_runtime_tcp_send(rt, peer, "late", 4) != -1 ||
            read_exact(client, buf, 3) != 0 || memcmp(buf, "bye", 3) != 0 ||
            wait_ready(client, 0, 2000) != 0 ||
            flat_tcp_socket_read(client, buf, sizeof buf) != FLAT_TCP_IO_EOF) goto done;
        if (flat_runtime_event_unsubscribe(rt, recv_sub) != 0) goto done;
    }
    if (flat_runtime_tcp_close(rt, peer) != 0) goto done;
    /* Keep a second accepted peer open so runtime teardown must close it. */
    if (flat_tcp_socket_create_for_address(&address, &client2) != 0) goto done;
    connect_rc = flat_tcp_socket_connect(client2, &address);
    if (connect_rc < 0 || (connect_rc == 1 && wait_ready(client2, 1, 2000) != 0)) goto done;
    { int socket_error = 0; if (flat_tcp_socket_get_error(client2, &socket_error) != 0 || socket_error) goto done; }
    if (wait_pending(rt, sub, 1) != 0 ||
        flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) != 1 ||
        get_number(coll, &event, "socketId", &peer2) != 0 || !peer2) goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    if (flat_runtime_tcp_stop(rt, listener) != 0 ||
        flat_runtime_event_unsubscribe(rt, sub) != 0) goto done;
    sub = 0;
    if (flat_runtime_destroy(rt) != 0) goto done;
    rt = NULL;
    if (wait_ready(client2, 0, 2000) != 0 ||
        flat_tcp_socket_read(client2, buf, sizeof buf) != FLAT_TCP_IO_EOF) goto done;
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (client != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client);
    if (client2 != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client2);
    if (rt) {
        if (peer) (void)flat_runtime_tcp_close(rt, peer);
        if (peer2) (void)flat_runtime_tcp_close(rt, peer2);
        if (listener) (void)flat_runtime_tcp_stop(rt, listener);
        if (sub) (void)flat_runtime_event_unsubscribe(rt, sub);
        (void)flat_runtime_destroy(rt);
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc == 0) { puts("runtime-tcp-event-bridge-ok"); return 0; }
    fprintf(stderr, "runtime TCP event bridge test failed\n"); return 1;
}
