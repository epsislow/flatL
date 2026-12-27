#define _XOPEN_SOURCE 600
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int same_termios(const struct termios *a, const struct termios *b) {
    return a->c_iflag == b->c_iflag && a->c_oflag == b->c_oflag &&
           a->c_cflag == b->c_cflag && a->c_lflag == b->c_lflag &&
           memcmp(a->c_cc, b->c_cc, sizeof a->c_cc) == 0;
}

static int send_byte(int fd, char byte) {
    ssize_t n;
    do { n = write(fd, &byte, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}

int main(int argc, char **argv) {
    int master_fd = -1, slave_fd = -1, check_fd = -1, status = 0;
    int sent_d = 0, sent_q = 0, child_status = 1;
    char *slave_name;
    struct winsize size;
    struct termios original_termios, final_termios;
    struct pollfd pfd;
    char output[16384];
    size_t output_len = 0;
    pid_t pid;

    if (argc < 2) return 2;
    output[0] = '\0';
    master_fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0)
        goto done;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0 ||
        tcgetattr(slave_fd, &original_termios) != 0)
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
    pfd.fd = master_fd;
    pfd.events = POLLIN | POLLHUP;

    while (output_len < sizeof output - 1u) {
        int poll_rc = poll(&pfd, 1, 5000);
        ssize_t count;
        if (poll_rc < 0 && errno == EINTR) continue;
        if (poll_rc <= 0) break;
        count = read(master_fd, output + output_len,
                     sizeof output - output_len - 1u);
        if (count > 0) {
            output_len += (size_t)count;
            output[output_len] = '\0';
            if (!sent_d && strstr(output, "Ready: press d")) {
                if (send_byte(master_fd, 'd') != 0) break;
                sent_d = 1;
            }
            if (sent_d && !sent_q && strstr(output, "Draw-start")) {
                if (send_byte(master_fd, 'q') != 0) break;
                sent_q = 1;
            }
            if (sent_q && strstr(output, "Goodbye")) break;
            continue;
        }
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        break;
    }

    close(master_fd);
    master_fd = -1;
    if (waitpid(pid, &status, 0) == pid && WIFEXITED(status))
        child_status = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        child_status = 128 + WTERMSIG(status);

    check_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (check_fd < 0 || tcgetattr(check_fd, &final_termios) != 0 ||
        !same_termios(&original_termios, &final_termios)) {
        fprintf(stderr, "UIBASH input/draw PTY test: terminal settings were not restored\n");
        child_status = 1;
    }

    if (child_status != 0 || !sent_d || !sent_q ||
        !strstr(output, "Draw-start") || !strstr(output, "Key-q") ||
        !strstr(output, "Draw-finish") || !strstr(output, "Goodbye") ||
        !(strstr(output, "Key-q") < strstr(output, "Draw-finish"))) {
        fprintf(stderr,
                "UIBASH input-during-draw failed: child=%d d=%d q=%d output=%s\n",
                child_status, sent_d, sent_q, output);
        child_status = 1;
    }

done:
    if (check_fd >= 0) close(check_fd);
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return child_status;
}
