#define _XOPEN_SOURCE 600
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int child_test(int slave_fd) {
    FlatUibashCore *core_a = NULL, *core_b = NULL;
    struct termios original, active, restored;
    uint32_t id_a = 0, id_b = 0;
    int rc = 1;

    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0) goto done;
    if (tcgetattr(STDIN_FILENO, &original) != 0) goto done;
    core_a = flat_uibash_core_create();
    core_b = flat_uibash_core_create();
    if (!core_a || !core_b) goto done;
    if (flat_uibash_term_create(core_a, &id_a) != 0 ||
        flat_uibash_term_create(core_b, &id_b) != 0) goto done;
    if (flat_uibash_terminal_acquire(core_a, id_a) != 0) goto done;
    if (tcgetattr(STDIN_FILENO, &active) != 0) goto done;
    if ((active.c_lflag & (ICANON | ECHO)) != 0) goto done;
    if (flat_uibash_terminal_acquire(core_b, id_b) == 0) goto done;
    if (flat_uibash_terminal_release(core_a, id_a) != 1) goto done;
    if (tcgetattr(STDIN_FILENO, &restored) != 0) goto done;
    if (restored.c_lflag != original.c_lflag || restored.c_iflag != original.c_iflag ||
        restored.c_oflag != original.c_oflag || restored.c_cflag != original.c_cflag ||
        restored.c_cc[VMIN] != original.c_cc[VMIN] ||
        restored.c_cc[VTIME] != original.c_cc[VTIME]) goto done;
    if (flat_uibash_terminal_release(core_a, id_a) != 0) goto done;
    rc = 0;
done:
    if (core_a) {
        (void)flat_uibash_terminal_release_core(core_a);
        flat_uibash_core_destroy(core_a);
    }
    if (core_b) {
        (void)flat_uibash_terminal_release_core(core_b);
        flat_uibash_core_destroy(core_b);
    }
    return rc;
}

int main(void) {
    int master_fd = -1, slave_fd = -1, status = 0;
    char *slave_name;
    pid_t pid;

    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) goto fail;
    slave_name = ptsname(master_fd);
    if (!slave_name) goto fail;
    slave_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (slave_fd < 0) goto fail;
    pid = fork();
    if (pid < 0) goto fail;
    if (pid == 0) {
        int child_rc = child_test(slave_fd);
        _exit(child_rc == 0 ? 0 : 1);
    }
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        goto fail;
    close(slave_fd);
    close(master_fd);
    return 0;
fail:
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return 1;
}
