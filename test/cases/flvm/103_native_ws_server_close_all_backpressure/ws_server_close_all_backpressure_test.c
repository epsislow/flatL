#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include "flat_ws_server_transport.h"
#include "flat_task.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 39138
#define FRAME_BYTES 1u
#define MAX_QUEUED_FRAMES 512u

/* Test-only runtime hooks; they are present only in FLAT_RUNTIME_TESTING builds. */
extern void flat_runtime_test_ws_server_pause_peer_writes(FlatRuntime *, uint64_t);
extern void flat_runtime_test_ws_server_resume_peer_writes(FlatRuntime *, uint64_t);

static void pause_ms(long ms) {
    struct timespec delay;
    delay.tv_sec = ms / 1000;
    delay.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {}
}
static int send_all(int fd, const void *buffer, size_t length) {
    const unsigned char *p = (const unsigned char *)buffer;
    while (length) {
        ssize_t n = send(fd, p, length, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += (size_t)n;
        length -= (size_t)n;
    }
    return 0;
}
static int recv_all(int fd, void *buffer, size_t length) {
    unsigned char *p = (unsigned char *)buffer;
    while (length) {
        ssize_t n = recv(fd, p, length, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += (size_t)n;
        length -= (size_t)n;
    }
    return 0;
}
static int connect_and_upgrade(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address;
    struct timeval timeout = {8, 0};
    int receive_buffer = 4096;
    const char request[] =
        "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\n"
        "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    char response[1024];
    size_t used = 0;
    int i;
    if (fd < 0) return -1;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof receive_buffer);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(TEST_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 200; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        pause_ms(10);
    }
    if (i == 200 || send_all(fd, request, sizeof request - 1) != 0) { close(fd); return -1; }
    while (used + 1 < sizeof response) {
        ssize_t n = recv(fd, response + used, sizeof response - used - 1, 0);
        if (n <= 0) { close(fd); return -1; }
        used += (size_t)n;
        response[used] = '\0';
        if (strstr(response, "101 Switching Protocols")) return fd;
    }
    close(fd);
    return -1;
}
static int read_server_frame(int fd, unsigned *opcode, size_t *payload_length) {
    unsigned char header[2], ext[8];
    uint64_t length;
    size_t ext_length = 0;
    unsigned char *discard = NULL;
    if (recv_all(fd, header, 2) != 0 || (header[1] & 0x80u)) return -1;
    *opcode = header[0] & 0x0fu;
    length = header[1] & 0x7fu;
    if (length == 126) {
        ext_length = 2;
        if (recv_all(fd, ext, ext_length) != 0) return -1;
        length = ((uint64_t)ext[0] << 8) | ext[1];
    } else if (length == 127) {
        int i;
        ext_length = 8;
        if (recv_all(fd, ext, ext_length) != 0) return -1;
        length = 0;
        for (i = 0; i < 8; ++i) length = (length << 8) | ext[i];
    }
    if (length > 1024u * 1024u) return -1;
    discard = length ? (unsigned char *)malloc((size_t)length) : NULL;
    if (length && (!discard || recv_all(fd, discard, (size_t)length) != 0)) {
        free(discard);
        return -1;
    }
    free(discard);
    *payload_length = (size_t)length;
    return 0;
}
static int expect_close_once(int fd) {
    unsigned opcode = 0;
    size_t length = 0;
    if (read_server_frame(fd, &opcode, &length) != 0) return -1;
    return opcode == 8u && length == 0 ? 0 : -1;
}
static int no_second_frame(int fd) {
    struct pollfd pfd;
    unsigned char byte;
    int rc;
    ssize_t n;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    rc = poll(&pfd, 1, 150);
    if (rc == 0 || (rc < 0 && errno == EINTR)) return 0;
    if (rc < 0) return -1;
    n = recv(fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
    if (n == 0 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))) return 0;
    return n > 0 ? -1 : (errno == EINTR ? 0 : -1);
}
int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    uint64_t *peer_ids = NULL;
    size_t peer_count = 0;
    int clients[2] = {-1, -1};
    unsigned char *payload = NULL;
    unsigned queued = 0;
    int rc = 0, send_rc = 0, close_rc = -1, i;
    uint64_t quanta = 0;
    char error[256];
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, 128, 0, &quanta) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) { rc = 3; goto done; }

    clients[0] = connect_and_upgrade();
    clients[1] = connect_and_upgrade();
    if (clients[0] < 0 || clients[1] < 0) { rc = 4; goto done; }

    for (i = 0; i < 500; ++i) {
        free(peer_ids); peer_ids = NULL; peer_count = 0;
        if (flat_runtime_ws_server_listener_peers(runtime, 1, &peer_ids, &peer_count) == 0 &&
            peer_count == 2 &&
            flat_runtime_ws_server_peer_state(runtime, peer_ids[0]) == 2 &&
            flat_runtime_ws_server_peer_state(runtime, peer_ids[1]) == 2) break;
        pause_ms(10);
    }
    if (i == 500) { rc = 5; goto done; }
    /* Registry snapshots are newest-first. Pause writes for the older peer
     * (peer_ids[1]) so close-all queues CLOSE for peer_ids[0] before it hits
     * deterministic per-peer backpressure on peer_ids[1]. */
    flat_runtime_test_ws_server_pause_peer_writes(runtime, peer_ids[1]);
    payload = (unsigned char *)malloc(FRAME_BYTES);
    if (!payload) { rc = 6; goto done; }
    memset(payload, 'q', FRAME_BYTES);
    for (queued = 0; queued < MAX_QUEUED_FRAMES; ++queued) {
        send_rc = flat_runtime_ws_server_send_queued(runtime, peer_ids[1],
            FLAT_WS_SERVER_TEXT, payload, FRAME_BYTES, error, sizeof error);
        if (send_rc == 1) break;
        if (send_rc != 0) { rc = 7; goto done; }
    }
    if (send_rc != 1 || queued < 2) {
        fprintf(stderr, "expected deterministic peer queue backpressure, queued=%u rc=%d (%s)\n",
                queued, send_rc, error);
        rc = 8; goto done;
    }

    close_rc = flat_runtime_ws_server_close_all(runtime, 1);
    if (close_rc != 1 || flat_runtime_ws_server_listener_state(runtime, 1) != 3) {
        fprintf(stderr, "expected partial close-all backpressure, result=%d listener=%d\n",
                close_rc, flat_runtime_ws_server_listener_state(runtime, 1));
        rc = 9; goto done;
    }
    /* The unblocked peer is first in the snapshot and must receive one CLOSE
     * even though the other peer could not queue its CLOSE yet. */
    if (expect_close_once(clients[1]) != 0) { rc = 10; goto done; }

    /* Resume writes and drain every TEXT frame already accepted for the blocked peer. */
    flat_runtime_test_ws_server_resume_peer_writes(runtime, peer_ids[1]);
    for (i = 0; i < (int)queued; ++i) {
        unsigned opcode = 0;
        size_t length = 0;
        if (read_server_frame(clients[0], &opcode, &length) != 0 ||
            opcode != 1u || length != FRAME_BYTES) {
            fprintf(stderr, "invalid queued frame %d/%u opcode=%u length=%lu\n",
                    i + 1, queued, opcode, (unsigned long)length);
            rc = 11; goto done;
        }
    }

    for (i = 0; i < 500; ++i) {
        close_rc = flat_runtime_ws_server_close_all(runtime, 1);
        if (close_rc == 0) break;
        if (close_rc < 0) { rc = 12; goto done; }
        pause_ms(10);
    }
    if (i == 500 || expect_close_once(clients[0]) != 0) {
        fprintf(stderr, "close-all did not recover after queue drain, result=%d\n", close_rc);
        rc = 13; goto done;
    }
    if (no_second_frame(clients[1]) != 0 || no_second_frame(clients[0]) != 0) {
        fprintf(stderr, "a repeated close-all emitted an unexpected extra frame\n");
        rc = 14; goto done;
    }
    if (flat_runtime_ws_server_close_all(runtime, 1) != 0) { rc = 15; goto done; }
    for (i = 0; i < 500; ++i) {
        if (flat_runtime_ws_server_peer_state(runtime, peer_ids[0]) == 4 &&
            flat_runtime_ws_server_peer_state(runtime, peer_ids[1]) == 4) break;
        pause_ms(10);
    }
    if (i == 500) { rc = 16; goto done; }

    close(clients[0]); clients[0] = -1;
    close(clients[1]); clients[1] = -1;
    if (flat_runtime_task_destroy(runtime, root) != 0) { rc = 17; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 18; goto done; }
    runtime = NULL;
    puts("websocket-server-flatl-close-all-backpressure-ok");
done:
    if (clients[0] >= 0) close(clients[0]);
    if (clients[1] >= 0) close(clients[1]);
    free(payload);
    free(peer_ids);
    if (runtime) {
        (void)flat_runtime_ws_server_close_listener(runtime, 1);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "WebSocket close-all backpressure test failed: %d\n", rc);
    return rc;
}
