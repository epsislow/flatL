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

#define TEST_PORT 39139
#define PEER_COUNT 6u
#define FULL_PEER_COUNT 4u
#define FRAMES_PER_PEER 4u
#define FRAME_PAYLOAD_BYTES (1024u * 1024u - 10u)
#define FRAME_WIRE_BYTES (1024u * 1024u)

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
    struct timeval timeout = {12, 0};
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
    for (i = 0; i < 300; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        pause_ms(10);
    }
    if (i == 300 || send_all(fd, request, sizeof request - 1) != 0) { close(fd); return -1; }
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

/* Returns 0 for a complete frame and -1 for EOF, timeout, or malformed input. */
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
    if (length > FRAME_PAYLOAD_BYTES) return -1;
    discard = length ? (unsigned char *)malloc((size_t)length) : NULL;
    if (length && (!discard || recv_all(fd, discard, (size_t)length) != 0)) {
        free(discard);
        return -1;
    }
    free(discard);
    *payload_length = (size_t)length;
    return 0;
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
    size_t peer_count = 0, i;
    int clients[PEER_COUNT];
    unsigned char *payload = NULL;
    char error[256];
    uint64_t quanta = 0;
    int rc = 0, send_rc = -1, close_all_rc = -1;
    unsigned close_frames = 0, eof_clients = 0;
    memset(&bc, 0, sizeof bc);
    for (i = 0; i < PEER_COUNT; ++i) clients[i] = -1;
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, 128, 0, &quanta) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) { rc = 3; goto done; }

    for (i = 0; i < PEER_COUNT; ++i) {
        clients[i] = connect_and_upgrade();
        if (clients[i] < 0) { rc = 4; goto done; }
    }
    for (i = 0; i < 600; ++i) {
        free(peer_ids); peer_ids = NULL; peer_count = 0;
        if (flat_runtime_ws_server_listener_peers(runtime, 1, &peer_ids, &peer_count) == 0 &&
            peer_count == PEER_COUNT) {
            size_t ready = 0, j;
            for (j = 0; j < peer_count; ++j)
                if (flat_runtime_ws_server_peer_state(runtime, peer_ids[j]) == 2) ready++;
            if (ready == PEER_COUNT) break;
        }
        pause_ms(10);
    }
    if (i == 600) { rc = 5; goto done; }

    /* Freeze every peer's WRITE readiness. Four 4 MiB per-peer queues then
     * occupy the exact 16 MiB runtime aggregate budget deterministically. */
    for (i = 0; i < PEER_COUNT; ++i)
        flat_runtime_test_ws_server_pause_peer_writes(runtime, peer_ids[i]);
    payload = (unsigned char *)malloc(FRAME_PAYLOAD_BYTES);
    if (!payload) { rc = 6; goto done; }
    memset(payload, 'g', FRAME_PAYLOAD_BYTES);
    for (i = 0; i < FULL_PEER_COUNT; ++i) {
        unsigned frame;
        for (frame = 0; frame < FRAMES_PER_PEER; ++frame) {
            send_rc = flat_runtime_ws_server_send_queued(runtime, peer_ids[i],
                FLAT_WS_SERVER_BINARY, payload, FRAME_PAYLOAD_BYTES,
                error, sizeof error);
            if (send_rc != 0) {
                fprintf(stderr, "fill peer %lu frame %u failed: rc=%d (%s)\n",
                        (unsigned long)i, frame, send_rc, error);
                rc = 7; goto done;
            }
        }
    }
    if (FRAME_WIRE_BYTES * FULL_PEER_COUNT * FRAMES_PER_PEER != 16u * 1024u * 1024u) {
        rc = 8; goto done;
    }
    send_rc = flat_runtime_ws_server_send_queued(runtime, peer_ids[4],
        FLAT_WS_SERVER_TEXT, "x", 1, error, sizeof error);
    if (send_rc != 1 || !strstr(error, "runtime WebSocket outbound memory budget")) {
        fprintf(stderr, "expected aggregate budget backpressure, rc=%d (%s)\n",
                send_rc, error);
        rc = 9; goto done;
    }

    close_all_rc = flat_runtime_ws_server_close_all(runtime, 1);
    if (close_all_rc != 1 || flat_runtime_ws_server_listener_state(runtime, 1) != 3) {
        fprintf(stderr, "expected close-all to report aggregate backpressure, rc=%d listener=%d\n",
                close_all_rc, flat_runtime_ws_server_listener_state(runtime, 1));
        rc = 10; goto done;
    }

    /* Two direct peer closes release half the aggregate reservation. The next
     * close-all pass can queue CLOSE for both previously empty peers, but the
     * two still-full peers must continue to report backpressure. */
    if (flat_runtime_ws_server_close_peer(runtime, peer_ids[0]) != 0 ||
        flat_runtime_ws_server_close_peer(runtime, peer_ids[1]) != 0) {
        rc = 11; goto done;
    }
    close_all_rc = flat_runtime_ws_server_close_all(runtime, 1);
    if (close_all_rc != 1 ||
        flat_runtime_ws_server_peer_state(runtime, peer_ids[4]) != 3 ||
        flat_runtime_ws_server_peer_state(runtime, peer_ids[5]) != 3 ||
        flat_runtime_ws_server_peer_state(runtime, peer_ids[2]) != 2 ||
        flat_runtime_ws_server_peer_state(runtime, peer_ids[3]) != 2) {
        fprintf(stderr, "expected partial retry with two queued CLOSE peers, rc=%d states=%d,%d,%d,%d\n",
                close_all_rc,
                flat_runtime_ws_server_peer_state(runtime, peer_ids[2]),
                flat_runtime_ws_server_peer_state(runtime, peer_ids[3]),
                flat_runtime_ws_server_peer_state(runtime, peer_ids[4]),
                flat_runtime_ws_server_peer_state(runtime, peer_ids[5]));
        rc = 12; goto done;
    }

    /* Allow the two peers that already accepted CLOSE to flush it. The next
     * close-all retry must not enqueue a duplicate while they finish closing. */
    flat_runtime_test_ws_server_resume_peer_writes(runtime, peer_ids[4]);
    flat_runtime_test_ws_server_resume_peer_writes(runtime, peer_ids[5]);

    /* Closing the remaining full peers releases the rest of the global budget.
     * A final retry must leave the two already-closing peers untouched. */
    if (flat_runtime_ws_server_close_peer(runtime, peer_ids[2]) != 0 ||
        flat_runtime_ws_server_close_peer(runtime, peer_ids[3]) != 0) {
        rc = 13; goto done;
    }
    close_all_rc = flat_runtime_ws_server_close_all(runtime, 1);
    {
        int state4 = flat_runtime_ws_server_peer_state(runtime, peer_ids[4]);
        int state5 = flat_runtime_ws_server_peer_state(runtime, peer_ids[5]);
        if (close_all_rc != 0 || (state4 != 3 && state4 != 4) ||
            (state5 != 3 && state5 != 4)) {
            fprintf(stderr, "final close-all retry failed or changed existing CLOSE peers, rc=%d states=%d,%d\n",
                    close_all_rc, state4, state5);
            rc = 14; goto done;
        }
    }

    for (i = 0; i < PEER_COUNT; ++i) {
        size_t attempt;
        for (attempt = 0; attempt < 600; ++attempt) {
            if (flat_runtime_ws_server_peer_state(runtime, peer_ids[i]) == 4) break;
            pause_ms(10);
        }
        if (attempt == 600) { rc = 15; goto done; }
    }

    /* Client-to-peer mapping is intentionally irrelevant: four peers were
     * force-closed and exactly two independently received one WebSocket CLOSE. */
    for (i = 0; i < PEER_COUNT; ++i) {
        unsigned opcode = 0;
        size_t length = 0;
        if (read_server_frame(clients[i], &opcode, &length) == 0) {
            if (opcode != 8u || length != 0) { rc = 16; goto done; }
            close_frames++;
            if (no_second_frame(clients[i]) != 0) { rc = 17; goto done; }
        } else {
            eof_clients++;
        }
    }
    if (close_frames != 2 || eof_clients != 4) {
        fprintf(stderr, "expected two graceful CLOSE frames and four force-closed peers; got CLOSE=%u EOF=%u\n",
                close_frames, eof_clients);
        rc = 18; goto done;
    }

    for (i = 0; i < PEER_COUNT; ++i) {
        flat_runtime_test_ws_server_resume_peer_writes(runtime, peer_ids[i]);
        close(clients[i]); clients[i] = -1;
    }
    if (flat_runtime_task_destroy(runtime, root) != 0) { rc = 19; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 20; goto done; }
    runtime = NULL;
    puts("websocket-server-flatl-global-backpressure-ok");

done:
    for (i = 0; i < PEER_COUNT; ++i) if (clients[i] >= 0) close(clients[i]);
    free(payload);
    if (runtime) {
        for (i = 0; i < PEER_COUNT; ++i)
            if (peer_ids && i < peer_count)
                flat_runtime_test_ws_server_resume_peer_writes(runtime, peer_ids[i]);
        free(peer_ids); peer_ids = NULL;
        (void)flat_runtime_ws_server_close_listener(runtime, 1);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    } else {
        free(peer_ids);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "WebSocket global backpressure test failed: %d\n", rc);
    return rc;
}
