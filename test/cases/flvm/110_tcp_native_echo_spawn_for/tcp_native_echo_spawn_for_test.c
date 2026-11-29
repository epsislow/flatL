#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_event.h"
#include "flat_task.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 39131

static int send_all(int fd, const unsigned char *p, size_t n) {
    while (n) {
        ssize_t w = send(fd, p, n, 0);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        p += (size_t)w; n -= (size_t)w;
    }
    return 0;
}
static int recv_all(int fd, unsigned char *p, size_t n) {
    while (n) {
        ssize_t r = recv(fd, p, n, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        p += (size_t)r; n -= (size_t)r;
    }
    return 0;
}
static void pump(FlatRuntime *runtime, int rounds) {
    int i; uint64_t quanta;
    for (i = 0; i < rounds; ++i) {
        quanta = 0;
        (void)flat_runtime_schedule(runtime, 128, 1, &quanta);
        { struct timespec delay = {0, 2000000L}; nanosleep(&delay, NULL); }
    }
}
int main(int argc, char **argv) {
    static const unsigned char payload[] = { 'A', 0x00, 'B', 0xff, 'C', 0x0a };
    unsigned char echoed[sizeof payload];
    struct sockaddr_in address;
    struct timeval timeout = {3, 0};
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    uint64_t quanta = 0;
    int fd = -1, rc = 0, i;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) { rc = 3; goto done; }
    if (flat_runtime_schedule(runtime, 128, 0, &quanta) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) { rc = 4; goto done; }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { rc = 5; goto done; }
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET; address.sin_port = htons(TEST_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 100; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { rc = 6; goto done; }
        { struct timespec delay = {0, 10000000L}; nanosleep(&delay, NULL); }
    }
    if (i == 100) { rc = 7; goto done; }
    pump(runtime, 100);
    if (send_all(fd, payload, sizeof payload) != 0) { rc = 8; goto done; }
    pump(runtime, 250);
    if (recv_all(fd, echoed, sizeof echoed) != 0 || memcmp(payload, echoed, sizeof payload) != 0) {
        rc = 9; goto done;
    }
    (void)shutdown(fd, SHUT_WR);
    pump(runtime, 100);
    close(fd); fd = -1;
    (void)flat_runtime_tcp_stop(runtime, 1);
    for (i = 1; i <= 8; ++i) (void)flat_runtime_event_unsubscribe(runtime, (uint64_t)i);
    for (i = 1; i <= 8; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
    if (flat_runtime_task_destroy(runtime, root) != 0) { rc = 10; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 11; goto done; }
    runtime = NULL;
    puts("tcp-native-echo-spawn-for-ok");
done:
    if (fd >= 0) close(fd);
    if (runtime) {
        (void)flat_runtime_tcp_stop(runtime, 1);
        for (i = 1; i <= 8; ++i) (void)flat_runtime_event_unsubscribe(runtime, (uint64_t)i);
        for (i = 1; i <= 8; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "TCP native echo spawnFor failed: %d\n", rc);
    return rc;
}
