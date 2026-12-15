#include "flat_dblm_runtime.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TASK_ID 206u

typedef struct SharedState {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int callback_entered;
    int release_callback;
    int reader_done;
    int reader_failed;
    int first_lookup_count;
    int second_lookup_count;
    char error[256];
    FlatDblmRuntime *runtime;
    uint32_t db_id;
} SharedState;

static int count_callback(const void *key, size_t key_len,
                          const void *value, size_t value_len, void *user) {
    int *count = (int *)user;
    (void)key; (void)key_len; (void)value; (void)value_len;
    (*count)++;
    return 0;
}

static int blocking_callback(const void *key, size_t key_len,
                             const void *value, size_t value_len, void *user) {
    SharedState *state = (SharedState *)user;
    (void)key; (void)key_len; (void)value; (void)value_len;
    pthread_mutex_lock(&state->mutex);
    state->callback_entered = 1;
    pthread_cond_broadcast(&state->cond);
    while (!state->release_callback)
        pthread_cond_wait(&state->cond, &state->mutex);
    pthread_mutex_unlock(&state->mutex);
    return 0;
}

static void *reader_thread(void *opaque) {
    SharedState *state = (SharedState *)opaque;
    uint32_t tx_id = 0;
    uint64_t count = 0;
    int lmdb_code = 0;
    int callback_count = 0;
    unsigned char encoded_key[17] = {1};
    int rc;
    memcpy(encoded_key + 1, "old@example.test", 16);

    rc = flat_dblm_begin(state->runtime, state->db_id, 1, TASK_ID, &tx_id,
                         state->error, sizeof(state->error), &lmdb_code);
    if (rc != 0) goto done;

    rc = flat_dblm_index_lookup(state->runtime, tx_id, TASK_ID,
            "by_email", 8, "email", 5, encoded_key, sizeof(encoded_key),
            10, 0, blocking_callback, state, &count,
            state->error, sizeof(state->error), &lmdb_code);
    if (rc != 0 || count != 1) { fprintf(stderr, "reader first lookup rc=%d count=%llu err=%s lmdb=%d\n", rc, (unsigned long long)count, state->error, lmdb_code); goto abort_tx; }
    state->first_lookup_count = (int)count;

    /* The read snapshot began before DROP. It must still be able to open a
     * fresh cursor on the retired DBI after DROP has committed. */
    rc = flat_dblm_index_lookup(state->runtime, tx_id, TASK_ID,
            "by_email", 8, "email", 5, encoded_key, sizeof(encoded_key),
            10, 0, count_callback, &callback_count, &count,
            state->error, sizeof(state->error), &lmdb_code);
    if (rc != 0 || count != 1 || callback_count != 1) { fprintf(stderr, "reader second lookup rc=%d count=%llu cb=%d err=%s lmdb=%d\n", rc, (unsigned long long)count, callback_count, state->error, lmdb_code); goto abort_tx; }
    state->second_lookup_count = (int)count;

    rc = flat_dblm_commit(state->runtime, tx_id, TASK_ID,
                          state->error, sizeof(state->error), &lmdb_code);
    tx_id = 0;
    if (rc != 0) { fprintf(stderr, "reader commit rc=%d err=%s lmdb=%d\n", rc, state->error, lmdb_code); goto done; }
    goto done;

abort_tx:
    if (tx_id) {
        (void)flat_dblm_abort(state->runtime, tx_id, TASK_ID,
                              state->error, sizeof(state->error), &lmdb_code);
        tx_id = 0;
    }
done:
    if (tx_id) (void)flat_dblm_abort(state->runtime, tx_id, TASK_ID,
                                     state->error, sizeof(state->error), &lmdb_code);
    pthread_mutex_lock(&state->mutex);
    state->reader_failed = rc != 0 || state->first_lookup_count != 1 ||
                           state->second_lookup_count != 1;
    state->reader_done = 1;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
    return NULL;
}

static int make_temp_dir(char *path, size_t path_size) {
    const char *tmpdir = getenv("TMPDIR");
    size_t tmp_len;
    int n;
    if (!tmpdir || !tmpdir[0]) tmpdir = "/tmp";
    tmp_len = strlen(tmpdir);
    n = snprintf(path, path_size, "%s%sflatl-dblm-drop-retired-XXXXXX",
                 tmpdir, tmp_len && tmpdir[tmp_len - 1] == '/' ? "" : "/");
    return n > 0 && (size_t)n < path_size && mkdtemp(path) != NULL;
}

static void remove_temp_dir(const char *path) {
    char file[512];
    snprintf(file, sizeof(file), "%s/data.mdb", path); unlink(file);
    snprintf(file, sizeof(file), "%s/lock.mdb", path); unlink(file);
    rmdir(path);
}

int main(void) {
    FlatDblmRuntime runtime;
    SharedState state;
    pthread_t reader;
    char path[256], error[256] = {0};
    uint32_t db_id = 0;
    uint64_t count = 0;
    unsigned char encoded_key[17] = {1};
    int lmdb_code = 0, dropped = 0, callback_count = 0, rc = 1;
    memcpy(encoded_key + 1, "old@example.test", 16);

    memset(&state, 0, sizeof(state));
    if (!make_temp_dir(path, sizeof(path))) return 2;
    if (pthread_mutex_init(&state.mutex, NULL) != 0) { remove_temp_dir(path); return 2; }
    if (pthread_cond_init(&state.cond, NULL) != 0) {
        pthread_mutex_destroy(&state.mutex); remove_temp_dir(path); return 2;
    }

    flat_dblm_runtime_init(&runtime);
    state.runtime = &runtime;
    if (flat_dblm_open(&runtime, path, 0, 1000, 1024 * 1024, 0, 0,
                       &db_id, error, sizeof(error), &lmdb_code) != 0) goto done;
    state.db_id = db_id;
    if (flat_dblm_set(&runtime, db_id, TASK_ID, "k1", 2,
            "{\"email\":\"old@example.test\"}", strlen("{\"email\":\"old@example.test\"}"),
            error, sizeof(error), &lmdb_code) != 0) goto done;
    if (flat_dblm_index_define(&runtime, db_id, "by_email", 8,
            "email", 5, 0, error, sizeof(error), &lmdb_code) != 0) goto done;
    if (flat_dblm_index_build(&runtime, db_id, "by_email", 8,
            error, sizeof(error), &lmdb_code) != 0) goto done;
    if (flat_dblm_index_lookup(&runtime, db_id, TASK_ID,
            "by_email", 8, "email", 5, encoded_key, sizeof(encoded_key),
            10, 0, count_callback, &callback_count, &count,
            error, sizeof(error), &lmdb_code) != 0 || count != 1 || callback_count != 1) {
        fprintf(stderr, "initial lookup count=%llu cb=%d err=%s lmdb=%d\n", (unsigned long long)count, callback_count, error, lmdb_code); goto done;
    }

    if (pthread_create(&reader, NULL, reader_thread, &state) != 0) goto done;
    pthread_mutex_lock(&state.mutex);
    while (!state.callback_entered && !state.reader_done)
        pthread_cond_wait(&state.cond, &state.mutex);
    pthread_mutex_unlock(&state.mutex);
    if (state.reader_done) { pthread_join(reader, NULL); goto done; }

    /* Reader callback is blocked with an actual secondary-index cursor open. */
    if (flat_dblm_index_drop(&runtime, db_id, "by_email", 8, &dropped,
            error, sizeof(error), &lmdb_code) != 0 || !dropped) {
        fprintf(stderr, "drop failed dropped=%d err=%s lmdb=%d\n", dropped, error, lmdb_code);
        pthread_mutex_lock(&state.mutex); state.release_callback = 1;
        pthread_cond_broadcast(&state.cond); pthread_mutex_unlock(&state.mutex);
        pthread_join(reader, NULL); goto done;
    }
    pthread_mutex_lock(&state.mutex);
    state.release_callback = 1;
    pthread_cond_broadcast(&state.cond);
    pthread_mutex_unlock(&state.mutex);
    if (pthread_join(reader, NULL) != 0 || state.reader_failed) { fprintf(stderr, "reader failed first=%d second=%d err=%s\n", state.first_lookup_count, state.second_lookup_count, state.error); goto done; }

    /* New snapshots must no longer see the dropped logical index. */
    error[0] = '\0';
    if (flat_dblm_index_lookup(&runtime, db_id, TASK_ID,
            "by_email", 8, "email", 5, encoded_key, sizeof(encoded_key),
            10, 0, count_callback, &callback_count, &count,
            error, sizeof(error), &lmdb_code) == 0 ||
        strcmp(error, "dblm.index.not_found") != 0) { fprintf(stderr, "new lookup after drop unexpected rc error=%s lmdb=%d\n", error, lmdb_code); goto done; }

    /* Recreate the same logical/physical DBI name after the old snapshot has
     * drained. The new generation must be independently queryable. */
    if (flat_dblm_index_define(&runtime, db_id, "by_email", 8,
            "email", 5, 0, error, sizeof(error), &lmdb_code) != 0) goto done;
    if (flat_dblm_index_build(&runtime, db_id, "by_email", 8,
            error, sizeof(error), &lmdb_code) != 0) goto done;
    callback_count = 0; count = 0;
    if (flat_dblm_index_lookup(&runtime, db_id, TASK_ID,
            "by_email", 8, "email", 5, encoded_key, sizeof(encoded_key),
            10, 0, count_callback, &callback_count, &count,
            error, sizeof(error), &lmdb_code) != 0 || count != 1 || callback_count != 1) { fprintf(stderr, "recreated lookup count=%llu cb=%d err=%s lmdb=%d\n", (unsigned long long)count, callback_count, error, lmdb_code); goto done; }

    puts("PASS: DBLM indexDrop retires DBI after active reader/cursor drain and same-name recreate works");
    rc = 0;

done:
    if (db_id) (void)flat_dblm_close(&runtime, db_id, error, sizeof(error), &lmdb_code);
    flat_dblm_runtime_destroy(&runtime);
    pthread_cond_destroy(&state.cond);
    pthread_mutex_destroy(&state.mutex);
    remove_temp_dir(path);
    if (rc != 0) fprintf(stderr, "FAIL: DBLM retired index snapshot/cursor lifecycle: %s (LMDB %d)\n", error, lmdb_code);
    return rc;
}
