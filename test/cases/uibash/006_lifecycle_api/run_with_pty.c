#define _XOPEN_SOURCE 600
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#include <termios.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    int master_fd = -1, slave_fd = -1, check_fd = -1, status = 0;
    char *slave_name;
    struct termios original_termios, final_termios;
    char buffer[4096];
    char *output = NULL;
    size_t output_len = 0, output_capacity = 0;
    ssize_t count;
    pid_t pid;
    int child_status = 1;

    if (argc < 2) return 2;
    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) goto done;
    slave_name = ptsname(master_fd);
    if (!slave_name) goto done;
    slave_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (slave_fd < 0 || tcgetattr(slave_fd, &original_termios) != 0) goto done;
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
    while ((count = read(master_fd, buffer, sizeof(buffer))) > 0) {
        size_t keep = (size_t)count;
        if (output_len + keep > output_capacity) {
            size_t next = output_capacity ? output_capacity * 2 : 8192;
            char *grown;
            while (next < output_len + keep) next *= 2;
            grown = (char *)realloc(output, next);
            if (!grown) { free(output); output = NULL; output_len = 0; output_capacity = 0; break; }
            output = grown;
            output_capacity = next;
        }
        if (output) { memcpy(output + output_len, buffer, keep); output_len += keep; }
    }
    if (waitpid(pid, &status, 0) == pid && WIFEXITED(status)) child_status = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) child_status = 128 + WTERMSIG(status);
    check_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (check_fd < 0 || tcgetattr(check_fd, &final_termios) != 0 ||
        final_termios.c_iflag != original_termios.c_iflag ||
        final_termios.c_oflag != original_termios.c_oflag ||
        final_termios.c_cflag != original_termios.c_cflag ||
        final_termios.c_lflag != original_termios.c_lflag ||
        final_termios.c_cc[VMIN] != original_termios.c_cc[VMIN] ||
        final_termios.c_cc[VTIME] != original_termios.c_cc[VTIME]) {
        if (child_status == 0) {
            fprintf(stderr, "termios mismatch: iflag %lx/%lx oflag %lx/%lx cflag %lx/%lx lflag %lx/%lx vmin %u/%u vtime %u/%u\n",
                    (unsigned long)final_termios.c_iflag, (unsigned long)original_termios.c_iflag,
                    (unsigned long)final_termios.c_oflag, (unsigned long)original_termios.c_oflag,
                    (unsigned long)final_termios.c_cflag, (unsigned long)original_termios.c_cflag,
                    (unsigned long)final_termios.c_lflag, (unsigned long)original_termios.c_lflag,
                    (unsigned)final_termios.c_cc[VMIN], (unsigned)original_termios.c_cc[VMIN],
                    (unsigned)final_termios.c_cc[VTIME], (unsigned)original_termios.c_cc[VTIME]);
            child_status = 125;
        }
    }
    if (child_status != 0) {
        fprintf(stderr, "UIBASH PTY child/terminal cleanup failed (status=%d)\n", child_status);
        if (output && output_len) (void)fwrite(output, 1, output_len, stderr);
    }
done:
    free(output);
    if (check_fd >= 0) close(check_fd);
    if (slave_fd >= 0) close(slave_fd);
    if (master_fd >= 0) close(master_fd);
    return child_status;
}
