#define _POSIX_C_SOURCE 200809L

#include "flat_port.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* MinGW exposes MSVC-style _mkdir (one arg); POSIX has mkdir(path, mode). */
#if defined(__MINGW32__)
#include <direct.h>
#endif

/* MinGW-w64 (MSYS2 UCRT64, etc.) has popen/pclose but no <sys/wait.h>. */
#if defined(__MINGW32__)
#ifndef WIFEXITED
#define WIFEXITED(st) (((st) & 0xFF) == 0)
#endif
#ifndef WEXITSTATUS
#define WEXITSTATUS(st) (((st) >> 8) & 0xFF)
#endif
#else
#include <sys/wait.h>
#endif

#if !defined(__MINGW32__) &&                                                                  \
    (defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
     defined(__OpenBSD__) || defined(__ANDROID__))
#define FLAT_PORT_HAVE_FORKPTY 1
#include <fcntl.h>
#include <pty.h>
#endif

#define TEMP_SUFFIX "flatl_caseXXXXXX"

static int decode_shell_wait_status(int st, int *exit_code) {
#ifdef __MINGW32__
    if ((unsigned)st <= 0xFFu) {
        *exit_code = st;
    } else if (WIFEXITED(st)) {
        *exit_code = WEXITSTATUS(st);
    } else {
        *exit_code = 1;
    }
#else
    if (WIFEXITED(st)) {
        *exit_code = WEXITSTATUS(st);
    } else if (WIFSIGNALED(st)) {
        *exit_code = -WTERMSIG(st);
    } else {
        *exit_code = -1;
    }
#endif
    return 0;
}

static int port_mkdir(const char *path, int mode) {
#ifdef __MINGW32__
    (void)mode;
    if (_mkdir(path) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
#else
    if (mkdir(path, (mode_t)mode) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
#endif
}

static int dir_writable(const char *dir) {
    return dir && dir[0] != '\0' && access(dir, W_OK) == 0;
}

int flat_port_temp_parent(char *parent, size_t parent_sz, const char *repo_root) {
    const char *env;
    char derived[FLAT_PORT_PATH_MAX];

    env = getenv("TMPDIR");
    if (dir_writable(env)) {
        snprintf(parent, parent_sz, "%s", env);
        return 0;
    }
    env = getenv("TMP");
    if (dir_writable(env)) {
        snprintf(parent, parent_sz, "%s", env);
        return 0;
    }
    env = getenv("TEMP");
    if (dir_writable(env)) {
        snprintf(parent, parent_sz, "%s", env);
        return 0;
    }
    env = getenv("PREFIX");
    if (env && env[0] != '\0') {
        snprintf(derived, sizeof derived, "%s/tmp", env);
        if (dir_writable(derived)) {
            snprintf(parent, parent_sz, "%s", derived);
            return 0;
        }
    }
    env = getenv("HOME");
    if (env && env[0] != '\0') {
        snprintf(derived, sizeof derived, "%s/tmp", env);
        if (dir_writable(derived)) {
            snprintf(parent, parent_sz, "%s", derived);
            return 0;
        }
    }
    if (dir_writable("/tmp")) {
        snprintf(parent, parent_sz, "/tmp");
        return 0;
    }
    if (repo_root && repo_root[0] != '\0') {
        snprintf(derived, sizeof derived, "%s/.flatl_run_tmp", repo_root);
        if (port_mkdir(derived, 0700) != 0) {
            return -1;
        }
        if (dir_writable(derived)) {
            snprintf(parent, parent_sz, "%s", derived);
            return 0;
        }
    }
    return -1;
}

int flat_port_path_exists(const char *path) {
    return path && access(path, F_OK) == 0;
}

int flat_port_dir_writable(const char *dir) {
    return dir_writable(dir);
}

int flat_port_getcwd(char *buf, size_t buf_size) {
    if (!buf || buf_size == 0) {
        return -1;
    }
    return getcwd(buf, buf_size) ? 0 : -1;
}

int flat_port_path_is_root(const char *path) {
    return path && (strcmp(path, "/") == 0);
}

int flat_port_mkdir(const char *path, int mode) {
    if (!path) {
        return -1;
    }
    return port_mkdir(path, mode);
}

int flat_port_make_temp_dir(char *out, size_t out_size, const char *repo_root) {
    char parent[FLAT_PORT_PATH_MAX];
    size_t need;

    if (!out || out_size == 0) {
        return -1;
    }
    if (flat_port_temp_parent(parent, sizeof parent, repo_root) != 0) {
        return -1;
    }
    need = strlen(parent) + 1 + strlen(TEMP_SUFFIX) + 1;
    if (need > out_size) {
        return -1;
    }
    if (snprintf(out, out_size, "%s/" TEMP_SUFFIX, parent) >= (int)out_size) {
        return -1;
    }
    if (!mkdtemp(out)) {
        return -1;
    }
    return 0;
}

int flat_port_make_temp_fb_path(char *out, size_t out_size, const char *repo_root) {
    char parent[FLAT_PORT_PATH_MAX];

    if (!out || out_size == 0) {
        return -1;
    }
    if (flat_port_temp_parent(parent, sizeof parent, repo_root) != 0) {
        return -1;
    }
    if (snprintf(out, out_size, "%s/flatl_%ld_%ld.fb", parent, (long)getpid(),
                 (long)time(NULL)) >= (int)out_size) {
        return -1;
    }
    return 0;
}

static void capture_tail_append(char *dst, size_t capacity, size_t *used,
                                const char *src, size_t length) {
    size_t drop;
    if (!dst || !used || capacity == 0 || !src || length == 0) return;
    if (length >= capacity) {
        memcpy(dst, src + length - capacity, capacity);
        *used = capacity;
    } else {
        if (*used + length > capacity) {
            drop = *used + length - capacity;
            memmove(dst, dst + drop, *used - drop);
            *used -= drop;
        }
        memcpy(dst + *used, src, length);
        *used += length;
    }
}

#ifdef FLAT_PORT_HAVE_FORKPTY
static int shell_capture_forkpty(const char *shell_cmd, int *exit_code, char *out_buf,
                                 int out_buf_size, int live_output) {
    int master = -1;
    pid_t pid;
    char chunk[1024];
    int status = 0;
    ssize_t nread;

    pid = forkpty(&master, NULL, NULL, NULL);
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", shell_cmd, (char *)NULL);
        _exit(127);
    }
    if (master < 0) {
        (void)waitpid(pid, &status, 0);
        return -1;
    }
    if (out_buf && out_buf_size > 0) {
        size_t used = 0;
        size_t capacity = (size_t)out_buf_size - 1;
        out_buf[0] = '\0';
        for (;;) {
            nread = read(master, chunk, sizeof chunk);
            if (nread > 0) {
                size_t n = (size_t)nread;
                capture_tail_append(out_buf, capacity, &used, chunk, n);
                out_buf[used] = '\0';
                if (live_output) {
                    (void)fwrite(chunk, 1, n, stdout);
                    fflush(stdout);
                }
                continue;
            }
            /* Linux PTY masters report EIO when the slave closes after the
             * child exits. Treat it as EOF, not as a capture failure. */
            if (nread == 0 || (nread < 0 && errno == EIO)) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            close(master);
            (void)waitpid(pid, &status, 0);
            return -1;
        }
    } else {
        for (;;) {
            nread = read(master, chunk, sizeof chunk);
            if (nread > 0) {
                continue;
            }
            /* Linux PTY masters report EIO when the slave closes after the
             * child exits. Treat it as EOF, not as a capture failure. */
            if (nread == 0 || (nread < 0 && errno == EIO)) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            close(master);
            (void)waitpid(pid, &status, 0);
            return -1;
        }
    }
    close(master);
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    decode_shell_wait_status(status, exit_code);
    return 0;
}
#endif

int flat_port_shell_capture(const char *cmd, int *exit_code, char *out_buf, int out_buf_size,
                            int live_output) {
    char shell_cmd[16384];
    FILE *fp;

    if (!cmd || !exit_code) {
        return -1;
    }
    /* Group the complete command list so stderr from an earlier failed stage
     * in an `&&` chain is captured too (not only stderr from the last command). */
    if (snprintf(shell_cmd, sizeof shell_cmd, "( %s ) 2>&1", cmd) >= (int)sizeof shell_cmd) {
        return -1;
    }
#ifdef FLAT_PORT_HAVE_FORKPTY
    if (live_output) {
        return shell_capture_forkpty(shell_cmd, exit_code, out_buf, out_buf_size, live_output);
    }
#endif
    fp = popen(shell_cmd, "r");
    if (!fp) {
        return -1;
    }
    if (live_output) {
        (void)setvbuf(fp, NULL, _IONBF, 0);
    }
    if (out_buf && out_buf_size > 0) {
        char chunk[1024];
        size_t used = 0;
        size_t capacity = (size_t)out_buf_size - 1;
        out_buf[0] = '\0';
        while (capacity > 0) {
            size_t n = fread(chunk, 1, sizeof chunk, fp);
            if (n > 0) {
                capture_tail_append(out_buf, capacity, &used, chunk, n);
                out_buf[used] = '\0';
                if (live_output) {
                    (void)fwrite(chunk, 1, n, stdout);
                    fflush(stdout);
                }
            }
            if (n < sizeof chunk) {
                if (feof(fp)) break;
                if (ferror(fp)) break;
            }
        }
    } else {
        while (fgetc(fp) != EOF) {
        }
    }
    {
        int st = pclose(fp);
        if (st == -1) {
            return -1;
        }
        decode_shell_wait_status(st, exit_code);
    }
    return 0;
}

void flat_port_path_to_native(char *path) {
    (void)path;
}

void flat_port_stdio_setup(void) {
}

void flat_port_prepare_shell_cmd(char *cmd, size_t cmd_cap) {
    (void)cmd;
    (void)cmd_cap;
}

static int resolve_cmd_on_path(const char *which_cmd, char *out, size_t out_size) {
    int code = 1;
    char buf[FLAT_PORT_PATH_MAX];
    char *nl;

    if (!which_cmd || !out || out_size == 0) {
        return -1;
    }
    out[0] = '\0';
    if (flat_port_shell_capture(which_cmd, &code, buf, (int)sizeof buf, 0) != 0 || code != 0 ||
        !buf[0]) {
        return -1;
    }
    nl = strchr(buf, '\n');
    if (nl) {
        *nl = '\0';
    }
    if (snprintf(out, out_size, "%s", buf) >= (int)out_size) {
        return -1;
    }
    return 0;
}

int flat_port_resolve_node(char *out, size_t out_size) {
    return resolve_cmd_on_path("command -v node 2>/dev/null", out, out_size);
}

int flat_port_resolve_python(char *out, size_t out_size) {
    if (resolve_cmd_on_path("command -v python3 2>/dev/null", out, out_size) == 0) {
        return 0;
    }
    return resolve_cmd_on_path("command -v python 2>/dev/null", out, out_size);
}

int flat_port_scan_dir(const char *dir_path, FlatPortDirFn fn, void *ctx) {
    DIR *d;
    struct dirent *de;

    if (!dir_path || !fn) {
        return -1;
    }
    d = opendir(dir_path);
    if (!d) {
        return -1;
    }
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.' &&
            (de->d_name[1] == '\0' || (de->d_name[1] == '.' && de->d_name[2] == '\0'))) {
            continue;
        }
        if (fn(de->d_name, ctx) != 0) {
            closedir(d);
            return 0;
        }
    }
    closedir(d);
    return 0;
}
