#define _POSIX_C_SOURCE 200809L
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_ws_server.h"
#include "flat_task.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 39129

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

static void pause_ms(unsigned ms) {
    struct timespec delay;
    delay.tv_sec = (time_t)(ms / 1000u);
    delay.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR) { }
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
        pause_ms(10);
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

static int send_masked_text(int fd, const char *text) {
    unsigned char frame[2 + 4 + 125];
    size_t length = strlen(text), i;
    static const unsigned char mask[4] = {0x13, 0x57, 0x9b, 0xdf};
    if (length > 125) return -1;
    frame[0] = 0x81;
    frame[1] = (unsigned char)(0x80 | length);
    memcpy(frame + 2, mask, sizeof mask);
    for (i = 0; i < length; ++i) frame[6 + i] = (unsigned char)text[i] ^ mask[i & 3];
    return send_all(fd, frame, 6 + length);
}

static int send_masked_close(int fd) {
    const unsigned char frame[6] = {0x88, 0x80, 0x13, 0x57, 0x9b, 0xdf};
    return send_all(fd, frame, sizeof frame);
}

static int expect_text(int fd, const char *expected) {
    unsigned char header[2], ext[8];
    uint64_t length;
    char payload[128];
    if (recv_all(fd, header, sizeof header) != 0) return -1;
    if ((header[0] & 0x8f) != 0x81 || (header[1] & 0x80)) return -1;
    length = header[1] & 0x7f;
    if (length == 126) {
        if (recv_all(fd, ext, 2) != 0) return -1;
        length = ((uint64_t)ext[0] << 8) | ext[1];
    } else if (length == 127) {
        if (recv_all(fd, ext, 8) != 0) return -1;
        length = 0;
        for (int i = 0; i < 8; ++i) length = (length << 8) | ext[i];
    }
    if (length >= sizeof payload || recv_all(fd, payload, (size_t)length) != 0) return -1;
    payload[length] = '\0';
    return strcmp(payload, expected) == 0 ? 0 : -1;
}

static int occurrences(const char *text, const char *needle) {
    int count = 0;
    size_t n = strlen(needle);
    const char *p = text;
    while ((p = strstr(p, needle)) != NULL) { ++count; p += n; }
    return count;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    FILE *capture = NULL;
    int saved = -1, client = -1, rc = 0, i;
    uint64_t quanta = 0;
    char output[4096];
    const char *request = "REQ|req-001|hello";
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
    /* Allow the connection handler to register its per-peer receive/close subscriptions. */
    for (i = 0; i < 50; ++i) {
        if (flat_runtime_schedule(runtime, 128, 1, &quanta) != 0) { rc = 7; goto done; }
        pause_ms(2);
    }
    if (send_masked_text(client, request) != 0) { rc = 8; goto done; }
    pause_ms(20);
    if (send_masked_text(client, request) != 0) { rc = 9; goto done; }
    /* The server deliberately sleeps 150 ms on first processing; the duplicate
     * is queued by its serial subscription and must receive an ACK without a
     * second application-side processing pass. */
    for (i = 0; i < 500; ++i) {
        if (flat_runtime_schedule(runtime, 128, 1, &quanta) != 0) { rc = 10; goto done; }
        pause_ms(2);
    }
    if (expect_text(client, "ACK|req-001") != 0 ||
        expect_text(client, "ACK|req-001") != 0) {
        if (capture_end(capture, saved, output, sizeof output) == 0) {
            capture = NULL; saved = -1;
            fprintf(stderr, "missing ACK frames; server output:\n%s\n", output);
        }
        rc = 11; goto done;
    }
    if (send_masked_close(client) != 0) { rc = 12; goto done; }
    for (i = 0; i < 300; ++i) {
        if (flat_runtime_schedule(runtime, 128, 1, &quanta) != 0) { rc = 13; goto done; }
        pause_ms(2);
    }
    if (capture_end(capture, saved, output, sizeof output) != 0) {
        capture = NULL; saved = -1; rc = 14; goto done;
    }
    capture = NULL; saved = -1;
    if (occurrences(output, "processed once: req-001") != 1 ||
        occurrences(output, "peer session cleaned") != 1) {
        fprintf(stderr, "request dedupe/session cleanup mismatch:\n%s\n", output);
        rc = 15; goto done;
    }
    close(client); client = -1;
    (void)flat_runtime_event_unsubscribe(runtime, 1);
    (void)flat_runtime_event_unsubscribe(runtime, 2);
    (void)flat_runtime_event_unsubscribe(runtime, 3);
    if (flat_runtime_ws_server_close_listener(runtime, 1) != 0) { rc = 16; goto done; }
    for (i = 1; i <= 8; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
    if (flat_runtime_task_destroy(runtime, root) != 0) { rc = 17; goto done; }
    if (flat_runtime_destroy(runtime) != 0) { rc = 18; goto done; }
    runtime = NULL;
    puts("websocket-request-ack-ok");
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (client >= 0) close(client);
    if (runtime) {
        (void)flat_runtime_ws_server_close_listener(runtime, 1);
        (void)flat_runtime_event_unsubscribe(runtime, 1);
        (void)flat_runtime_event_unsubscribe(runtime, 2);
        (void)flat_runtime_event_unsubscribe(runtime, 3);
        for (i = 1; i <= 8; ++i) (void)flat_runtime_task_destroy(runtime, root + (FlatTaskId)i);
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "WebSocket request/ACK integration failed: %d\n", rc);
    return rc;
}
