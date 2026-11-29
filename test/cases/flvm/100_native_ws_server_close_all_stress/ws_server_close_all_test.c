#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_ws_server.h"
#include "flat_task.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 39137
#define CLIENTS 12
#define DISCONNECT_INDEX 5

static FILE *capture_begin(int *saved) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fflush(stdout);
    *saved = dup(STDOUT_FILENO);
    if (*saved < 0 || dup2(fileno(f), STDOUT_FILENO) < 0) {
        if (*saved >= 0) close(*saved);
        fclose(f);
        return NULL;
    }
    return f;
}
static int capture_end(FILE *f, int saved, char *out, size_t cap) {
    long n;
    int rc = 0;
    fflush(stdout);
    if (dup2(saved, STDOUT_FILENO) < 0) rc = -1;
    close(saved);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        (size_t)n >= cap || fseek(f, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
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
    address.sin_port = htons(TEST_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 100; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        { struct timespec d = {0, 10000000L}; nanosleep(&d, NULL); }
    }
    if (i == 100 || send_all(fd, request, sizeof request - 1) != 0) { close(fd); return -1; }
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
static int expect_close(int fd) {
    unsigned char header[2];
    if (recv_all(fd, header, sizeof header) != 0) return -1;
    return ((header[0] & 0x8f) == 0x88 && (header[1] & 0x80) == 0) ? 0 : -1;
}
static int count_true_lines(const char *text) {
    int count = 0;
    const char *p = text;
    while ((p = strstr(p, "true\n")) != NULL) { ++count; p += 5; }
    return count;
}
int main(int argc, char **argv) {
        FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    FILE *capture = NULL;
    int saved = -1, clients[CLIENTS];
    int rc = 0, i, round;
    uint64_t quanta = 0;
    char output[4096];
    memset(&bc, 0, sizeof bc);
    for (i = 0; i < CLIENTS; ++i) clients[i] = -1;
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) { rc = 3; goto done; }
    capture = capture_begin(&saved);
    if (!capture) { rc = 4; goto done; }
    if (flat_runtime_schedule(runtime, 128, 0, &quanta) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) { rc = 5; goto done; }
    for (i = 0; i < CLIENTS; ++i) {
        clients[i] = connect_and_upgrade();
        if (clients[i] < 0) { rc = 6 + i; goto done; }
    }
    /* Drop one transport before shutdown begins. All other peers remain
     * connected; each open callback invokes the idempotent close-all API. */
    close(clients[DISCONNECT_INDEX]);
    clients[DISCONNECT_INDEX] = -1;
    /* The first open callback stops accepting and queues CLOSE for all peers. */
    for (round = 0; round < 600; ++round) {
        quanta = 0;
        if (flat_runtime_schedule(runtime, 128, 1, &quanta) != 0) { rc = 10; goto done; }
        { struct timespec d = {0, 2000000L}; nanosleep(&d, NULL); }
    }
    if (capture_end(capture, saved, output, sizeof output) != 0) {
        capture = NULL; saved = -1; rc = 20; goto done;
    }
    capture = NULL; saved = -1;
    if (!strstr(output, "true\nclosed\n") ||
        strstr(output, "peer-closed") == NULL) {
        fprintf(stderr, "expected successful close-all and closed listener, output:\n%s", output);
        rc = 21; goto done;
    }
    if (count_true_lines(output) != CLIENTS) {
        fprintf(stderr, "expected %d successful idempotent close-all results, output:\n%s", CLIENTS, output);
        rc = 22; goto done;
    }
    {
        int closed_events = 0;
        const char *at = output;
        while ((at = strstr(at, "peer-closed\n")) != NULL) { ++closed_events; at += 12; }
        if (closed_events != CLIENTS) {
            fprintf(stderr, "expected %d peer close events, got %d; output:\n%s", CLIENTS, closed_events, output);
            rc = 23; goto done;
        }
    }
    for (i = 0; i < CLIENTS; ++i) {
        if (i == DISCONNECT_INDEX) continue;
        if (expect_close(clients[i]) != 0) { rc = 24 + i; goto done; }
        close(clients[i]); clients[i] = -1;
    }
    if (flat_runtime_ws_server_listener_state(runtime, 1) != 3) { rc = 28; goto done; }
    for (i = 1; i <= 128; ++i) (void)flat_runtime_event_unsubscribe(runtime, (uint64_t)i);
    for (i = 1; i <= 256; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
    if (flat_runtime_task_destroy(runtime, root) != 0) { rc = 26; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 27; goto done; }
    runtime = NULL;
    puts("websocket-server-flatl-close-all-stress-ok");
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    for (i = 0; i < CLIENTS; ++i) if (clients[i] >= 0) close(clients[i]);
    if (runtime) {
        (void)flat_runtime_ws_server_close_listener(runtime, 1);
        for (i = 1; i <= 128; ++i) (void)flat_runtime_event_unsubscribe(runtime, (uint64_t)i);
        for (i = 1; i <= 256; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "WebSocket FlatL close-all test failed: %d\n", rc);
    return rc;
}
