#define _GNU_SOURCE
#include "lmdb.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <windows.h>
#define unlink _unlink
#define rmdir _rmdir
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static int make_root(char *root, size_t cap, const char *tag) {
#if defined(_WIN32)
    char temp[MAX_PATH]; unsigned attempt;
    DWORD n = GetTempPathA((DWORD)sizeof(temp), temp);
    if (n == 0 || n >= sizeof(temp)) return 0;
    for (attempt = 0; attempt < 100; ++attempt) {
        int written = snprintf(root, cap, "%sflatl-dbi-%s-%lu-%u", temp, tag,
                               (unsigned long)GetCurrentProcessId(), attempt);
        if (written <= 0 || (size_t)written >= cap) return 0;
        if (_mkdir(root) == 0) return 1;
    }
    return 0;
#else
    const char *tmpdir = getenv("TMPDIR");
    size_t tmp_len;
    int n;
    if (!tmpdir || !tmpdir[0]) tmpdir = "/tmp";
    tmp_len = strlen(tmpdir);
    n = snprintf(root, cap, "%s%sflatl-dbi-%s-XXXXXX",
                 tmpdir, tmp_len && tmpdir[tmp_len - 1] == '/' ? "" : "/", tag);
    return n > 0 && (size_t)n < cap && mkdtemp(root) != NULL;
#endif
}

static void remove_root(const char *root) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/data.mdb", root); (void)unlink(path);
    snprintf(path, sizeof(path), "%s/lock.mdb", root); (void)unlink(path);
    (void)rmdir(root);
}

static int env_open(const char *root, MDB_env **out) {
    int rc = mdb_env_create(out);
    if (rc == 0) rc = mdb_env_set_maxdbs(*out, 16);
    if (rc == 0) rc = mdb_env_open(*out, root, MDB_NOTLS, 0664);
    if (rc != 0 && *out) { mdb_env_close(*out); *out = NULL; }
    return rc;
}

static int seed_index(const char *root) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi dbi = 0;
    MDB_val key, value; int rc;
    rc = env_open(root, &env);
    if (rc == 0) rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc == 0) rc = mdb_dbi_open(txn, "idx", MDB_CREATE, &dbi);
    if (rc == 0) {
        key.mv_data = (void *)"a"; key.mv_size = 1; value.mv_data = (void *)"A"; value.mv_size = 1;
        rc = mdb_put(txn, dbi, &key, &value, 0);
    }
    if (rc == 0) {
        key.mv_data = (void *)"b"; key.mv_size = 1; value.mv_data = (void *)"B"; value.mv_size = 1;
        rc = mdb_put(txn, dbi, &key, &value, 0);
    }
    if (rc == 0) {
        key.mv_data = (void *)"c"; key.mv_size = 1; value.mv_data = (void *)"C"; value.mv_size = 1;
        rc = mdb_put(txn, dbi, &key, &value, 0);
    }
    if (txn) { if (rc == 0) rc = mdb_txn_commit(txn); else mdb_txn_abort(txn); }
    if (env) mdb_env_close(env);
    return rc;
}

static int slot_reuse_case(void) {
    char root[512]; MDB_env *env = NULL; MDB_txn *txn = NULL;
    MDB_dbi a = 0, b = 0, c = 0, reopened = 0; int rc = 0, failed = 0;
    if (!make_root(root, sizeof(root), "slot-reuse")) return 1;
    if ((rc = mdb_env_create(&env)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_env_set_maxdbs(env, 2)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_env_open(env, root, MDB_NOTLS, 0664)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_begin(env, NULL, 0, &txn)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(txn, "slot_a", MDB_CREATE, &a)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(txn, "slot_b", MDB_CREATE, &b)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_commit(txn)) != 0) { txn = NULL; failed = 1; goto done; }
    txn = NULL;

    /* Closing a local handle frees its DBI slot but does not delete the named DB. */
    mdb_dbi_close(env, a);
    if ((rc = mdb_txn_begin(env, NULL, 0, &txn)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(txn, "slot_c", MDB_CREATE, &c)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_commit(txn)) != 0) { txn = NULL; failed = 1; goto done; }
    txn = NULL;

    mdb_dbi_close(env, b); mdb_dbi_close(env, c);
    if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(txn, "slot_a", 0, &reopened)) != 0) { failed = 1; goto done; }
    mdb_txn_abort(txn); txn = NULL;
    puts("PASS: dbi-slot-reuse-close-frees-local-slot-name-remains-reopenable");

done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    remove_root(root);
    if (failed) fprintf(stderr, "FAIL: DBI slot reuse: %s (%d)\n", mdb_strerror(rc), rc);
    return failed;
}

static int key_is(const MDB_val *key, const char *expected) {
    size_t n = strlen(expected);
    return key->mv_size == n && memcmp(key->mv_data, expected, n) == 0;
}

static int same_process_case(int del, int recreate) {
    char root[512]; MDB_env *env = NULL; MDB_txn *reader = NULL, *writer = NULL, *fresh = NULL;
    MDB_dbi dbi = 0, new_dbi = 0; MDB_cursor *cursor = NULL, *fresh_cursor = NULL;
    MDB_val key, value; int rc = 0, failed = 0;
    if (!make_root(root, sizeof(root), del ? "same-del1" : "same-del0")) return 1;
    if ((rc = seed_index(root)) != 0) { fprintf(stderr, "seed failed: %s\n", mdb_strerror(rc)); failed = 1; goto done; }
    if ((rc = env_open(root, &env)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &reader)) != 0) { fprintf(stderr, "reader begin rc=%d\n", rc); failed = 1; goto done; }
    if ((rc = mdb_dbi_open(reader, "idx", 0, &dbi)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_cursor_open(reader, dbi, &cursor)) != 0) { failed = 1; goto done; }
    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST)) != 0 || !key_is(&key, "a")) { failed = 1; goto done; }

    if ((rc = mdb_txn_begin(env, NULL, 0, &writer)) != 0) { fprintf(stderr, "writer begin rc=%d\n", rc); failed = 1; goto done; }
    if ((rc = mdb_dbi_open(writer, "idx", 0, &dbi)) != 0) { fprintf(stderr, "writer DBI open rc=%d\n", rc); failed = 1; goto done; }
    if ((rc = mdb_drop(writer, dbi, del)) != 0) { fprintf(stderr, "drop rc=%d\n", rc); failed = 1; goto done; }
    if ((rc = mdb_txn_commit(writer)) != 0) { fprintf(stderr, "writer commit rc=%d\n", rc); writer = NULL; failed = 1; goto done; }
    writer = NULL;

    if (recreate) {
        if ((rc = mdb_txn_begin(env, NULL, 0, &writer)) != 0) { fprintf(stderr, "writer begin rc=%d\n", rc); failed = 1; goto done; }
        if ((rc = mdb_dbi_open(writer, "idx", MDB_CREATE, &new_dbi)) != 0) { fprintf(stderr, "reopen create rc=%d\n", rc); failed = 1; goto done; }
        key.mv_data = (void *)"new"; key.mv_size = 3; value.mv_data = (void *)"N"; value.mv_size = 1;
        if ((rc = mdb_put(writer, new_dbi, &key, &value, 0)) != 0) { failed = 1; goto done; }
        if ((rc = mdb_txn_commit(writer)) != 0) { fprintf(stderr, "writer commit rc=%d\n", rc); writer = NULL; failed = 1; goto done; }
        writer = NULL;
    }

    key.mv_data = NULL; key.mv_size = 0;
    rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    if (rc != 0 || !key_is(&key, "b")) {
        fprintf(stderr, "same-process del=%d recreate=%d old cursor next: rc=%d (%s)\n", del, recreate, rc, mdb_strerror(rc));
        failed = 1; goto done;
    }
    key.mv_data = NULL; key.mv_size = 0;
    rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    if (rc != 0 || !key_is(&key, "c")) { failed = 1; goto done; }

    if (recreate) {
        if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &fresh)) != 0) { fprintf(stderr, "fresh begin rc=%d\n", rc); failed = 1; goto done; }
        if ((rc = mdb_dbi_open(fresh, "idx", 0, &new_dbi)) != 0) { failed = 1; goto done; }
        if ((rc = mdb_cursor_open(fresh, new_dbi, &fresh_cursor)) != 0) { failed = 1; goto done; }
        key.mv_data = NULL; key.mv_size = 0;
        if ((rc = mdb_cursor_get(fresh_cursor, &key, &value, MDB_FIRST)) != 0 || !key_is(&key, "new")) { failed = 1; goto done; }
    } else {
        if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &fresh)) != 0) { fprintf(stderr, "fresh begin rc=%d\n", rc); failed = 1; goto done; }
        rc = mdb_dbi_open(fresh, "idx", 0, &new_dbi);
        if (del == 0) {
            if (rc != 0) { failed = 1; goto done; }
            if ((rc = mdb_cursor_open(fresh, new_dbi, &fresh_cursor)) != 0) { failed = 1; goto done; }
            key.mv_data = NULL; key.mv_size = 0;
            rc = mdb_cursor_get(fresh_cursor, &key, &value, MDB_FIRST);
            if (rc != MDB_NOTFOUND) { failed = 1; goto done; }
        } else if (rc != MDB_NOTFOUND) { failed = 1; goto done; }
    }
    printf("PASS: same-process del=%d recreate=%d old-snapshot-and-new-view\n", del, recreate);

done:
    if (writer) mdb_txn_abort(writer);
    if (fresh_cursor) mdb_cursor_close(fresh_cursor);
    if (fresh) mdb_txn_abort(fresh);
    if (cursor) mdb_cursor_close(cursor);
    if (reader) mdb_txn_abort(reader);
    if (env) mdb_env_close(env);
    remove_root(root);
    if (failed) fprintf(stderr, "same-process del=%d recreate=%d failed: %s (%d)\n", del, recreate, mdb_strerror(rc), rc);
    return failed;
}

typedef struct {
    MDB_env *env;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int ready;
    int proceed;
    int finished;
    int failed;
    int lmdb_rc;
} ThreadReader;

static void *hold_same_process_reader(void *opaque) {
    ThreadReader *state = (ThreadReader *)opaque;
    MDB_txn *txn = NULL; MDB_dbi dbi = 0; MDB_cursor *cursor = NULL;
    MDB_val key, value; int rc = 0;
    if ((rc = mdb_txn_begin(state->env, NULL, MDB_RDONLY, &txn)) != 0) goto reader_done;
    if ((rc = mdb_dbi_open(txn, "idx", 0, &dbi)) != 0) goto reader_done;
    if ((rc = mdb_cursor_open(txn, dbi, &cursor)) != 0) goto reader_done;
    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST)) != 0 || !key_is(&key, "a")) { if (rc == 0) rc = MDB_CORRUPTED; goto reader_done; }

    pthread_mutex_lock(&state->mutex);
    state->ready = 1; pthread_cond_broadcast(&state->cond);
    while (!state->proceed) pthread_cond_wait(&state->cond, &state->mutex);
    pthread_mutex_unlock(&state->mutex);

    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT)) != 0 || !key_is(&key, "b")) { if (rc == 0) rc = MDB_CORRUPTED; goto reader_done; }
    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT)) != 0 || !key_is(&key, "c")) { if (rc == 0) rc = MDB_CORRUPTED; goto reader_done; }

reader_done:
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    pthread_mutex_lock(&state->mutex);
    state->lmdb_rc = rc; state->failed = rc != 0; state->finished = 1;
    if (!state->ready) state->ready = 1;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
    return NULL;
}

static int same_process_thread_case(int del) {
    char root[512]; MDB_env *env = NULL; MDB_txn *writer = NULL;
    MDB_dbi dbi = 0; ThreadReader reader; pthread_t thread; int rc = 0, failed = 0, started = 0;
    if (!make_root(root, sizeof(root), del ? "thread-del1" : "thread-del0")) return 1;
    if ((rc = seed_index(root)) != 0) { failed = 1; goto done; }
    if ((rc = env_open(root, &env)) != 0) { failed = 1; goto done; }
    memset(&reader, 0, sizeof(reader)); reader.env = env;
    if (pthread_mutex_init(&reader.mutex, NULL) != 0) { failed = 1; goto done; }
    if (pthread_cond_init(&reader.cond, NULL) != 0) { pthread_mutex_destroy(&reader.mutex); failed = 1; goto done; }
    if (pthread_create(&thread, NULL, hold_same_process_reader, &reader) != 0) { pthread_cond_destroy(&reader.cond); pthread_mutex_destroy(&reader.mutex); failed = 1; goto done; }
    started = 1;
    pthread_mutex_lock(&reader.mutex);
    while (!reader.ready) pthread_cond_wait(&reader.cond, &reader.mutex);
    pthread_mutex_unlock(&reader.mutex);
    if (reader.failed) { failed = 1; goto release_reader; }

    if ((rc = mdb_txn_begin(env, NULL, 0, &writer)) != 0) { failed = 1; goto release_reader; }
    if ((rc = mdb_dbi_open(writer, "idx", 0, &dbi)) != 0) { failed = 1; goto release_reader; }
    if ((rc = mdb_drop(writer, dbi, del)) != 0) { failed = 1; goto release_reader; }
    if ((rc = mdb_txn_commit(writer)) != 0) { writer = NULL; failed = 1; goto release_reader; }
    writer = NULL;

release_reader:
    if (writer) { mdb_txn_abort(writer); writer = NULL; }
    pthread_mutex_lock(&reader.mutex);
    reader.proceed = 1; pthread_cond_broadcast(&reader.cond);
    pthread_mutex_unlock(&reader.mutex);
    if (started && pthread_join(thread, NULL) != 0) failed = 1;
    if (reader.failed) { rc = reader.lmdb_rc; failed = 1; }
    pthread_cond_destroy(&reader.cond); pthread_mutex_destroy(&reader.mutex);
    if (!failed) printf("PASS: same-process-thread del=%d active-cursor-across-drop\n", del);

done:
    if (writer) mdb_txn_abort(writer);
    if (env) mdb_env_close(env);
    remove_root(root);
    if (failed) fprintf(stderr, "FAIL: same-process-thread del=%d rc=%d (%s)\n", del, rc, mdb_strerror(rc));
    return failed;
}

static int deferred_close_case(void) {
    char root[512]; MDB_env *env = NULL; MDB_txn *reader = NULL, *writer = NULL, *fresh = NULL;
    MDB_dbi dbi = 0, reopened = 0; MDB_cursor *cursor = NULL, *fresh_cursor = NULL;
    MDB_val key, value; int rc = 0, failed = 0;
    if (!make_root(root, sizeof(root), "deferred-close")) return 1;
    if ((rc = seed_index(root)) != 0) { failed = 1; goto done; }
    if ((rc = env_open(root, &env)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &reader)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(reader, "idx", 0, &dbi)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_cursor_open(reader, dbi, &cursor)) != 0) { failed = 1; goto done; }
    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST)) != 0 || !key_is(&key, "a")) { failed = 1; goto done; }
    if ((rc = mdb_txn_begin(env, NULL, 0, &writer)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(writer, "idx", 0, &dbi)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_drop(writer, dbi, 0)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_txn_commit(writer)) != 0) { writer = NULL; failed = 1; goto done; }
    writer = NULL;
    key.mv_data = NULL; key.mv_size = 0;
    if ((rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT)) != 0 || !key_is(&key, "b")) { failed = 1; goto done; }

    /* The old reader and cursor are now fully drained. Only now close the local DBI handle. */
    mdb_cursor_close(cursor); cursor = NULL;
    mdb_txn_abort(reader); reader = NULL;
    mdb_dbi_close(env, dbi);

    if ((rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &fresh)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_dbi_open(fresh, "idx", 0, &reopened)) != 0) { failed = 1; goto done; }
    if ((rc = mdb_cursor_open(fresh, reopened, &fresh_cursor)) != 0) { failed = 1; goto done; }
    key.mv_data = NULL; key.mv_size = 0;
    rc = mdb_cursor_get(fresh_cursor, &key, &value, MDB_FIRST);
    if (rc != MDB_NOTFOUND) { failed = 1; goto done; }
    puts("PASS: del0-manual-dbi-close-after-reader-drain-name-reopens-empty");

done:
    if (writer) mdb_txn_abort(writer);
    if (fresh_cursor) mdb_cursor_close(fresh_cursor);
    if (fresh) mdb_txn_abort(fresh);
    if (cursor) mdb_cursor_close(cursor);
    if (reader) mdb_txn_abort(reader);
    if (env) mdb_env_close(env);
    remove_root(root);
    if (failed) fprintf(stderr, "FAIL: deferred DBI close: %s (%d)\n", mdb_strerror(rc), rc);
    return failed;
}

#if !defined(_WIN32)
static int write_byte(int fd, char value) { return write(fd, &value, 1) == 1 ? 0 : -1; }
static int read_byte(int fd, char *value) { return read(fd, value, 1) == 1 ? 0 : -1; }

static int cross_process_case(int del) {
    char root[512], signal = 0; int parent_to_child[2], child_to_parent[2];
    pid_t pid; int status = 0, failed = 0;
    if (!make_root(root, sizeof(root), del ? "cross-del1" : "cross-del0")) return 1;
    if (seed_index(root) != 0) { remove_root(root); return 1; }
    if (pipe(parent_to_child) != 0 || pipe(child_to_parent) != 0) { remove_root(root); return 1; }
    pid = fork();
    if (pid < 0) { remove_root(root); return 1; }
    if (pid == 0) {
        MDB_env *env = NULL; MDB_txn *reader = NULL, *fresh = NULL; MDB_dbi dbi = 0;
        MDB_cursor *cursor = NULL; MDB_val key, value; int rc = 0, child_failed = 0;
        close(parent_to_child[1]); close(child_to_parent[0]);
        if ((rc = env_open(root, &env)) != 0) child_failed = 1;
        if (!child_failed && (rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &reader)) != 0) child_failed = 1;
        if (!child_failed && (rc = mdb_dbi_open(reader, "idx", 0, &dbi)) != 0) child_failed = 1;
        if (!child_failed && (rc = mdb_cursor_open(reader, dbi, &cursor)) != 0) child_failed = 1;
        key.mv_data = NULL; key.mv_size = 0;
        if (!child_failed && ((rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST)) != 0 || !key_is(&key, "a"))) child_failed = 1;
        (void)write_byte(child_to_parent[1], child_failed ? 'E' : 'R');
        if (!child_failed && read_byte(parent_to_child[0], &signal) != 0) child_failed = 1;
        if (!child_failed && signal != 'D') child_failed = 1;
        key.mv_data = NULL; key.mv_size = 0;
        if (!child_failed && ((rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT)) != 0 || !key_is(&key, "b"))) child_failed = 1;
        if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
        if (reader) { mdb_txn_abort(reader); reader = NULL; }
        /* This process owns a separate local DBI handle. Retire it only after
         * its old cursor and transaction have drained, regardless of del mode. */
        if (!child_failed) mdb_dbi_close(env, dbi);
        if (!child_failed && (rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &fresh)) != 0) child_failed = 1;
        if (!child_failed) {
            rc = mdb_dbi_open(fresh, "idx", 0, &dbi);
            if (del == 0) child_failed = rc != 0;
            else child_failed = rc != MDB_NOTFOUND;
        }
        if (fresh) mdb_txn_abort(fresh);
        if (env) mdb_env_close(env);
        close(parent_to_child[0]); close(child_to_parent[1]);
        _exit(child_failed ? 21 : 0);
    }

    close(parent_to_child[0]); close(child_to_parent[1]);
    if (read_byte(child_to_parent[0], &signal) != 0 || signal != 'R') failed = 1;
    if (!failed) {
        MDB_env *env = NULL; MDB_txn *writer = NULL; MDB_dbi dbi = 0; int rc;
        if ((rc = env_open(root, &env)) != 0) failed = 1;
        if (!failed && (rc = mdb_txn_begin(env, NULL, 0, &writer)) != 0) failed = 1;
        if (!failed && (rc = mdb_dbi_open(writer, "idx", 0, &dbi)) != 0) failed = 1;
        if (!failed && (rc = mdb_drop(writer, dbi, del)) != 0) failed = 1;
        if (!failed && (rc = mdb_txn_commit(writer)) != 0) { writer = NULL; failed = 1; }
        else if (writer) { writer = NULL; }
        if (writer) mdb_txn_abort(writer);
        if (env) mdb_env_close(env);
    }
    (void)write_byte(parent_to_child[1], failed ? 'X' : 'D');
    close(parent_to_child[1]); close(child_to_parent[0]);
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) failed = 1;
    remove_root(root);
    if (failed) fprintf(stderr, "FAIL: cross-process del=%d status=%d\n", del, status);
    else printf("PASS: cross-process del=%d old-reader-and-new-open-after-local-close\n", del);
    return failed;
}
#endif

typedef struct {
    pthread_mutex_t mutex;
    unsigned txn_refs;
    unsigned cursor_refs;
    int retired;
    int closed;
    unsigned close_count;
} LeaseProbe;

static int lease_acquire(LeaseProbe *p, int cursor) {
    int ok; pthread_mutex_lock(&p->mutex);
    ok = !p->retired && !p->closed;
    if (ok) { if (cursor) p->cursor_refs++; else p->txn_refs++; }
    pthread_mutex_unlock(&p->mutex); return ok;
}

static int lease_maybe_close(LeaseProbe *p) {
    int close_now = 0;
    if (p->retired && p->txn_refs == 0 && p->cursor_refs == 0 && !p->closed) {
        p->closed = 1; p->close_count++; close_now = 1;
    }
    return close_now;
}

static int lease_retire(LeaseProbe *p) {
    int close_now; pthread_mutex_lock(&p->mutex);
    p->retired = 1; close_now = lease_maybe_close(p);
    pthread_mutex_unlock(&p->mutex); return close_now;
}

static int lease_release(LeaseProbe *p, int cursor) {
    int close_now; pthread_mutex_lock(&p->mutex);
    if (cursor) {
        if (p->cursor_refs == 0) { pthread_mutex_unlock(&p->mutex); return -1; }
        p->cursor_refs--;
    } else {
        if (p->txn_refs == 0) { pthread_mutex_unlock(&p->mutex); return -1; }
        p->txn_refs--;
    }
    close_now = lease_maybe_close(p);
    pthread_mutex_unlock(&p->mutex); return close_now;
}

typedef struct { LeaseProbe *probe; int cursor; int close_now; } ReleaseJob;
static void *release_lease_thread(void *opaque) {
    ReleaseJob *job = (ReleaseJob *)opaque;
    job->close_now = lease_release(job->probe, job->cursor);
    return NULL;
}

static int registry_case(void) {
    LeaseProbe p; ReleaseJob txn_job, cursor_job; pthread_t txn_thread, cursor_thread;
    int txn_ok, cursor_ok, close_now;
    memset(&p, 0, sizeof(p));
    if (pthread_mutex_init(&p.mutex, NULL) != 0) return 1;
    txn_ok = lease_acquire(&p, 0);
    cursor_ok = lease_acquire(&p, 1);
    if (!txn_ok || !cursor_ok || p.txn_refs != 1 || p.cursor_refs != 1) goto fail;
    close_now = lease_retire(&p);
    if (close_now || !p.retired || p.closed || p.close_count != 0) goto fail;
    if (lease_acquire(&p, 0) || lease_acquire(&p, 1)) goto fail;
    txn_job.probe = &p; txn_job.cursor = 0; txn_job.close_now = 0;
    cursor_job.probe = &p; cursor_job.cursor = 1; cursor_job.close_now = 0;
    if (pthread_create(&txn_thread, NULL, release_lease_thread, &txn_job) != 0) goto fail;
    if (pthread_create(&cursor_thread, NULL, release_lease_thread, &cursor_job) != 0) {
        (void)pthread_join(txn_thread, NULL); goto fail;
    }
    if (pthread_join(txn_thread, NULL) != 0 || pthread_join(cursor_thread, NULL) != 0) goto fail;
    if (p.txn_refs != 0 || p.cursor_refs != 0 || !p.closed || p.close_count != 1) goto fail;
    if ((txn_job.close_now + cursor_job.close_now) != 1) goto fail;
    if (lease_release(&p, 0) != -1 || lease_release(&p, 1) != -1) goto fail;
    pthread_mutex_destroy(&p.mutex);
    puts("PASS: local-refcount transaction+cursor leases retire-denies-new-acquire close-once-after-drain");
    return 0;
fail:
    pthread_mutex_destroy(&p.mutex);
    fprintf(stderr, "FAIL: local transaction/cursor refcount registry prototype\n");
    return 1;
}

int main(void) {
    int failed = 0;
    failed |= same_process_case(0, 0);
    failed |= same_process_case(1, 0);
    failed |= same_process_case(0, 1);
    failed |= same_process_case(1, 1);
    failed |= slot_reuse_case();
    failed |= same_process_thread_case(0);
    failed |= same_process_thread_case(1);
    failed |= deferred_close_case();
#if !defined(_WIN32)
    failed |= cross_process_case(0);
    failed |= cross_process_case(1);
#else
    puts("SKIP: cross-process fork probe is POSIX-only");
#endif
    failed |= registry_case();
    if (failed) return 1;
    puts("PASS: DBI lifecycle probe complete");
    return 0;
}
