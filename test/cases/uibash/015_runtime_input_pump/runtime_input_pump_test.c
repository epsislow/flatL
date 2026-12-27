#define _XOPEN_SOURCE 600
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_task.h"
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int child_test(int slave_fd, int ready_fd, int go_fd) {
    FlatRuntime *runtime = NULL;
    FlatUibashCore *core;
    FlatEventSubscriptionId subscription = 0;
    uint32_t term_id = 0;
    uint64_t turns = 0;
    char signal_byte = 'R';
    int rc = 1;

    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0)
        goto done;
    runtime = flat_runtime_create(NULL);
    if (!runtime) goto done;
    core = flat_runtime_uibash_core(runtime);
    if (!core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_uibash_terminal_acquire(core, term_id) != 0 ||
        flat_uibash_term_enter(core, term_id) != 0 ||
        flat_runtime_event_subscribe(runtime, term_id, "uibash", "input",
                                     &subscription) != 0)
        goto done;

    if (write(ready_fd, &signal_byte, 1) != 1 || read(go_fd, &signal_byte, 1) != 1)
        goto done;

    /* No FlatL task is runnable. The runtime scheduler's own I/O pump must
     * nevertheless poll the entered terminal and publish the input edge. */
    if (flat_runtime_schedule(runtime, 64, 1, &turns) != 0 ||
        flat_runtime_event_pending(runtime, subscription) != 1)
        goto done;
    rc = 0;
done:
    if (runtime) {
        if (subscription) (void)flat_runtime_event_unsubscribe(runtime, subscription);
        core = flat_runtime_uibash_core(runtime);
        if (core && term_id) {
            (void)flat_uibash_terminal_release(core, term_id);
            (void)flat_uibash_term_exit(core, term_id);
        }
        if (flat_runtime_destroy(runtime) != 0) rc = 1;
    }
    return rc;
}

int main(void) {
    int master_fd = -1, slave_fd = -1, ready_pipe[2] = {-1, -1};
    int go_pipe[2] = {-1, -1}, status = 0;
    char *slave_name;
    char signal_byte;
    pid_t pid;

    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0)
        goto fail;
    slave_name = ptsname(master_fd);
    if (!slave_name) goto fail;
    slave_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (slave_fd < 0 || pipe(ready_pipe) != 0 || pipe(go_pipe) != 0) goto fail;

    pid = fork();
    if (pid < 0) goto fail;
    if (pid == 0) {
        int child_rc;
        close(ready_pipe[0]);
        close(go_pipe[1]);
        child_rc = child_test(slave_fd, ready_pipe[1], go_pipe[0]);
        _exit(child_rc == 0 ? 0 : 1);
    }

    close(ready_pipe[1]); ready_pipe[1] = -1;
    close(go_pipe[0]); go_pipe[0] = -1;
    if (read(ready_pipe[0], &signal_byte, 1) != 1 ||
        write(master_fd, "x", 1) != 1 || write(go_pipe[1], "G", 1) != 1)
        goto fail;
    close(ready_pipe[0]); ready_pipe[0] = -1;
    close(go_pipe[1]); go_pipe[1] = -1;
    close(slave_fd); slave_fd = -1;
    close(master_fd); master_fd = -1;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        goto fail;
    return 0;

fail:
    if (ready_pipe[0] >= 0) close(ready_pipe[0]);
    if (ready_pipe[1] >= 0) close(ready_pipe[1]);
    if (go_pipe[0] >= 0) close(go_pipe[0]);
    if (go_pipe[1] >= 0) close(go_pipe[1]);
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return 1;
}
