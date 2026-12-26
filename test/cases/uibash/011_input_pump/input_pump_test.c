#define _XOPEN_SOURCE 600
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_uibash_core.h"
#include "flat_uibash_event.h"
#include "flat_uibash_input.h"
#include "flat_uibash_terminal.h"
#include "flat_value.h"

#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int child_run(int master_fd, int slave_fd) {
    FlatRuntime *runtime = NULL;
    FlatUibashCore *core = NULL;
    FlatCollectionPool *source_coll = NULL, *destination_coll = NULL;
    FlatStringPool *source_pool = NULL, *destination_pool = NULL;
    FlatEventSubscriptionId subscription = 0;
    FlatUibashKey key;
    FlatValue event_value;
    uint32_t term_id = 0;
    unsigned terminal_events = 0;
    size_t bytes_read = 0;
    int rc = 1;

    memset(&event_value, 0, sizeof(event_value));
    if (dup2(slave_fd, STDIN_FILENO) < 0 || dup2(slave_fd, STDOUT_FILENO) < 0) goto done;
    runtime = flat_runtime_create(NULL);
    if (!runtime) goto done;
    core = flat_runtime_uibash_core(runtime);
    if (!core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_uibash_terminal_acquire(core, term_id) != 0) goto done;
    source_coll = flat_coll_create(); destination_coll = flat_coll_create();
    source_pool = flat_pool_create(); destination_pool = flat_pool_create();
    if (!source_coll || !destination_coll || !source_pool || !destination_pool ||
        flat_runtime_event_subscribe(runtime, term_id, FLAT_UIBASH_EVENT_SOURCE_KIND,
                                     FLAT_UIBASH_EVENT_INPUT_READY, &subscription) != 0) goto done;

    if (write(master_fd, "ab", 2) != 2) goto done;
    if (flat_uibash_event_poll_input(runtime, core, term_id, source_coll, source_pool,
                                     NULL, &terminal_events, &bytes_read) != 0 ||
        bytes_read != 2 || !(terminal_events & FLAT_UIBASH_INPUT_DATA)) goto done;
    if (flat_runtime_event_next(runtime, subscription, destination_coll, destination_pool,
                                NULL, &event_value) != 1) goto done;
    if (flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'a' ||
        flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'b' ||
        flat_uibash_event_input_consumer_finish(runtime, core, term_id) != 0) goto done;
    if (flat_runtime_event_next(runtime, subscription, destination_coll, destination_pool,
                                NULL, &event_value) != 0) goto done;
    rc = 0;
done:
    if (rc) fprintf(stderr, "uibash input pump integration failed\n");
    if (runtime && subscription) (void)flat_runtime_event_unsubscribe(runtime, subscription);
    if (runtime && core) {
        (void)flat_uibash_terminal_release(core, term_id);
        (void)flat_uibash_term_destroy(core, term_id);
    }
    if (source_pool) flat_pool_destroy(source_pool);
    if (destination_pool) flat_pool_destroy(destination_pool);
    if (source_coll) flat_coll_destroy(source_coll);
    if (destination_coll) flat_coll_destroy(destination_coll);
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    close(master_fd); close(slave_fd);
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
