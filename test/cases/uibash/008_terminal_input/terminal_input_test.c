#define _XOPEN_SOURCE 600
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"

#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int child_test(int master_fd, int slave_fd) {
    FlatUibashCore *core = NULL;
    struct winsize size;
    unsigned char buffer[32];
    unsigned events = 0, rows = 0, columns = 0;
    size_t count = 0;
    uint32_t term_id = 0;
    int rc = 1;
    int stage = 0;

    stage = 1;
    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0) goto done;
    memset(&size, 0, sizeof(size));
    size.ws_row = 24;
    size.ws_col = 80;
    if (ioctl(master_fd, TIOCSWINSZ, &size) != 0) goto done;

    core = flat_uibash_core_create();
    if (!core || flat_uibash_term_create(core, &term_id) != 0) goto done;
    if (flat_uibash_terminal_acquire(core, term_id) != 0) goto done;

    /* A timeout is a successful empty poll. */
    stage = 2;
    if (flat_uibash_terminal_poll(core, term_id, 0, buffer, sizeof(buffer),
                                  &count, &events, &rows, &columns) != 0 ||
        count != 0 || events != 0) goto done;

    /* Bytes are delivered unchanged; this layer does not decode keys. */
    stage = 3;
    if (write(master_fd, "a", 1) != 1) goto done;
    if (flat_uibash_terminal_poll(core, term_id, 100, buffer, sizeof(buffer),
                                  &count, &events, &rows, &columns) != 0 ||
        !(events & FLAT_UIBASH_INPUT_DATA) || count != 1 || buffer[0] != 'a') goto done;

    /* Fragmented input remains separate across poll calls. */
    stage = 4;
    if (write(master_fd, "bc", 2) != 2) goto done;
    if (flat_uibash_terminal_poll(core, term_id, 100, buffer, sizeof(buffer),
                                  &count, &events, &rows, &columns) != 0 ||
        !(events & FLAT_UIBASH_INPUT_DATA) || count != 2 ||
        buffer[0] != 'b' || buffer[1] != 'c') goto done;

    /* Resize is detected independently from input bytes. */
    stage = 5;
    size.ws_row = 31;
    size.ws_col = 101;
    if (ioctl(master_fd, TIOCSWINSZ, &size) != 0) goto done;
    if (flat_uibash_terminal_poll(core, term_id, 0, buffer, sizeof(buffer),
                                  &count, &events, &rows, &columns) != 0 ||
        !(events & FLAT_UIBASH_INPUT_RESIZE) || rows != 31 || columns != 101 || count != 0)
        goto done;

    /* Closing the PTY master is reported as EOF. */
    stage = 6;
    close(master_fd);
    master_fd = -1;
    { int poll_status = flat_uibash_terminal_poll(core, term_id, 100, buffer, sizeof(buffer),
                                  &count, &events, &rows, &columns);
      if (poll_status != 0 || !(events & FLAT_UIBASH_INPUT_EOF)) {
          fprintf(stderr, "EOF poll status=%d events=%u count=%lu\n", poll_status, events, (unsigned long)count);
          goto done;
      }
    }

    stage = 7;
    if (flat_uibash_terminal_release(core, term_id) != 1) goto done;
    rc = 0;
done:
    if (rc != 0) fprintf(stderr, "terminal input test failed at stage %d\n", stage);
    if (core) {
        (void)flat_uibash_terminal_release_core(core);
        flat_uibash_core_destroy(core);
    }
    if (master_fd >= 0) close(master_fd);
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
        int child_rc = child_test(master_fd, slave_fd);
        close(slave_fd);
        _exit(child_rc == 0 ? 0 : 1);
    }
    close(master_fd);
    master_fd = -1;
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
