/* POSIX supervisor for the paired FlatL UDP request/reply examples. */
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested = 0;
static void on_signal(int signo) { (void)signo; stop_requested = 1; }
static void pause_ms(long ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR && !stop_requested) {}
}
static int load_and_start(const char *path, FlatRuntime **out_runtime,
                          FlatBytecode *out_bc, FlatTaskId *out_root) {
    FlatRuntime *runtime;
    memset(out_bc, 0, sizeof *out_bc);
    if (flat_fb_load_file(path, out_bc) != 0) return -1;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, out_bc, NULL, out_root) != 0 ||
        flat_runtime_task_start(runtime, *out_root) != 0) {
        if (runtime) flat_runtime_destroy(runtime);
        flat_fb_free(out_bc);
        return -1;
    }
    *out_runtime = runtime;
    return 0;
}
static int run_server(const char *path) {
    FlatRuntime *runtime = NULL; FlatBytecode bc; FlatTaskId root = 0;
    struct sigaction action;
    memset(&action, 0, sizeof action); action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask); sigaction(SIGTERM, &action, NULL); sigaction(SIGINT, &action, NULL);
    if (load_and_start(path, &runtime, &bc, &root) != 0) return 2;
    if (flat_runtime_schedule(runtime, 128, 0, NULL) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) return 3;
    puts("UDP demo server ready on 127.0.0.1:8767"); fflush(stdout);
    while (!stop_requested) {
        if (flat_runtime_schedule(runtime, 128, 0, NULL) != 0) break;
        pause_ms(5);
    }
    flat_fb_free(&bc);
    return 0;
}
static int wait_server_ready(void) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0), attempt;
    struct sockaddr_in address; struct timeval timeout = { 0, 100000 };
    char response[128];
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    memset(&address, 0, sizeof address); address.sin_family = AF_INET;
    address.sin_port = htons(8767); address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (attempt = 0; attempt < 100; ++attempt) {
        (void)sendto(fd, "ready-probe", 11, 0, (struct sockaddr *)&address, sizeof address);
        if (recv(fd, response, sizeof response, 0) > 0) { close(fd); return 0; }
        pause_ms(10);
    }
    close(fd); return -1;
}
static int run_client(const char *path) {
    FlatRuntime *runtime = NULL; FlatBytecode bc; FlatTaskId root = 0;
    FlatVmResult result; long elapsed;
    if (load_and_start(path, &runtime, &bc, &root) != 0) return 2;
    memset(&result, 0, sizeof result);
    for (elapsed = 0; elapsed < 10000; elapsed += 5) {
        if (flat_runtime_schedule(runtime, 128, 0, NULL) != 0) break;
        if (flat_runtime_task_state(runtime, root) == FLAT_TASK_COMPLETED ||
            flat_runtime_task_state(runtime, root) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, root) == FLAT_TASK_CANCELLED) break;
        pause_ms(5);
    }
    if (flat_runtime_task_result(runtime, root, &result) != 0 ||
        result.state != FLAT_VM_COMPLETED || result.exit_code != 0) {
        fprintf(stderr, "UDP demo client failed: %s\n", result.diagnostic);
        flat_fb_free(&bc); return 1;
    }
    puts("UDP demo client completed successfully"); fflush(stdout);
    flat_fb_free(&bc); return 0;
}
int main(int argc, char **argv) {
    pid_t server_pid; int status = 0, client_rc;
    if (argc != 3) { fprintf(stderr, "Usage: %s server.fb client.fb\n", argv[0]); return 2; }
    server_pid = fork(); if (server_pid < 0) return 2;
    if (server_pid == 0) _exit(run_server(argv[1]));
    if (wait_server_ready() != 0) {
        fprintf(stderr, "UDP demo server did not answer readiness probe\n");
        kill(server_pid, SIGTERM); waitpid(server_pid, NULL, 0); return 3;
    }
    client_rc = run_client(argv[2]);
    kill(server_pid, SIGTERM);
    while (waitpid(server_pid, &status, 0) < 0 && errno == EINTR) {}
    if (client_rc == 0) puts("RAW UDP REQUEST/REPLY DEMO: PASS");
    return client_rc;
}
