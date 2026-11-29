#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include "flat_runtime_socket.h"

#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TEST_CYCLES 3
#define QUEUE_FRAMES 256

extern void flat_runtime_test_ws_server_pause_peer_writes(FlatRuntime *, uint64_t);
extern void flat_runtime_test_ws_io_pause_peer_callback(uint64_t, int);
extern int flat_runtime_test_ws_io_peer_callback_entered(void);

typedef struct DestroyJob {
    FlatRuntime *runtime;
    atomic_int done;
    int result;
} DestroyJob;

static void pause_ms(long ms) {
    struct timespec delay;
    delay.tv_sec = ms / 1000;
    delay.tv_nsec = (ms % 1000) * 1000000L;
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

static int connect_and_upgrade(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address;
    struct timeval timeout = {3, 0};
    const char request[] =
        "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\n"
        "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    char response[1024];
    size_t used = 0;
    int i;
    if (fd < 0) return -1;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 200; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        pause_ms(5);
    }
    if (i == 200 || send_all(fd, request, sizeof request - 1) != 0) {
        close(fd);
        return -1;
    }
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

static int wait_for_peers(FlatRuntime *runtime, uint64_t listener_id,
                          uint64_t **out_ids, size_t expected) {
    int i;
    for (i = 0; i < 500; ++i) {
        size_t count = 0;
        free(*out_ids);
        *out_ids = NULL;
        if (flat_runtime_ws_server_listener_peers(runtime, listener_id,
                out_ids, &count) == 0 && count == expected) {
            size_t j;
            for (j = 0; j < count; ++j)
                if (flat_runtime_ws_server_peer_state(runtime, (*out_ids)[j]) != 2)
                    break;
            if (j == count) return 0;
        }
        pause_ms(10);
    }
    return -1;
}

static int expect_eof(int fd) {
    unsigned char byte;
    ssize_t n;
    do { n = recv(fd, &byte, 1, 0); } while (n < 0 && errno == EINTR);
    return n == 0 ? 0 : -1;
}

static void *destroy_main(void *opaque) {
    DestroyJob *job = (DestroyJob *)opaque;
    job->result = flat_runtime_destroy(job->runtime);
    atomic_store(&job->done, 1);
    return NULL;
}

static int test_pending_queues_and_partial_shutdown(void) {
    int cycle;
    for (cycle = 0; cycle < TEST_CYCLES; ++cycle) {
        FlatRuntime *runtime = NULL;
        uint64_t listener = 0, *peer_ids = NULL;
        uint16_t port = 0;
        int clients[2] = {-1, -1};
        unsigned char payload = 'x';
        char error[256] = {0};
        int rc = -1, i;
        runtime = flat_runtime_create(NULL);
        if (!runtime || flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
                &listener, &port, error, sizeof error) != 0 || !port) goto done;
        clients[0] = connect_and_upgrade(port);
        clients[1] = connect_and_upgrade(port);
        if (clients[0] < 0 || clients[1] < 0 ||
            wait_for_peers(runtime, listener, &peer_ids, 2) != 0) goto done;

        /* Pause both peers: one remains OPEN with a full queue, while the other
         * accepts CLOSE but cannot flush it. This is the partial-shutdown state
         * that runtime destruction must clean without a retry loop. */
        flat_runtime_test_ws_server_pause_peer_writes(runtime, peer_ids[0]);
        flat_runtime_test_ws_server_pause_peer_writes(runtime, peer_ids[1]);
        for (i = 0; i < QUEUE_FRAMES; ++i) {
            int send_rc = flat_runtime_ws_server_send_queued(runtime, peer_ids[1],
                FLAT_WS_SERVER_TEXT, &payload, 1, error, sizeof error);
            if (send_rc != 0) {
                fprintf(stderr, "cycle %d: queue fill failed at %d: %s\n",
                        cycle, i, error);
                goto done;
            }
        }
        if (cycle != 1) {
            int close_rc = flat_runtime_ws_server_close_all(runtime, listener);
            if (close_rc != 1 ||
                flat_runtime_ws_server_peer_state(runtime, peer_ids[0]) != 3 ||
                flat_runtime_ws_server_peer_state(runtime, peer_ids[1]) != 2) {
                fprintf(stderr, "cycle %d: expected one queued CLOSE and one blocked peer\n", cycle);
                goto done;
            }
        }
        /* Deliberately do not close listener/peers individually. The runtime
         * owns these descriptors and must stop I/O before registry teardown. */
        if (flat_runtime_destroy(runtime) != 0) {
            fprintf(stderr, "cycle %d: runtime destroy failed\n", cycle);
            goto done;
        }
        runtime = NULL;
        if (expect_eof(clients[0]) != 0 || expect_eof(clients[1]) != 0) {
            fprintf(stderr, "cycle %d: peer descriptor remained open after destroy\n", cycle);
            goto done;
        }
        rc = 0;
    done:
        if (clients[0] >= 0) close(clients[0]);
        if (clients[1] >= 0) close(clients[1]);
        free(peer_ids);
        if (runtime) (void)flat_runtime_destroy(runtime);
        if (rc != 0) return -1;
    }
    return 0;
}

static int test_destroy_waits_for_active_io_callback(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, *peer_ids = NULL;
    uint16_t port = 0;
    int client = -1;
    pthread_t destroy_thread;
    int thread_started = 0;
    DestroyJob job;
    const unsigned char masked_text[] = {0x81, 0x81, 0x11, 0x22, 0x33, 0x44,
                                         (unsigned char)('z' ^ 0x11)};
    int rc = -1, i;
    memset(&job, 0, sizeof job);
    atomic_init(&job.done, 0);
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, NULL, 0) != 0 || !port) goto done;
    client = connect_and_upgrade(port);
    if (client < 0 || wait_for_peers(runtime, listener, &peer_ids, 1) != 0) goto done;

    flat_runtime_test_ws_io_pause_peer_callback(peer_ids[0], 1);
    if (send_all(client, masked_text, sizeof masked_text) != 0) goto done;
    for (i = 0; i < 500 && !flat_runtime_test_ws_io_peer_callback_entered(); ++i)
        pause_ms(5);
    if (!flat_runtime_test_ws_io_peer_callback_entered()) {
        fprintf(stderr, "I/O callback did not enter the deterministic pause\n");
        goto done;
    }

    job.runtime = runtime;
    if (pthread_create(&destroy_thread, NULL, destroy_main, &job) != 0) goto done;
    thread_started = 1;
    pause_ms(100);
    if (atomic_load(&job.done)) {
        fprintf(stderr, "runtime destroy returned while an I/O callback was active\n");
        goto done;
    }
    flat_runtime_test_ws_io_pause_peer_callback(peer_ids[0], 0);
    pthread_join(destroy_thread, NULL);
    thread_started = 0;
    if (job.result != 0) {
        fprintf(stderr, "runtime destroy failed after callback release\n");
        goto done;
    }
    runtime = NULL;
    if (expect_eof(client) != 0) {
        fprintf(stderr, "peer descriptor remained open after callback join and destroy\n");
        goto done;
    }
    rc = 0;
done:
    flat_runtime_test_ws_io_pause_peer_callback(peer_ids && peer_ids[0] ? peer_ids[0] : 0, 0);
    if (thread_started) pthread_join(destroy_thread, NULL);
    if (client >= 0) close(client);
    free(peer_ids);
    if (runtime) (void)flat_runtime_destroy(runtime);
    return rc;
}

int main(void) {
    if (test_pending_queues_and_partial_shutdown() != 0) return 1;
    if (test_destroy_waits_for_active_io_callback() != 0) return 2;
    puts("runtime-websocket-destroy-lifecycle-ok");
    return 0;
}
