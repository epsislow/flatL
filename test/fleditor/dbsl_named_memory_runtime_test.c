#include "flat_dbsl_runtime.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int read_value(sqlite3 *db, int expected) {
    sqlite3_stmt *stmt = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(db, "SELECT v FROM persistent_values", -1, &stmt, NULL) == SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) == expected) ok = 1;
    if (stmt) sqlite3_finalize(stmt);
    return ok;
}

int main(void) {
    FlatDbslRuntime runtime;
    uint32_t id = 0;
    char error[256];
    size_t snapshot_size;
    unsigned char *snapshot;

    flat_dbsl_named_memory_snapshot_clear();
    flat_dbsl_runtime_init(&runtime);
    assert(flat_dbsl_open(&runtime, ":mem:cache:", &id, error, sizeof(error)) == 0);
    assert(sqlite3_exec(runtime.entries[0].db,
        "CREATE TABLE persistent_values(v INTEGER); INSERT INTO persistent_values VALUES(42);",
        NULL, NULL, NULL) == SQLITE_OK);
    assert(flat_dbsl_close(&runtime, id, error, sizeof(error)) == 0);
    assert(flat_dbsl_named_memory_snapshot_count() == 1);

    /* Closing and reopening the last connection in one runtime keeps the named identity. */
    assert(flat_dbsl_open(&runtime, ":mem:cache:", &id, error, sizeof(error)) == 0);
    assert(read_value(runtime.entries[0].db, 42));
    flat_dbsl_runtime_destroy(&runtime);
    assert(flat_dbsl_named_memory_snapshot_count() == 1);

    snapshot_size = flat_dbsl_named_memory_snapshot_size(0);
    assert(snapshot_size > 16);
    snapshot = (unsigned char *)malloc(snapshot_size);
    assert(snapshot != NULL);
    assert(flat_dbsl_named_memory_snapshot_copy(0, snapshot, snapshot_size) == 0);
    flat_dbsl_named_memory_snapshot_clear();

    /* The JavaScript host stages this IndexedDB payload before the next Run. */
    assert(flat_dbsl_named_memory_stage("cache", snapshot, snapshot_size) == 0);
    free(snapshot);
    flat_dbsl_runtime_init(&runtime);
    assert(flat_dbsl_open(&runtime, ":mem:cache:", &id, error, sizeof(error)) == 0);
    assert(read_value(runtime.entries[0].db, 42));
    assert(flat_dbsl_open(&runtime, ":mem:other:", &id, error, sizeof(error)) == 0);
    assert(sqlite3_exec(runtime.entries[1].db,
        "SELECT * FROM persistent_values", NULL, NULL, NULL) == SQLITE_ERROR);
    flat_dbsl_runtime_destroy(&runtime);
    assert(flat_dbsl_named_memory_snapshot_count() == 2);
    flat_dbsl_named_memory_snapshot_clear();

    puts("PASS dbsl_named_memory_runtime_test: isolated names, close/reopen, staged restore and teardown snapshot");
    return 0;
}
