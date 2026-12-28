#define _XOPEN_SOURCE 600
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static const unsigned char expected[] =
    "\033[31m"
    "\033[48;5;196m"
    "\033[38;2;1;2;3m"
    "\033[31m\033[48;2;4;5;6m"
    "\033[1;4m"
    "\033[24m"
    "\033[22;23;24;25;27;28;29m"
    "\033[39m"
    "\033[49m"
    "\033[39;49m"
    "\033[0m";

int main(int argc, char **argv) {
    int master_fd = -1, slave_fd = -1, status = 0;
    char *slave_name;
    struct winsize size;
    unsigned char output[4096];
    size_t output_len = 0;
    ssize_t count;
    pid_t pid;
    int child_status = 1;
    if (argc < 2) return 2;
    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0)
        goto done;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0)
        goto done;
    memset(&size, 0, sizeof size);
    size.ws_row = 24;
    size.ws_col = 80;
    if (ioctl(slave_fd, TIOCSWINSZ, &size) != 0) goto done;
    pid = fork();
    if (pid < 0) goto done;
    if (pid == 0) {
        close(master_fd);
        if (dup2(slave_fd, STDIN_FILENO) < 0 ||
            dup2(slave_fd, STDOUT_FILENO) < 0 ||
            dup2(slave_fd, STDERR_FILENO) < 0) _exit(126);
        close(slave_fd);
        execvp(argv[1], &argv[1]);
        _exit(127);
    }
    close(slave_fd);
    slave_fd = -1;
    for (;;) {
        count = read(master_fd, output + output_len, sizeof output - output_len);
        if (count > 0) {
            output_len += (size_t)count;
            if (output_len == sizeof output) break;
            continue;
        }
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && (errno == EIO || errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (count == 0) break;
        goto wait_child;
    }
wait_child:
    if (waitpid(pid, &status, 0) == pid && WIFEXITED(status)) child_status = WEXITSTATUS(status);
    if (child_status != 0 || output_len != sizeof expected - 1u ||
        memcmp(output, expected, sizeof expected - 1u) != 0) {
        size_t i;
        fprintf(stderr, "UIBASH colors/styles output mismatch: child=%d bytes=%lu expected=%lu\n",
                child_status, (unsigned long)output_len,
                (unsigned long)(sizeof expected - 1u));
        for (i = 0; i < output_len; ++i) fprintf(stderr, "%02x", output[i]);
        fputc('\n', stderr);
        child_status = 1;
    }
done:
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return child_status;
}
