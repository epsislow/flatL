#include "flat_dblm_runtime.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TASK_ID 209u
#define OLD_KEY "old/platform:mobile/score=10"
#define NEW_KEY "new/platform:mobile/score=42"

typedef struct Match {
    const char *expected;
    int calls;
    int mismatch;
} Match;

static int match_key(const void *key, size_t key_len,
                     const void *value, size_t value_len, void *opaque) {
    Match *m = (Match *)opaque;
    (void)value;
    (void)value_len;
    m->calls++;
    if (key_len != strlen(m->expected) ||
        memcmp(key, m->expected, key_len) != 0)
        m->mismatch = 1;
    return 0;
}

static int send_byte(int fd, char c) {
    ssize_t n;
    do { n = write(fd, &c, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}

static int recv_byte(int fd, char *c) {
    ssize_t n;
    do { n = read(fd, c, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}

static int open_db(FlatDblmRuntime *rt, const char *path, int numeric,
                   uint32_t *id, char *err, size_t errsz, int *lmdb) {
    flat_dblm_runtime_init(rt);
    return flat_dblm_open_ex(rt, path, 0, 1000, 1024 * 1024, 0, 0,
                             1, (unsigned)numeric, id, err, errsz, lmdb);
}

static int build_keytags(FlatDblmRuntime *rt, uint32_t id,
                         char *err, size_t errsz, int *lmdb) {
    FlatDblmIndexRebuildStatus status;
    if (flat_dblm_keytag_rebuild_start(rt, id, err, errsz, lmdb) != 0)
        return -1;
    if (flat_dblm_keytag_rebuild_step(rt, id, 100, &status,
                                      err, errsz, lmdb) != 0)
        return -1;
    if (status.state != FLAT_DBLM_REBUILD_READY && !status.done) {
        fprintf(stderr, "KeyTags backfill did not finish: state=%d done=%d\n",
                (int)status.state, status.done);
        return -1;
    }
    return 0;
}

static int build_numeric(FlatDblmRuntime *rt, uint32_t id,
                         char *err, size_t errsz, int *lmdb) {
    FlatDblmIndexRebuildStatus status;
    if (flat_dblm_numeric_index_build(rt, id, err, errsz, lmdb) != 0)
        return -1;
    if (flat_dblm_numeric_index_build_step(rt, id, 100, &status,
                                           err, errsz, lmdb) != 0)
        return -1;
    if (status.state != FLAT_DBLM_REBUILD_READY && !status.done) {
        fprintf(stderr, "numeric backfill did not finish: state=%d done=%d\n",
                (int)status.state, status.done);
        return -1;
    }
    return 0;
}

static int verify_string(FlatDblmRuntime *rt, uint32_t tx, const char *expected,
                         uint64_t expected_count, const char *phase,
                         char *err, size_t errsz, int *lmdb) {
    Match m = { expected, 0, 0 };
    uint64_t count = 0;
    int rc = flat_dblm_keytag_lookup_atom(rt, tx, TASK_ID,
            "platform", 3, 0, 0, 0, "mobile", match_key, &m,
            &count, err, errsz, lmdb);
    if (rc != 0 || count != expected_count ||
        m.calls != (int)expected_count || m.mismatch) {
        fprintf(stderr, "%s KeyTags lookup rc=%d count=%llu calls=%d mismatch=%d err=%s lmdb=%d\n",
                phase, rc, (unsigned long long)count, m.calls, m.mismatch,
                err, *lmdb);
        return -1;
    }
    return 0;
}

static int verify_numeric(FlatDblmRuntime *rt, uint32_t tx, const char *expected,
                          int64_t lower, uint64_t expected_count, const char *phase,
                          char *err, size_t errsz, int *lmdb) {
    Match m = { expected, 0, 0 };
    uint64_t count = 0;
    int state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
    int rc = flat_dblm_numeric_keytag_lookup_range(rt, tx, TASK_ID,
            "score", 2, lower, 0, match_key, &m, &count, &state,
            err, errsz, lmdb);
    if (rc != 0 || state != FLAT_DBLM_NUMERIC_LOOKUP_READY ||
        count != expected_count || m.calls != (int)expected_count || m.mismatch) {
        fprintf(stderr, "%s numeric lookup rc=%d state=%d count=%llu calls=%d mismatch=%d err=%s lmdb=%d\n",
                phase, rc, state, (unsigned long long)count, m.calls, m.mismatch,
                err, *lmdb);
        return -1;
    }
    return 0;
}

static int seed(const char *path, int numeric) {
    FlatDblmRuntime rt;
    uint32_t id = 0;
    char err[256] = {0};
    int lmdb = 0, rc = -1;
    if (open_db(&rt, path, numeric, &id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_set(&rt, id, TASK_ID, OLD_KEY, sizeof(OLD_KEY)-1,
                      "{\"v\":1}", 7, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (build_keytags(&rt, id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && build_numeric(&rt, id, err, sizeof(err), &lmdb) != 0)
        goto done;
    rc = 0;
done:
    if (id) (void)flat_dblm_close(&rt, id, err, sizeof(err), &lmdb);
    flat_dblm_runtime_destroy(&rt);
    if (rc != 0) fprintf(stderr, "seed failed: %s lmdb=%d\n", err, lmdb);
    return rc;
}

static int child_b(const char *path, int numeric, int ready_fd, int go_fd) {
    FlatDblmRuntime rt;
    uint32_t id = 0, old_tx = 0, tx = 0;
    char err[256] = {0}, signal = 0;
    int lmdb = 0, rc = 1, announced = 0;
    if (open_db(&rt, path, numeric, &id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_begin(&rt, id, 1, TASK_ID, &old_tx,
                        err, sizeof(err), &lmdb) != 0)
        goto done;
    if (verify_string(&rt, old_tx, OLD_KEY, 1, "B old snapshot before reset",
                      err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && verify_numeric(&rt, old_tx, OLD_KEY, 0, 1,
                      "B numeric old snapshot", err, sizeof(err), &lmdb) != 0) {
        /* score=10 is > 0 in the retained numeric snapshot. */
        goto done;
    }
    if (send_byte(ready_fd, 'R') != 0) goto done;
    announced = 1;
    if (recv_byte(go_fd, &signal) != 0 || signal != 'G') goto done;
    announced = 0;

    /* The pre-reset read transaction must continue to see the old postings
       and dictionary records after process A committed mdb_drop(..., 1). */
    if (verify_string(&rt, old_tx, OLD_KEY, 1, "B retained snapshot after reset",
                      err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && verify_numeric(&rt, old_tx, OLD_KEY, 0, 1,
                      "B retained numeric snapshot after reset",
                      err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_commit(&rt, old_tx, TASK_ID, err, sizeof(err), &lmdb) != 0) {
        old_tx = 0;
        goto done;
    }
    old_tx = 0;

    /* New writes must use the DBI handles after A's drop/recreate publication. */
    if (flat_dblm_set(&rt, id, TASK_ID, NEW_KEY, sizeof(NEW_KEY)-1,
                      "{\"v\":2}", 7, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_begin(&rt, id, 1, TASK_ID, &tx,
                        err, sizeof(err), &lmdb) != 0)
        goto done;
    {
        int ready = 1;
        if (flat_dblm_keytag_is_ready(&rt, tx, TASK_ID, &ready,
                                      err, sizeof(err), &lmdb) != 0 || ready) {
            fprintf(stderr, "B expected KeyTags to require rebuild after reset (ready=%d)\n", ready);
            goto done;
        }
    }
    if (flat_dblm_abort(&rt, tx, TASK_ID, err, sizeof(err), &lmdb) != 0) {
        tx = 0;
        goto done;
    }
    tx = 0;
    if (build_keytags(&rt, id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && build_numeric(&rt, id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_begin(&rt, id, 1, TASK_ID, &tx,
                        err, sizeof(err), &lmdb) != 0)
        goto done;
    if (verify_string(&rt, tx, NEW_KEY, 1, "B new generation KeyTags",
                      err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && verify_numeric(&rt, tx, NEW_KEY, 40, 1, "B new generation numeric",
                                  err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_commit(&rt, tx, TASK_ID, err, sizeof(err), &lmdb) != 0) {
        tx = 0;
        goto done;
    }
    tx = 0;

    if (flat_dblm_close(&rt, id, err, sizeof(err), &lmdb) != 0) goto done;
    id = 0;
    flat_dblm_runtime_destroy(&rt);

    /* A has closed its environment before the final release. Reopen B and
       prove the recreated DBIs, dictionary, postings and numeric state persist. */
    if (open_db(&rt, path, numeric, &id, err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_begin(&rt, id, 1, TASK_ID, &tx,
                        err, sizeof(err), &lmdb) != 0)
        goto done;
    if (verify_string(&rt, tx, NEW_KEY, 1, "B reopened KeyTags",
                      err, sizeof(err), &lmdb) != 0)
        goto done;
    if (numeric && verify_numeric(&rt, tx, NEW_KEY, 40, 1, "B reopened numeric",
                                  err, sizeof(err), &lmdb) != 0)
        goto done;
    if (flat_dblm_commit(&rt, tx, TASK_ID, err, sizeof(err), &lmdb) != 0) {
        tx = 0;
        goto done;
    }
    tx = 0;
    rc = 0;
done:
    if (announced) (void)send_byte(ready_fd, 'E');
    if (tx) (void)flat_dblm_abort(&rt, tx, TASK_ID, err, sizeof(err), &lmdb);
    if (old_tx) (void)flat_dblm_abort(&rt, old_tx, TASK_ID, err, sizeof(err), &lmdb);
    if (id) (void)flat_dblm_close(&rt, id, err, sizeof(err), &lmdb);
    flat_dblm_runtime_destroy(&rt);
    if (rc) fprintf(stderr, "B failed: %s lmdb=%d\n", err, lmdb);
    return rc;
}

static int run_mode(int numeric) {
    char path[] = "/tmp/flatl-dblm-reset-keytags-XXXXXX";
    int ready[2], go[2], child_status = 1, status = 0;
    pid_t child;
    if (!mkdtemp(path)) { perror("mkdtemp"); return 1; }
    if (seed(path, numeric) != 0) { fprintf(stderr, "SEED returned failure\n"); return 1; }
    if (pipe(ready) != 0 || pipe(go) != 0) { perror("pipe"); return 1; }
    child = fork();
    if (child < 0) { perror("fork"); return 1; }
    if (child == 0) {
        close(ready[0]); close(go[1]);
        _exit(child_b(path, numeric, ready[1], go[0]) == 0 ? 0 : 1);
    }
    close(ready[1]); close(go[0]);
    {
        char signal = 0;
        FlatDblmRuntime rt;
        uint32_t id = 0;
        char err[256] = {0};
        int lmdb = 0;
            if (recv_byte(ready[0], &signal) != 0 || signal != 'R') {
            fprintf(stderr, "A did not receive B ready\n");
            status = 1;
        } else if ((fprintf(stderr, "A got B ready\n"), open_db(&rt, path, numeric, &id, err, sizeof(err), &lmdb)) != 0) {
            fprintf(stderr, "A open failed: %s lmdb=%d\n", err, lmdb);
            status = 1;
        } else {
            if (flat_dblm_reset(&rt, id, err, sizeof(err), &lmdb) != 0) {
                fprintf(stderr, "A reset failed while B retained a snapshot: %s lmdb=%d\n", err, lmdb);
                status = 1;
            }
            if (flat_dblm_close(&rt, id, err, sizeof(err), &lmdb) != 0) status = 1;
            flat_dblm_runtime_destroy(&rt);
        }
        (void)send_byte(go[1], status == 0 ? 'G' : 'E');
    }
    close(ready[0]); close(go[1]);
    if (waitpid(child, &child_status, 0) < 0 ||
        !WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0)
        { fprintf(stderr, "child wait failed status=%d\n", child_status); status = 1; }
    {
        char file[512];
        snprintf(file, sizeof(file), "%s/data.mdb", path); unlink(file);
        snprintf(file, sizeof(file), "%s/lock.mdb", path); unlink(file);
        rmdir(path);
    }
    if (!status)
        printf("PASS: cross-process reset KeyTags lifecycle (numeric=%d)\n", numeric);
    return status;
}

int main(void) {
    if (run_mode(0) != 0) return 1;
    if (run_mode(1) != 0) return 1;
    puts("PASS: Stage988 cross-process reset and KeyTags DBI lifecycle");
    return 0;
}
