#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include "flat_ws_server_registry.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static void pause_ms(long ms) {
    struct timespec delay = {ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {}
}
static int send_all(int fd, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    while (length) {
        ssize_t n = send(fd, p, length, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += (size_t)n;
        length -= (size_t)n;
    }
    return 0;
}
static int connect_upgrade(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0), i;
    struct sockaddr_in a;
    struct timeval tv = {3, 0};
    const char req[] = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\n"
        "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    char response[1024]; size_t used = 0;
    if (fd < 0) return -1;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    memset(&a, 0, sizeof a); a.sin_family = AF_INET;
    a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 200; ++i) {
        if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        pause_ms(5);
    }
    if (i == 200 || send_all(fd, req, sizeof req - 1) != 0) { close(fd); return -1; }
    while (used + 1 < sizeof response) {
        ssize_t n = recv(fd, response + used, sizeof response - used - 1, 0);
        if (n <= 0) { close(fd); return -1; }
        used += (size_t)n; response[used] = '\0';
        if (strstr(response, "101 Switching Protocols")) return fd;
    }
    close(fd); return -1;
}
static int wait_peers(FlatRuntime *r, uint64_t listener, uint64_t **ids) {
    int tries;
    for (tries = 0; tries < 500; ++tries) {
        size_t count = 0; free(*ids); *ids = NULL;
        if (flat_runtime_ws_server_listener_peers(r, listener, ids, &count) == 0 &&
            count == 2 &&
            flat_runtime_ws_server_peer_state(r, (*ids)[0]) == 2 &&
            flat_runtime_ws_server_peer_state(r, (*ids)[1]) == 2) return 0;
        pause_ms(10);
    }
    return -1;
}
static int expect_eof(int fd) {
    unsigned char b;
    ssize_t n;
    for (;;) {
        do {
            n = recv(fd, &b, 1, 0);
        } while (n < 0 && errno == EINTR);
        if (n == 0) {
            return 0;
        }
        if (n < 0) {
            return -1;
        }
        /* Discard any flushed outbound frames before the server FIN. */
    }
}
int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, *peers = NULL;
    uint16_t port = 0;
    int clients[2] = {-1, -1}, rc = 1;
    char error[256] = {0};
    const char payload[] = "fault-recovery";
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, error, sizeof error) != 0 || !port) goto done;
    clients[0] = connect_upgrade(port); clients[1] = connect_upgrade(port);
    if (clients[0] < 0 || clients[1] < 0 || wait_peers(runtime, listener, &peers) != 0)
        goto done;

    /* Fail after the aggregate reservation, then prove the reservation was
     * rolled back and that the same peer remains usable. */
    flat_ws_server_registry_test_fail_next_alloc(1);
    if (flat_runtime_ws_server_send_queued(runtime, peers[0], FLAT_WS_SERVER_TEXT,
            payload, sizeof payload - 1, error, sizeof error) != -1) {
        fprintf(stderr, "encoded-frame allocation fault was not observed\n"); goto done;
    }
    memset(error, 0, sizeof error);
    if (flat_runtime_ws_server_send_queued(runtime, peers[0], FLAT_WS_SERVER_TEXT,
            payload, sizeof payload - 1, error, sizeof error) != 0) {
        fprintf(stderr, "peer 0 did not recover after encoded-frame failure: %s\n", error);
        goto done;
    }

    /* Exercise the second allocation boundary independently. */
    flat_ws_server_registry_test_fail_next_alloc(2);
    if (flat_runtime_ws_server_send_queued(runtime, peers[1], FLAT_WS_SERVER_TEXT,
            payload, sizeof payload - 1, error, sizeof error) != -1) {
        fprintf(stderr, "queue-node allocation fault was not observed\n"); goto done;
    }
    memset(error, 0, sizeof error);
    if (flat_runtime_ws_server_send_queued(runtime, peers[1], FLAT_WS_SERVER_TEXT,
            payload, sizeof payload - 1, error, sizeof error) != 0) {
        fprintf(stderr, "peer 1 did not recover after queue-node failure: %s\n", error);
        goto done;
    }

    if (flat_runtime_ws_server_peer_state(runtime, peers[0]) != 2 ||
        flat_runtime_ws_server_peer_state(runtime, peers[1]) != 2) {
        fprintf(stderr, "allocation failure changed peer lifecycle state\n"); goto done;
    }
    if (flat_runtime_destroy(runtime) != 0) {
        runtime = NULL; fprintf(stderr, "runtime destroy failed\n"); goto done;
    }
    runtime = NULL;
    if (expect_eof(clients[0]) != 0 || expect_eof(clients[1]) != 0) {
        fprintf(stderr, "runtime destroy did not close both peers\n"); goto done;
    }
    rc = 0;
done:
    if (runtime) (void)flat_runtime_destroy(runtime);
    if (clients[0] >= 0) close(clients[0]);
    if (clients[1] >= 0) close(clients[1]);
    free(peers);
    if (!rc) puts("websocket-server-allocation-fault-recovery-ok");
    return rc;
}
