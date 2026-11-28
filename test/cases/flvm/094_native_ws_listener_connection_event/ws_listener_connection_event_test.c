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
#include <time.h>
#include <unistd.h>

#define TEST_PORT 39127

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
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || (size_t)n >= cap ||
        fseek(f, 0, SEEK_SET) != 0 || fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
}

static int connect_and_upgrade(void) {
    int fd = -1;
    struct sockaddr_in address;
    const char request[] =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    char response[1024];
    size_t used = 0;
    int i;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(TEST_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (i = 0; i < 100; ++i) {
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0) break;
        if (errno != ECONNREFUSED && errno != EINTR) { close(fd); return -1; }
        { struct timespec d = {0, 10000000L}; nanosleep(&d, NULL); }
    }
    if (i == 100 || send(fd, request, sizeof request - 1, 0) != (ssize_t)(sizeof request - 1)) {
        close(fd); return -1;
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

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    FILE *capture = NULL;
    int saved = -1, client = -1, rc = 0, i;
    uint64_t quanta = 0;
    char output[256];
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) { rc = 3; goto done; }
    capture = capture_begin(&saved);
    if (!capture) { rc = 4; goto done; }
    if (flat_runtime_schedule(runtime, 128, 0, &quanta) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) { rc = 5; goto done; }
    client = connect_and_upgrade();
    if (client < 0) { rc = 6; goto done; }
    for (i = 0; i < 1000; ++i) {
        quanta = 0;
        if (flat_runtime_schedule(runtime, 128, 1, &quanta) != 0) { rc = 7; goto done; }
        if (flat_runtime_task_state(runtime, root + 1) == FLAT_TASK_COMPLETED) break;
        if (flat_runtime_task_state(runtime, root + 1) == FLAT_TASK_FAILED) { rc = 8; goto done; }
        { struct timespec d = {0, 5000000L}; nanosleep(&d, NULL); }
    }
    if (i == 1000) { rc = 9; goto done; }
    if (capture_end(capture, saved, output, sizeof output) != 0) { capture = NULL; saved = -1; rc = 10; goto done; }
    capture = NULL; saved = -1;
    if (strcmp(output, "1\n2\n2\n") != 0) {
        fprintf(stderr, "unexpected connection event payload: %s", output);
        rc = 11; goto done;
    }
    if (flat_runtime_event_unsubscribe(runtime, 1) != 0) { rc = 12; goto done; }
    if (flat_runtime_ws_server_close_peer(runtime, 2) != 0) { rc = 13; goto done; }
    close(client); client = -1;
    if (flat_runtime_ws_server_close_listener(runtime, 1) != 0) { rc = 14; goto done; }
    if (flat_runtime_task_destroy(runtime, root + 1) != 0 ||
        flat_runtime_task_destroy(runtime, root) != 0) { rc = 15; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 16; goto done; }
    runtime = NULL;
    puts("websocket-listener-connection-event-ok");
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (client >= 0) close(client);
    if (runtime) {
        (void)flat_runtime_event_unsubscribe(runtime, 1);
        (void)flat_runtime_ws_server_close_peer(runtime, 2);
        (void)flat_runtime_ws_server_close_listener(runtime, 1);
        (void)flat_runtime_task_destroy(runtime, root + 1);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "WebSocket listener connection event failed: %d\n", rc);
    return rc;
}
