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
#include <unistd.h>

int main(int argc, char **argv) {
    int master_fd = -1, slave_fd = -1, status = 0;
    int sent_navigation = 0, sent_quit = 0;
    char *slave_name;
    struct winsize size;
    struct pollfd pfd;
    char output[16384];
    char *menu_text;
    size_t output_len = 0;
    pid_t pid;
    int child_status = 1;
    if (argc < 2) return 2;
    output[0] = '\0';
    master_fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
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
    pfd.fd = master_fd;
    pfd.events = POLLIN | POLLHUP;
    while (output_len < sizeof output - 1u) {
        int poll_rc = poll(&pfd, 1, 5000);
        ssize_t count;
        if (poll_rc < 0 && errno == EINTR) continue;
        if (poll_rc <= 0) break;
        count = read(master_fd, output + output_len, sizeof output - output_len - 1u);
        if (count > 0) {
            output_len += (size_t)count;
            output[output_len] = '\0';
            if (!sent_navigation && strstr(output, "Menu: Alpha / Beta / Gamma")) {
                static const char navigation[] = "ssw\r";
                size_t offset = 0;
                while (offset < sizeof navigation - 1u) {
                    ssize_t written = write(master_fd, navigation + offset,
                                            sizeof navigation - 1u - offset);
                    if (written > 0) offset += (size_t)written;
                    else if (written < 0 && errno == EINTR) continue;
                    else break;
                }
                if (offset != sizeof navigation - 1u) break;
                sent_navigation = 1;
            }
            if (sent_navigation && !sent_quit && strstr(output, "Chosen: Beta")) {
                if (write(master_fd, "q", 1) != 1) break;
                sent_quit = 1;
            }
            if (sent_quit && strstr(output, "Goodbye")) break;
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
    menu_text = strstr(output, "Menu: Alpha / Beta / Gamma");
    if (child_status != 0 || !sent_navigation || !sent_quit ||
        !menu_text || !strstr(menu_text, "\r\n") ||
        !strstr(output, "Selection: Gamma") ||
        !strstr(output, "Selection: Beta") ||
        !strstr(output, "Chosen: Beta") || !strstr(output, "Goodbye")) {
        fprintf(stderr,
                "UIBASH menu PTY test failed: child=%d navigation=%d quit=%d output=%s\n",
                child_status, sent_navigation, sent_quit, output);
        child_status = 1;
    }
done:
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return child_status;
}
