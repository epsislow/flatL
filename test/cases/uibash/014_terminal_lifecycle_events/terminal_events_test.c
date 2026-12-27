#define _XOPEN_SOURCE 600
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_uibash_core.h"
#include "flat_uibash_event.h"
#include "flat_uibash_terminal.h"
#include "flat_value.h"
#include "flat_number.h"

#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int child_run(int master_fd, int slave_fd) {
    FlatRuntime *runtime = NULL;
    FlatUibashCore *core = NULL;
    FlatCollectionPool *source_coll = NULL, *destination_coll = NULL;
    FlatStringPool *source_pool = NULL, *destination_pool = NULL;
    FlatEventSubscriptionId resize_sub = 0, eof_sub = 0;
    FlatValue event_value, item;
    uint32_t term_id = 0;
    unsigned terminal_events = 0;
    size_t bytes_read = 0;
    int len = 0;
    struct winsize ws;
    int rc = 1, i;
    unsigned observed_rows = 0, observed_columns = 0;

    memset(&event_value, 0, sizeof(event_value));
    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0) goto done;
    memset(&ws, 0, sizeof(ws)); ws.ws_row = 24; ws.ws_col = 80;
    if (ioctl(master_fd, TIOCSWINSZ, &ws) != 0) goto done;
    runtime = flat_runtime_create(NULL);
    if (!runtime) goto done;
    core = flat_runtime_uibash_core(runtime);
    if (!core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_uibash_terminal_acquire(core, term_id) != 0) goto done;
    source_coll = flat_coll_create(); destination_coll = flat_coll_create();
    source_pool = flat_pool_create(); destination_pool = flat_pool_create();
    if (!source_coll || !destination_coll || !source_pool || !destination_pool ||
        flat_runtime_event_subscribe(runtime, term_id, FLAT_UIBASH_EVENT_SOURCE_KIND,
                                     FLAT_UIBASH_EVENT_RESIZE, &resize_sub) != 0 ||
        flat_runtime_event_subscribe(runtime, term_id, FLAT_UIBASH_EVENT_SOURCE_KIND,
                                     FLAT_UIBASH_EVENT_EOF, &eof_sub) != 0) goto done;

    memset(&ws, 0, sizeof(ws)); ws.ws_row = 41; ws.ws_col = 113;
    if (ioctl(master_fd, TIOCSWINSZ, &ws) != 0) goto done;
    for (i = 0; i < 10; ++i) {
        if (flat_uibash_event_poll_input(runtime, core, term_id, source_coll, source_pool,
                                         NULL, &terminal_events, &bytes_read) != 0) goto done;
        if (terminal_events & FLAT_UIBASH_INPUT_RESIZE) break;
        usleep(10000);
    }
    if (!(terminal_events & FLAT_UIBASH_INPUT_RESIZE) ||
        flat_runtime_event_next(runtime, resize_sub, destination_coll, destination_pool,
                                NULL, &event_value) != 1 || event_value.tag != VAL_LIST ||
        flat_list_len(destination_coll, event_value.u.coll_id, &len) != 0 || len != 2 ||
        flat_list_get(destination_coll, event_value.u.coll_id, 0, &item) != 0 ||
        item.tag != VAL_NUMBER || flat_number_as_f64(&item) != 41.0 ||
        flat_list_get(destination_coll, event_value.u.coll_id, 1, &item) != 0 ||
        item.tag != VAL_NUMBER || flat_number_as_f64(&item) != 113.0 ||
        flat_uibash_term_get_size(core, term_id, &observed_rows, &observed_columns) != 1 ||
        observed_rows != 41 || observed_columns != 113) goto done;

    close(master_fd); master_fd = -1;
    terminal_events = 0;
    for (i = 0; i < 10; ++i) {
        if (flat_uibash_event_poll_input(runtime, core, term_id, source_coll, source_pool,
                                         NULL, &terminal_events, &bytes_read) != 0) goto done;
        if (terminal_events & FLAT_UIBASH_INPUT_EOF) break;
        usleep(10000);
    }
    if (!(terminal_events & FLAT_UIBASH_INPUT_EOF) ||
        flat_uibash_term_is_eof(core, term_id) != 1 ||
        flat_runtime_event_next(runtime, eof_sub, destination_coll, destination_pool,
                                NULL, &event_value) != 1 || event_value.tag != VAL_NUMBER ||
        flat_number_as_f64(&event_value) != 1.0) goto done;
    terminal_events = 0;
    if (flat_uibash_event_poll_input(runtime, core, term_id, source_coll, source_pool,
                                     NULL, &terminal_events, &bytes_read) != 0 ||
        !(terminal_events & FLAT_UIBASH_INPUT_EOF) ||
        flat_runtime_event_next(runtime, eof_sub, destination_coll, destination_pool,
                                NULL, &event_value) != 0) goto done;
    rc = 0;
done:
    if (rc) fprintf(stderr, "uibash terminal lifecycle events failed\n");
    if (runtime && resize_sub) (void)flat_runtime_event_unsubscribe(runtime, resize_sub);
    if (runtime && eof_sub) (void)flat_runtime_event_unsubscribe(runtime, eof_sub);
    if (runtime && core) {
        (void)flat_uibash_terminal_release(core, term_id);
        (void)flat_uibash_term_destroy(core, term_id);
    }
    if (source_pool) flat_pool_destroy(source_pool);
    if (destination_pool) flat_pool_destroy(destination_pool);
    if (source_coll) flat_coll_destroy(source_coll);
    if (destination_coll) flat_coll_destroy(destination_coll);
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    if (master_fd >= 0) close(master_fd);
    close(slave_fd);
    return rc;
}

int main(void) {
    int master_fd = -1, slave_fd = -1, status = 0;
    char *slave_name;
    pid_t pid;
    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) goto fail;
    slave_name = ptsname(master_fd);
    if (!slave_name || (slave_fd = open(slave_name, O_RDWR | O_NOCTTY)) < 0) goto fail;
    pid = fork();
    if (pid < 0) goto fail;
    if (pid == 0) _exit(child_run(master_fd, slave_fd));
    close(master_fd); close(slave_fd);
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return 1;
    return 0;
fail:
    if (master_fd >= 0) close(master_fd);
    if (slave_fd >= 0) close(slave_fd);
    return 1;
}
