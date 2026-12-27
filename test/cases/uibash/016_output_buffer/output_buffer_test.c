#define _XOPEN_SOURCE 600
#include "flat_uibash_core.h"
#include "flat_uibash_output.h"
#include "flat_uibash_terminal.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int child_run(int slave_fd, int ready_fd, int go_fd) {
    FlatUibashCore *core = NULL;
    uint32_t term_id = 0;
    size_t written = 0;
    int original_flags = -1;
    char signal_byte = 'R';
    int rc = 1;
    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0)
        goto done;
    original_flags = fcntl(STDIN_FILENO, F_GETFL);
    core = flat_uibash_core_create();
    if (original_flags < 0 || !core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_uibash_terminal_acquire(core, term_id) != 0 ||
        !(fcntl(STDIN_FILENO, F_GETFL) & O_NONBLOCK) ||
        flat_uibash_term_enter(core, term_id) != 0)
        goto done;
    if (flat_uibash_output_append(core, term_id, "hello", 5) != 0 ||
        flat_uibash_output_append(core, term_id, " ", 1) != 0 ||
        flat_uibash_output_append(core, term_id, "world", 5) != 0 ||
        flat_uibash_output_pending(core, term_id) != 11)
        goto done;
    if (write(ready_fd, &signal_byte, 1) != 1 || read(go_fd, &signal_byte, 1) != 1)
        goto done;
    if (flat_uibash_output_flush(core, term_id, &written) != 0 || written != 11 ||
        flat_uibash_output_pending(core, term_id) != 0)
        goto done;
    /* The queue is bounded and rejects overflow without losing queued bytes. */
    {
        char *large = (char *)malloc(1024u * 1024u);
        if (!large) goto done;
        memset(large, 'x', 1024u * 1024u);
        if (flat_uibash_output_append(core, term_id, large, 1024u * 1024u) != 0 ||
            flat_uibash_output_append(core, term_id, "x", 1) != -2 ||
            flat_uibash_output_pending(core, term_id) != 1024u * 1024u) {
            free(large);
            goto done;
        }
        free(large);
    }
    rc = 0;
done:
    if (core) {
        if (term_id) {
            (void)flat_uibash_terminal_release(core, term_id);
            if (fcntl(STDIN_FILENO, F_GETFL) != original_flags) rc = 1;
            (void)flat_uibash_term_exit(core, term_id);
            (void)flat_uibash_term_destroy(core, term_id);
        }
        flat_uibash_core_destroy(core);
    }
    return rc;
}

int main(void) {
    int master_fd = -1, slave_fd = -1, ready[2] = {-1, -1}, go[2] = {-1, -1};
    char *slave_name;
    char signal_byte, output[16];
    ssize_t got;
    pid_t pid;
    int status = 0;
    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) goto fail;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0 ||
        pipe(ready) != 0 || pipe(go) != 0) goto fail;
    pid = fork();
    if (pid < 0) goto fail;
    if (pid == 0) {
        int child_rc;
        close(ready[0]); close(go[1]);
        child_rc = child_run(slave_fd, ready[1], go[0]);
        _exit(child_rc == 0 ? 0 : 1);
    }
    close(ready[1]); ready[1] = -1;
    close(go[0]); go[0] = -1;
    if (read(ready[0], &signal_byte, 1) != 1 || write(go[1], "G", 1) != 1) goto fail;
    close(ready[0]); ready[0] = -1;
    close(go[1]); go[1] = -1;
    got = read(master_fd, output, sizeof(output));
    if (got != 11 || memcmp(output, "hello world", 11) != 0) goto fail;
    close(slave_fd); slave_fd = -1;
    close(master_fd); master_fd = -1;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        goto fail;
    return 0;
fail:
    if (ready[0] >= 0) close(ready[0]);
    if (ready[1] >= 0) close(ready[1]);
    if (go[0] >= 0) close(go[0]);
    if (go[1] >= 0) close(go[1]);
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return 1;
}
