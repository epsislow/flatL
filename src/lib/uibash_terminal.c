#include "flat_uibash_terminal.h"

#include "flat_sync.h"

#include <stddef.h>

#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD) && !defined(__EMSCRIPTEN__)
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct FlatUibashTerminalLease {
    FlatUibashCore *core;
    uint32_t term_id;
    struct termios original;
    int terminal_fd;
    int original_file_flags;
    unsigned rows;
    unsigned columns;
    unsigned long generation;
    int active;
} FlatUibashTerminalLease;

static FlatMutex uibash_terminal_mutex = FLAT_MUTEX_INITIALIZER;
static FlatUibashTerminalLease uibash_terminal_lease = { NULL, 0, { 0 }, -1, 0, 0, 0, 0, 0 };
static unsigned long uibash_terminal_generation = 0;

static void uibash_terminal_dimensions(int fd, unsigned *rows, unsigned *columns) {
    struct winsize size;
    *rows = 0;
    *columns = 0;
#ifdef TIOCGWINSZ
    if (ioctl(fd, TIOCGWINSZ, &size) == 0) {
        *rows = (unsigned)size.ws_row;
        *columns = (unsigned)size.ws_col;
    }
#else
    (void)fd;
#endif
}

static int uibash_terminal_restore(void) {
    static const char reset_sequence[] = "\033[0m";
    size_t reset_offset = 0;
    int term_rc, term_errno = 0;
    int flags_rc;

    /* SGR state belongs to the terminal, not to the FlatL process. Always
     * restore default foreground/background and text attributes before the
     * terminal lease is released, including runtime/destroy cleanup paths. */
    while (reset_offset < sizeof reset_sequence - 1u) {
        ssize_t written = write(uibash_terminal_lease.terminal_fd,
                                reset_sequence + reset_offset,
                                sizeof reset_sequence - 1u - reset_offset);
        if (written > 0) {
            reset_offset += (size_t)written;
            continue;
        }
        if (written < 0 && errno == EINTR) continue;
        break; /* Terminal restoration must still proceed if output is gone. */
    }

    term_rc = tcsetattr(uibash_terminal_lease.terminal_fd, TCSANOW,
                        &uibash_terminal_lease.original);
    if (term_rc != 0) term_errno = errno;
    flags_rc = fcntl(uibash_terminal_lease.terminal_fd, F_SETFL,
                     uibash_terminal_lease.original_file_flags);
    /* A PTY whose master has closed is no longer restorable. Treat its
     * vanished termios state as released, but still restore shared file flags. */
    if (term_rc != 0 && term_errno != EIO && term_errno != ENOTTY) return -1;
    return flags_rc == 0 ? 0 : -1;
}

static void uibash_terminal_clear_lease(void) {
    if (uibash_terminal_lease.terminal_fd >= 0)
        close(uibash_terminal_lease.terminal_fd);
    uibash_terminal_lease.terminal_fd = -1;
    uibash_terminal_lease.original_file_flags = 0;
    uibash_terminal_lease.core = NULL;
    uibash_terminal_lease.term_id = 0;
    uibash_terminal_lease.rows = 0;
    uibash_terminal_lease.columns = 0;
    uibash_terminal_lease.generation = 0;
    uibash_terminal_lease.active = 0;
}

int flat_uibash_terminal_acquire(FlatUibashCore *core, uint32_t term_id) {
    struct termios raw, output_termios;
    struct stat input_stat, output_stat;
    int terminal_fd = -1;
    int original_file_flags = -1;
    int flags_changed = 0;
    int rc = -1;
    if (!core || term_id == 0) return -1;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (uibash_terminal_lease.active || !isatty(STDIN_FILENO) ||
        !isatty(STDOUT_FILENO) || fstat(STDIN_FILENO, &input_stat) != 0 ||
        fstat(STDOUT_FILENO, &output_stat) != 0 ||
        input_stat.st_rdev != output_stat.st_rdev) {
        goto done;
    }
    terminal_fd = dup(STDIN_FILENO);
    if (terminal_fd < 0) goto done;
    original_file_flags = fcntl(terminal_fd, F_GETFL);
    if (original_file_flags < 0 ||
        fcntl(terminal_fd, F_SETFL, original_file_flags | O_NONBLOCK) != 0)
        goto done;
    flags_changed = 1;
    if (tcgetattr(terminal_fd, &uibash_terminal_lease.original) != 0 ||
        tcgetattr(STDOUT_FILENO, &output_termios) != 0) {
        goto done;
    }
    raw = uibash_terminal_lease.original;
    raw.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    /* Keep terminal output processing enabled. In particular, ONLCR must
     * translate FlatL's '\n' output into the terminal's CRLF line break;
     * disabling OPOST makes every subsequent line start at the old column. */
    raw.c_oflag |= (tcflag_t)OPOST;
#ifdef ONLCR
    raw.c_oflag |= (tcflag_t)ONLCR;
#endif
    raw.c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= (tcflag_t)~(CSIZE | PARENB);
    raw.c_cflag |= (tcflag_t)CS8;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(terminal_fd, TCSANOW, &raw) != 0) goto done;
    uibash_terminal_dimensions(terminal_fd, &uibash_terminal_lease.rows,
                               &uibash_terminal_lease.columns);
    uibash_terminal_lease.core = core;
    uibash_terminal_lease.term_id = term_id;
    uibash_terminal_lease.terminal_fd = terminal_fd;
    uibash_terminal_lease.original_file_flags = original_file_flags;
    uibash_terminal_lease.generation = ++uibash_terminal_generation;
    if (uibash_terminal_lease.generation == 0)
        uibash_terminal_lease.generation = ++uibash_terminal_generation;
    uibash_terminal_lease.active = 1;
    terminal_fd = -1;
    flags_changed = 0;
    rc = 0;
done:
    if (terminal_fd >= 0) {
        if (flags_changed) (void)fcntl(terminal_fd, F_SETFL, original_file_flags);
        close(terminal_fd);
    }
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_release(FlatUibashCore *core, uint32_t term_id) {
    int rc = 0;
    if (!core || term_id == 0) return -1;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (uibash_terminal_lease.active && uibash_terminal_lease.core == core &&
        uibash_terminal_lease.term_id == term_id) {
        if (uibash_terminal_restore() != 0) {
            rc = -1;
        } else {
            uibash_terminal_clear_lease();
            rc = 1;
        }
    }
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_active(FlatUibashCore *core, uint32_t *out_term_id) {
    int active = 0;
    if (!core || !out_term_id) return -1;
    *out_term_id = 0;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (uibash_terminal_lease.active && uibash_terminal_lease.core == core) {
        *out_term_id = uibash_terminal_lease.term_id;
        active = 1;
    }
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    return active;
}

int flat_uibash_terminal_release_core(FlatUibashCore *core) {
    int rc = 0;
    if (!core) return -1;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (uibash_terminal_lease.active && uibash_terminal_lease.core == core) {
        if (uibash_terminal_restore() != 0) {
            rc = -1;
        } else {
            uibash_terminal_clear_lease();
        }
    }
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_get_size(FlatUibashCore *core, uint32_t term_id,
                                  unsigned *out_rows, unsigned *out_columns) {
    int rc = -1;
    if (!core || !term_id || !out_rows || !out_columns) return -1;
    *out_rows = 0;
    *out_columns = 0;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (uibash_terminal_lease.active && uibash_terminal_lease.core == core &&
        uibash_terminal_lease.term_id == term_id) {
        *out_rows = uibash_terminal_lease.rows;
        *out_columns = uibash_terminal_lease.columns;
        rc = (*out_rows && *out_columns) ? 1 : 0;
    }
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_write(FlatUibashCore *core, uint32_t term_id,
                               const void *bytes, size_t length, size_t *out_written) {
    struct pollfd descriptor;
    int fd, poll_rc, rc = 0;
    ssize_t written;
    size_t chunk;
    if (!core || !term_id || (!bytes && length) || !out_written) return -1;
    *out_written = 0;
    if (!length) return 0;
    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (!uibash_terminal_lease.active || uibash_terminal_lease.core != core ||
        uibash_terminal_lease.term_id != term_id) {
        (void)flat_mutex_unlock(&uibash_terminal_mutex);
        return -1;
    }
    fd = dup(uibash_terminal_lease.terminal_fd);
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    if (fd < 0) return -1;
    descriptor.fd = fd;
    descriptor.events = POLLOUT;
    descriptor.revents = 0;
    do { poll_rc = poll(&descriptor, 1, 0); } while (poll_rc < 0 && errno == EINTR);
    if (poll_rc < 0 || (poll_rc > 0 && (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))) {
        rc = -1;
        goto done;
    }
    if (poll_rc == 0 || !(descriptor.revents & POLLOUT)) goto done;
    chunk = length > 4096u ? 4096u : length;
    do { written = write(fd, bytes, chunk); } while (written < 0 && errno == EINTR);
    if (written > 0) *out_written = (size_t)written;
    else if (written < 0 && errno != EAGAIN && errno != EWOULDBLOCK) rc = -1;
done:
    close(fd);
    return rc;
}

int flat_uibash_terminal_poll(FlatUibashCore *core, uint32_t term_id,
                              int timeout_ms, unsigned char *buffer,
                              size_t capacity, size_t *out_count,
                              unsigned *out_events, unsigned *out_rows,
                              unsigned *out_columns) {
    struct pollfd descriptor;
    unsigned long generation;
    unsigned rows = 0, columns = 0;
    int poll_rc, rc = 0, duplicate_fd = -1;
    ssize_t bytes_read = 0;
    unsigned events = 0;
    size_t count = 0;

    if (!core || term_id == 0 || timeout_ms < 0 || !out_count || !out_events ||
        !out_rows || !out_columns || !buffer || capacity == 0 ||
        capacity > (size_t)SSIZE_MAX)
        return -1;
    *out_count = 0;
    *out_events = 0;
    *out_rows = 0;
    *out_columns = 0;

    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) return -1;
    if (!uibash_terminal_lease.active || uibash_terminal_lease.core != core ||
        uibash_terminal_lease.term_id != term_id) {
        (void)flat_mutex_unlock(&uibash_terminal_mutex);
        return -1;
    }
    duplicate_fd = dup(uibash_terminal_lease.terminal_fd);
    generation = uibash_terminal_lease.generation;
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    if (duplicate_fd < 0) return -1;

    descriptor.fd = duplicate_fd;
    descriptor.events = POLLIN;
    descriptor.revents = 0;
    do { poll_rc = poll(&descriptor, 1, timeout_ms); }
    while (poll_rc < 0 && errno == EINTR);
    if (poll_rc < 0) {
        close(duplicate_fd);
        return -1;
    }
    uibash_terminal_dimensions(duplicate_fd, &rows, &columns);

    if (flat_mutex_lock(&uibash_terminal_mutex) != 0) {
        close(duplicate_fd);
        return -1;
    }
    if (!uibash_terminal_lease.active || uibash_terminal_lease.generation != generation ||
        uibash_terminal_lease.core != core || uibash_terminal_lease.term_id != term_id) {
        (void)flat_mutex_unlock(&uibash_terminal_mutex);
        close(duplicate_fd);
        return 0;
    }

    if (!(descriptor.revents & POLLHUP) &&
        (rows != uibash_terminal_lease.rows || columns != uibash_terminal_lease.columns)) {
        uibash_terminal_lease.rows = rows;
        uibash_terminal_lease.columns = columns;
        events |= FLAT_UIBASH_INPUT_RESIZE;
    }
    if (poll_rc > 0 && (descriptor.revents & (POLLIN | POLLHUP))) {
        if (capacity > 0) {
            bytes_read = read(duplicate_fd, buffer, capacity);
            if (bytes_read > 0) {
                count = (size_t)bytes_read;
                events |= FLAT_UIBASH_INPUT_DATA;
            } else if (bytes_read == 0) {
                events |= FLAT_UIBASH_INPUT_EOF;
            } else if (errno == EIO && (descriptor.revents & POLLHUP)) {
                events |= FLAT_UIBASH_INPUT_EOF;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                events |= FLAT_UIBASH_INPUT_ERROR;
                rc = -1;
            }
        }
    }
    if (poll_rc > 0 && (descriptor.revents & POLLNVAL)) {
        events |= FLAT_UIBASH_INPUT_ERROR;
        rc = -1;
    } else if (poll_rc > 0 && (descriptor.revents & POLLERR) &&
               !(events & FLAT_UIBASH_INPUT_EOF) && !(descriptor.revents & POLLHUP)) {
        events |= FLAT_UIBASH_INPUT_ERROR;
        rc = -1;
    }
    *out_count = count;
    *out_events = events;
    *out_rows = rows;
    *out_columns = columns;
    (void)flat_mutex_unlock(&uibash_terminal_mutex);
    close(duplicate_fd);
    return rc;
}

/* Real WASM only (emcc + FLAT_WASM_BUILD). Host "wasm branch" tests use -D__EMSCRIPTEN__
 * without Emscripten headers and fall through to the stub backend below. */
#elif defined(FLAT_WASM_BUILD)
#include "flat_wasm_io.h"
#include <emscripten.h>
#include <string.h>

static FlatMutex uibash_wasm_terminal_mutex = FLAT_MUTEX_INITIALIZER;
static FlatUibashCore *uibash_wasm_terminal_core = NULL;
static uint32_t uibash_wasm_terminal_id = 0;
static unsigned uibash_wasm_terminal_rows = 0;
static unsigned uibash_wasm_terminal_columns = 0;
#define FLAT_UIBASH_WASM_INPUT_CAPACITY 4096u
static unsigned char uibash_wasm_input_queue[FLAT_UIBASH_WASM_INPUT_CAPACITY];
static size_t uibash_wasm_input_head = 0;
static size_t uibash_wasm_input_count = 0;

EM_JS(int, flat_uibash_wasm_js_acquire, (int term_id), {
  var fn = (typeof Module !== 'undefined') ? Module['flatWasmUibashAcquire'] : null;
  return fn ? (fn(term_id | 0) | 0) : 0;
});
EM_JS(int, flat_uibash_wasm_js_release, (int term_id), {
  var fn = (typeof Module !== 'undefined') ? Module['flatWasmUibashRelease'] : null;
  return fn ? (fn(term_id | 0) | 0) : 0;
});
EM_JS(void, flat_uibash_wasm_js_get_size, (int term_id, int *rows, int *columns), {
  var fn = (typeof Module !== 'undefined') ? Module['flatWasmUibashGetSize'] : null;
  var size = fn ? fn(term_id | 0) : null;
  setValue(rows, size && size.rows ? size.rows | 0 : 0, 'i32');
  setValue(columns, size && size.columns ? size.columns | 0 : 0, 'i32');
});

/* Called synchronously by the xterm.js onData handler. Keep this callback
 * limited to copying bytes into a bounded queue; the runtime-owned scheduler
 * drains the queue and feeds the existing UIBASH decoder under its lock. */
EMSCRIPTEN_KEEPALIVE
int flat_wasm_uibash_input(uint32_t term_id, const unsigned char *bytes, size_t length) {
    size_t i;
    int rc = 0;
    if (!term_id || (!bytes && length)) return -1;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (!uibash_wasm_terminal_core || uibash_wasm_terminal_id != term_id) {
        (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
        return -1;
    }
    for (i = 0; i < length; ++i) {
        size_t tail;
        if (uibash_wasm_input_count == FLAT_UIBASH_WASM_INPUT_CAPACITY) {
            rc = -2;
            break;
        }
        tail = (uibash_wasm_input_head + uibash_wasm_input_count) %
               FLAT_UIBASH_WASM_INPUT_CAPACITY;
        uibash_wasm_input_queue[tail] = bytes[i];
        uibash_wasm_input_count++;
    }
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_acquire(FlatUibashCore *core, uint32_t term_id) {
    int rc;
    int rows = 0, columns = 0;
    if (!core || !term_id) return -1;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (uibash_wasm_terminal_core) {
        (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
        return -1;
    }
    rc = flat_uibash_wasm_js_acquire((int)term_id);
    if (rc <= 0) {
        (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
        return -1;
    }
    flat_uibash_wasm_js_get_size((int)term_id, &rows, &columns);
    uibash_wasm_input_head = 0;
    uibash_wasm_input_count = 0;
    uibash_wasm_terminal_core = core;
    uibash_wasm_terminal_id = term_id;
    uibash_wasm_terminal_rows = rows > 0 ? (unsigned)rows : 0;
    uibash_wasm_terminal_columns = columns > 0 ? (unsigned)columns : 0;
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return 0;
}

int flat_uibash_terminal_release(FlatUibashCore *core, uint32_t term_id) {
    int rc = 0;
    if (!core || !term_id) return -1;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (uibash_wasm_terminal_core == core && uibash_wasm_terminal_id == term_id) {
        if (flat_uibash_wasm_js_release((int)term_id) <= 0) rc = -1;
        else {
            uibash_wasm_terminal_core = NULL;
            uibash_wasm_terminal_id = 0;
            uibash_wasm_input_head = 0;
            uibash_wasm_input_count = 0;
            uibash_wasm_terminal_rows = 0;
            uibash_wasm_terminal_columns = 0;
            rc = 1;
        }
    }
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_release_core(FlatUibashCore *core) {
    int rc = 0;
    if (!core) return -1;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (uibash_wasm_terminal_core == core) {
        if (flat_uibash_wasm_js_release((int)uibash_wasm_terminal_id) <= 0) rc = -1;
        else {
            uibash_wasm_terminal_core = NULL;
            uibash_wasm_terminal_id = 0;
            uibash_wasm_input_head = 0;
            uibash_wasm_input_count = 0;
            uibash_wasm_terminal_rows = 0;
            uibash_wasm_terminal_columns = 0;
        }
    }
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_active(FlatUibashCore *core, uint32_t *out_term_id) {
    int active;
    if (!core || !out_term_id) return -1;
    *out_term_id = 0;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    active = uibash_wasm_terminal_core == core;
    if (active) *out_term_id = uibash_wasm_terminal_id;
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return active;
}

int flat_uibash_terminal_get_size(FlatUibashCore *core, uint32_t term_id,
                                  unsigned *out_rows, unsigned *out_columns) {
    int rc = -1;
    if (!core || !term_id || !out_rows || !out_columns) return -1;
    *out_rows = 0;
    *out_columns = 0;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (uibash_wasm_terminal_core == core && uibash_wasm_terminal_id == term_id) {
        *out_rows = uibash_wasm_terminal_rows;
        *out_columns = uibash_wasm_terminal_columns;
        rc = (*out_rows && *out_columns) ? 1 : 0;
    }
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return rc;
}

int flat_uibash_terminal_write(FlatUibashCore *core, uint32_t term_id,
                               const void *bytes, size_t length, size_t *out_written) {
    int active;
    if (!core || !term_id || (!bytes && length) || !out_written) return -1;
    *out_written = 0;
    if (!length) return 0;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    active = uibash_wasm_terminal_core == core && uibash_wasm_terminal_id == term_id;
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    if (!active) return -1;
    flat_wasm_io_write_stdout((const char *)bytes, length);
    *out_written = length;
    return 0;
}

int flat_uibash_terminal_poll(FlatUibashCore *core, uint32_t term_id,
                              int timeout_ms, unsigned char *buffer,
                              size_t capacity, size_t *out_count,
                              unsigned *out_events, unsigned *out_rows,
                              unsigned *out_columns) {
    int rows = 0, columns = 0;
    unsigned events = 0;
    if (!core || !term_id || timeout_ms < 0 || !buffer || !capacity ||
        !out_count || !out_events || !out_rows || !out_columns) return -1;
    *out_count = 0;
    *out_events = 0;
    *out_rows = 0;
    *out_columns = 0;
    if (flat_mutex_lock(&uibash_wasm_terminal_mutex) != 0) return -1;
    if (uibash_wasm_terminal_core != core || uibash_wasm_terminal_id != term_id) {
        (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
        return -1;
    }
    flat_uibash_wasm_js_get_size((int)term_id, &rows, &columns);
    if (rows > 0 && columns > 0 &&
        ((unsigned)rows != uibash_wasm_terminal_rows ||
         (unsigned)columns != uibash_wasm_terminal_columns)) {
        uibash_wasm_terminal_rows = (unsigned)rows;
        uibash_wasm_terminal_columns = (unsigned)columns;
        events |= FLAT_UIBASH_INPUT_RESIZE;
    }
    *out_rows = uibash_wasm_terminal_rows;
    *out_columns = uibash_wasm_terminal_columns;
    while (uibash_wasm_input_count && *out_count < capacity) {
        buffer[*out_count] = uibash_wasm_input_queue[uibash_wasm_input_head];
        uibash_wasm_input_head = (uibash_wasm_input_head + 1u) %
                                 FLAT_UIBASH_WASM_INPUT_CAPACITY;
        uibash_wasm_input_count--;
        (*out_count)++;
    }
    if (*out_count) events |= FLAT_UIBASH_INPUT_DATA;
    *out_events = events;
    (void)flat_mutex_unlock(&uibash_wasm_terminal_mutex);
    return 0;
}

#else
int flat_uibash_terminal_acquire(FlatUibashCore *core, uint32_t term_id) {
    (void)core; (void)term_id; return -1;
}
int flat_uibash_terminal_release(FlatUibashCore *core, uint32_t term_id) {
    (void)core; (void)term_id; return 0;
}
int flat_uibash_terminal_release_core(FlatUibashCore *core) {
    (void)core; return 0;
}
int flat_uibash_terminal_active(FlatUibashCore *core, uint32_t *out_term_id) {
    (void)core; if (out_term_id) *out_term_id = 0; return out_term_id ? 0 : -1;
}
int flat_uibash_terminal_get_size(FlatUibashCore *core, uint32_t term_id,
                                  unsigned *out_rows, unsigned *out_columns) {
    (void)core; (void)term_id;
    if (out_rows) *out_rows = 0;
    if (out_columns) *out_columns = 0;
    return -1;
}
int flat_uibash_terminal_write(FlatUibashCore *core, uint32_t term_id,
                               const void *bytes, size_t length, size_t *out_written) {
    (void)core; (void)term_id; (void)bytes; (void)length;
    if (out_written) *out_written = 0;
    return -1;
}
int flat_uibash_terminal_poll(FlatUibashCore *core, uint32_t term_id,
                              int timeout_ms, unsigned char *buffer,
                              size_t capacity, size_t *out_count,
                              unsigned *out_events, unsigned *out_rows,
                              unsigned *out_columns) {
    (void)core; (void)term_id; (void)timeout_ms; (void)buffer; (void)capacity;
    if (out_count) *out_count = 0;
    if (out_events) *out_events = FLAT_UIBASH_INPUT_ERROR;
    if (out_rows) *out_rows = 0;
    if (out_columns) *out_columns = 0;
    return -1;
}
#endif
