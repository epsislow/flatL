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

static int contains(const unsigned char *data, size_t length, const char *needle) {
    size_t n = strlen(needle), i;
    if (n > length) return 0;
    for (i = 0; i + n <= length; ++i)
        if (memcmp(data + i, needle, n) == 0) return 1;
    return 0;
}

int main(int argc, char **argv) {
    int master_fd = -1, slave_fd = -1, status = 0, child_status = 1;
    char *slave_name;
    struct winsize size;
    unsigned char output[8192];
    size_t output_len = 0;
    ssize_t count;
    pid_t pid;
    static const char reset[] = "\033[0m";
    if (argc < 2) return 2;
    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0)
        goto done;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0)
        goto done;
    memset(&size, 0, sizeof size);
    size.ws_row = 30;
    size.ws_col = 100;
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
    if (child_status != 0 ||
        !contains(output, output_len, "UIBASH v44 - ANSI colors and styles demo") ||
        !contains(output, output_len, "RGB foreground + RGB background") ||
        !contains(output, output_len, "256-color palette foreground/background") ||
        !contains(output, output_len, "bold") ||
        output_len < sizeof reset - 1u ||
        memcmp(output + output_len - (sizeof reset - 1u), reset, sizeof reset - 1u) != 0) {
        fprintf(stderr, "UIBASH visual demo failed: child=%d bytes=%lu reset_at_end=%d\n",
                child_status, (unsigned long)output_len,
                output_len >= sizeof reset - 1u &&
                memcmp(output + output_len - (sizeof reset - 1u), reset, sizeof reset - 1u) == 0);
        child_status = 1;
    }
done:
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return child_status;
}
