#define _XOPEN_SOURCE 600
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"
#include "flat_uibash_output.h"
#include "flat_uibash_redraw.h"
#include "flat_uibash_render.h"
#include "flat_uibash_output.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <time.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int read_exact(int fd, const char *expected, size_t length, int timeout_ms) {
    struct pollfd pfd;
    char buffer[64];
    size_t received = 0;
    pfd.fd = fd;
    pfd.events = POLLIN;
    while (received < length) {
        ssize_t n;
        int rc;
        pfd.revents = 0;
        do { rc = poll(&pfd, 1, timeout_ms); } while (rc < 0 && errno == EINTR);
        if (rc <= 0 || !(pfd.revents & POLLIN)) return -1;
        n = read(fd, buffer + received, sizeof buffer - received);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        received += (size_t)n;
        if (received > length || memcmp(buffer, expected, received) != 0) return -1;
    }
    return 0;
}

static int draw_text(FlatUibashCore *core, uint32_t term_id, void *user_data) {
    const char *text = (const char *)user_data;
    return flat_uibash_output_append(core, term_id, text, strlen(text));
}

static int no_data(int fd) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    return poll(&pfd, 1, 0) == 0;
}

int main(void) {
    int master_fd = -1, slave_fd = -1, saved_in = -1, saved_out = -1;
    char *slave_name;
    struct winsize size;
    FlatRuntime *runtime = NULL;
    FlatUibashCore *core;
    uint32_t term_id = 0;
    uint64_t turns = 0, draw_id = 0;
    int rc = 1;

    master_fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) goto done;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0) goto done;
    memset(&size, 0, sizeof size);
    size.ws_row = 24;
    size.ws_col = 80;
    if (ioctl(slave_fd, TIOCSWINSZ, &size) != 0) goto done;
    saved_in = dup(STDIN_FILENO);
    saved_out = dup(STDOUT_FILENO);
    if (saved_in < 0 || saved_out < 0 || dup2(slave_fd, STDIN_FILENO) < 0 ||
        dup2(slave_fd, STDOUT_FILENO) < 0) goto done;

    runtime = flat_runtime_create(NULL);
    if (!runtime) goto done;
    core = flat_runtime_uibash_core(runtime);
    if (!core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_uibash_redraw_get_interval(core, term_id) != 1000 ||
        flat_uibash_redraw_set_interval(core, term_id, 0) != 0 ||
        flat_uibash_redraw_get_interval(core, term_id) != 1000 ||
        flat_uibash_terminal_acquire(core, term_id) != 0 ||
        flat_uibash_term_enter(core, term_id) != 0) goto done;

    /* A dirty frame is flushed automatically on the next runtime scheduler pass. */
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_output_append(core, term_id, "A", 1) != 0 ||
        flat_uibash_redraw_invalidate(core, term_id) != 0) {
        flat_runtime_scheduler_unlock(runtime);
        goto done;
    }
    flat_runtime_scheduler_unlock(runtime);
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 ||
        read_exact(master_fd, "A", 1, 500) != 0) goto done;

    /* A second dirty frame is held until the zero/default 1000 ms deadline. */
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_output_append(core, term_id, "B", 1) != 0 ||
        flat_uibash_redraw_invalidate(core, term_id) != 0) {
        flat_runtime_scheduler_unlock(runtime);
        goto done;
    }
    flat_runtime_scheduler_unlock(runtime);
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 || !no_data(master_fd)) goto done;
    {
        struct timespec delay = {1, 100000000L};
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) { }
    }
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 ||
        read_exact(master_fd, "B", 1, 500) != 0) goto done;

    /* Registering a draw operation invalidates the session even with no
     * pre-existing output. Use a short interval after the default-cadence
     * assertion above so the operation can be exercised without another wait. */
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_redraw_set_interval(core, term_id, 1) != 0 ||
        flat_uibash_render_add(core, term_id, draw_text, (void *)"DRAW", &draw_id) != 0) {
        flat_runtime_scheduler_unlock(runtime);
        goto done;
    }
    flat_runtime_scheduler_unlock(runtime);
    {
        struct timespec delay = {0, 5000000L};
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) { }
    }
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 ||
        read_exact(master_fd, "DRAW", 4, 500) != 0) goto done;

    /* Removing an operation also invalidates the session; no callback runs
     * in the following frame. */
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_render_remove(core, term_id, draw_id) != 0) {
        flat_runtime_scheduler_unlock(runtime);
        goto done;
    }
    flat_runtime_scheduler_unlock(runtime);
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 || !no_data(master_fd)) goto done;

    rc = 0;
done:
    if (runtime) {
        core = flat_runtime_uibash_core(runtime);
        if (core && term_id) {
            (void)flat_uibash_terminal_release(core, term_id);
            (void)flat_uibash_term_exit(core, term_id);
            (void)flat_uibash_term_destroy(core, term_id);
        }
        if (flat_runtime_destroy(runtime) != 0) rc = 1;
    }
    if (saved_in >= 0) { (void)dup2(saved_in, STDIN_FILENO); close(saved_in); }
    if (saved_out >= 0) { (void)dup2(saved_out, STDOUT_FILENO); close(saved_out); }
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return rc;
}
