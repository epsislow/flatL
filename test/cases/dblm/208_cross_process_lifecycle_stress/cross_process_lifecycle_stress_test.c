#include "flat_dblm_runtime.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TASK_ID 208u
#define INDEX_NAME "by_email"
#define INDEX_PATH "email"
#define CYCLES 4
#define OLD_EMAIL "old@example.test"

typedef struct ExpectedValue {
    const char *json;
    int calls;
    int mismatch;
} ExpectedValue;

static int expect_value(const void *key, size_t key_len,
                       const void *value, size_t value_len, void *opaque) {
    ExpectedValue *expected = (ExpectedValue *)opaque;
    (void)key;
    (void)key_len;
    expected->calls++;
    if (value_len != strlen(expected->json) ||
        memcmp(value, expected->json, value_len) != 0)
        expected->mismatch = 1;
    return 0;
}

static int write_byte(int fd, char value) {
    ssize_t n;
    do { n = write(fd, &value, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}

static int read_byte(int fd, char *value) {
    ssize_t n;
    do { n = read(fd, value, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}

static void make_email(int cycle, char out[17]) {
    (void)snprintf(out, 17, "v%02d@example.test", cycle);
}

static void make_json(const char *email, int version, char out[128]) {
    (void)snprintf(out, 128, "{\"email\":\"%s\",\"version\":%d}", email, version);
}

static int lookup_expected(FlatDblmRuntime *runtime, uint32_t id,
                           uint64_t task_id, const char *index_value,
                           const char *json, const char *phase) {
    unsigned char encoded[1 + 16] = {1};
    ExpectedValue expected;
    uint64_t count = 0;
    char error[256] = {0};
    int lmdb_code = 0;
    if (strlen(index_value) != 16) {
        fprintf(stderr, "%s invalid test index value length\n", phase);
        return -1;
    }
    memcpy(encoded + 1, index_value, 16);
    expected.json = json;
    expected.calls = 0;
    expected.mismatch = 0;
    if (flat_dblm_index_lookup(runtime, id, task_id,
            INDEX_NAME, sizeof(INDEX_NAME) - 1,
            INDEX_PATH, sizeof(INDEX_PATH) - 1,
            encoded, sizeof(encoded), 10, 0, expect_value, &expected,
            &count, error, sizeof(error), &lmdb_code) != 0 ||
        count != 1 || expected.calls != 1 || expected.mismatch) {
        fprintf(stderr, "%s lookup failed: count=%llu calls=%d mismatch=%d error=%s lmdb=%d\n",
                phase, (unsigned long long)count, expected.calls,
                expected.mismatch, error, lmdb_code);
        return -1;
    }
    return 0;
}

static int open_database(FlatDblmRuntime *runtime, const char *path,
                         uint32_t *db_id, char *error, size_t error_size,
                         int *lmdb_code) {
    flat_dblm_runtime_init(runtime);
    return flat_dblm_open(runtime, path, 0, 1000, 1024 * 1024, 0, 0,
                          db_id, error, error_size, lmdb_code);
}

static int child_process(const char *path, int ready_fd, int continue_fd) {
    FlatDblmRuntime runtime;
    uint32_t db_id = 0, old_tx = 0;
    char error[256] = {0}, signal = 0, json[128] = {0};
    int lmdb_code = 0, rc = 1, announced = 0, cycle;
    if (open_database(&runtime, path, &db_id, error, sizeof(error), &lmdb_code) != 0)
        goto done;
    if (flat_dblm_begin(&runtime, db_id, 1, TASK_ID, &old_tx,
                        error, sizeof(error), &lmdb_code) != 0)
        goto done;
    make_json(OLD_EMAIL, 0, json);
    if (lookup_expected(&runtime, old_tx, TASK_ID, OLD_EMAIL,
                        json, "B initial snapshot") != 0)
        goto done;

    for (cycle = 1; cycle <= CYCLES; ++cycle) {
        if (write_byte(ready_fd, 'R') != 0) goto done;
        announced = 1;
        if (read_byte(continue_fd, &signal) != 0 || signal != 'C') {
            fprintf(stderr, "B synchronization failed at cycle %d\n", cycle);
            goto done;
        }
        /* The same pre-DROP snapshot must keep resolving the original
         * catalog/index generation throughout every A-side replacement. */
        make_json(OLD_EMAIL, 0, json);
        if (lookup_expected(&runtime, old_tx, TASK_ID, OLD_EMAIL, json,
                            "B retained snapshot after replacement") != 0)
            goto done;
        announced = 0;
    }

    if (flat_dblm_commit(&runtime, old_tx, TASK_ID,
                         error, sizeof(error), &lmdb_code) != 0) {
        old_tx = 0;
        goto done;
    }
    old_tx = 0;

    /* A has closed its environment before releasing the final cycle. */
    {
        char final_email[17];
        make_email(CYCLES, final_email);
        make_json(final_email, CYCLES, json);
        if (lookup_expected(&runtime, db_id, TASK_ID, final_email, json,
                            "B fresh snapshot after A shutdown") != 0)
            goto done;
    }

    if (flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code) != 0)
        goto done;
    db_id = 0;
    flat_dblm_runtime_destroy(&runtime);

    /* Reopen from scratch after A has exited/closed its DBLM environment. */
    if (open_database(&runtime, path, &db_id, error, sizeof(error), &lmdb_code) != 0)
        goto done;
    {
        char final_email[17];
        make_email(CYCLES, final_email);
        make_json(final_email, CYCLES, json);
        if (lookup_expected(&runtime, db_id, TASK_ID, final_email, json,
                            "B after close and reopen") != 0)
            goto done;
    }
    rc = 0;
done:
    if (announced) (void)write_byte(ready_fd, 'E');
    if (old_tx)
        (void)flat_dblm_abort(&runtime, old_tx, TASK_ID,
                              error, sizeof(error), &lmdb_code);
    if (db_id)
        (void)flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code);
    flat_dblm_runtime_destroy(&runtime);
    if (rc != 0)
        fprintf(stderr, "B failed: %s (LMDB %d)\n", error, lmdb_code);
    return rc;
}

static int seed_database(const char *path) {
    FlatDblmRuntime runtime;
    uint32_t db_id = 0;
    char error[256] = {0}, json[128];
    int lmdb_code = 0, rc = -1;
    make_json(OLD_EMAIL, 0, json);
    if (open_database(&runtime, path, &db_id, error, sizeof(error), &lmdb_code) != 0)
        goto done;
    if (flat_dblm_set(&runtime, db_id, TASK_ID, "record-1", 8,
                      json, strlen(json), error, sizeof(error), &lmdb_code) != 0)
        goto done;
    if (flat_dblm_index_define(&runtime, db_id, INDEX_NAME,
            sizeof(INDEX_NAME) - 1, INDEX_PATH, sizeof(INDEX_PATH) - 1, 0,
            error, sizeof(error), &lmdb_code) != 0)
        goto done;
    if (flat_dblm_index_build(&runtime, db_id, INDEX_NAME,
            sizeof(INDEX_NAME) - 1, error, sizeof(error), &lmdb_code) != 0)
        goto done;
    rc = 0;
done:
    if (db_id)
        (void)flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code);
    flat_dblm_runtime_destroy(&runtime);
    if (rc != 0)
        fprintf(stderr, "seed failed: %s (LMDB %d)\n", error, lmdb_code);
    return rc;
}

static int writer_process(const char *path, int ready_fd, int continue_fd) {
    FlatDblmRuntime runtime;
    uint32_t db_id = 0;
    char error[256] = {0}, json[128], email[17], signal = 0;
    int lmdb_code = 0, dropped = 0, rc = -1, cycle, runtime_live = 1;
    if (open_database(&runtime, path, &db_id, error, sizeof(error), &lmdb_code) != 0)
        goto done;

    for (cycle = 1; cycle <= CYCLES; ++cycle) {
        if (read_byte(ready_fd, &signal) != 0 || signal != 'R') {
            fprintf(stderr, "A did not receive B ready signal at cycle %d\n", cycle);
            goto done;
        }
        make_email(cycle, email);
        make_json(email, cycle, json);
        if (flat_dblm_set(&runtime, db_id, TASK_ID, "record-1", 8,
                          json, strlen(json), error, sizeof(error), &lmdb_code) != 0)
            goto done;
        dropped = 0;
        if (flat_dblm_index_drop(&runtime, db_id, INDEX_NAME,
                sizeof(INDEX_NAME) - 1, &dropped, error, sizeof(error), &lmdb_code) != 0 ||
            !dropped) {
            fprintf(stderr, "A indexDrop failed at cycle %d: dropped=%d error=%s lmdb=%d\n",
                    cycle, dropped, error, lmdb_code);
            goto done;
        }
        if (flat_dblm_index_define(&runtime, db_id, INDEX_NAME,
                sizeof(INDEX_NAME) - 1, INDEX_PATH, sizeof(INDEX_PATH) - 1, 0,
                error, sizeof(error), &lmdb_code) != 0)
            goto done;
        if (flat_dblm_index_build(&runtime, db_id, INDEX_NAME,
                sizeof(INDEX_NAME) - 1, error, sizeof(error), &lmdb_code) != 0)
            goto done;

        if (cycle == CYCLES) {
            if (flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code) != 0)
                goto done;
            db_id = 0;
            flat_dblm_runtime_destroy(&runtime);
            runtime_live = 0;
        }
        if (write_byte(continue_fd, 'C') != 0) goto done;
    }
    rc = 0;
done:
    if (rc != 0) (void)write_byte(continue_fd, 'E');
    if (db_id)
        (void)flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code);
    if (runtime_live) flat_dblm_runtime_destroy(&runtime);
    if (rc != 0)
        fprintf(stderr, "A failed: %s (LMDB %d)\n", error, lmdb_code);
    return rc;
}

int main(void) {
    char path[] = "/tmp/flatl-dblm-lifecycle-stress-XXXXXX";
    int ready_pipe[2], continue_pipe[2], status = 0;
    pid_t child;
    int child_status = 1;
    if (!mkdtemp(path)) {
        perror("mkdtemp");
        return 2;
    }
    if (seed_database(path) != 0) return 2;
    if (pipe(ready_pipe) != 0 || pipe(continue_pipe) != 0) {
        perror("pipe");
        return 2;
    }
    child = fork();
    if (child < 0) {
        perror("fork");
        return 2;
    }
    if (child == 0) {
        close(ready_pipe[0]);
        close(continue_pipe[1]);
        _exit(child_process(path, ready_pipe[1], continue_pipe[0]) == 0 ? 0 : 1);
    }
    close(ready_pipe[1]);
    close(continue_pipe[0]);
    status = writer_process(path, ready_pipe[0], continue_pipe[1]) == 0 ? 0 : 1;
    close(ready_pipe[0]);
    close(continue_pipe[1]);
    if (waitpid(child, &child_status, 0) < 0) {
        perror("waitpid");
        status = 1;
    } else if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
        fprintf(stderr, "B exited abnormally (status=%d)\n", child_status);
        status = 1;
    }
    {
        char file[512];
        snprintf(file, sizeof(file), "%s/data.mdb", path); unlink(file);
        snprintf(file, sizeof(file), "%s/lock.mdb", path); unlink(file);
        rmdir(path);
    }
    if (status == 0)
        puts("PASS: repeated cross-process DROP/recreate preserves B's pinned snapshot; fresh and reopened B environments observe the final generation after A shutdown");
    return status;
}
