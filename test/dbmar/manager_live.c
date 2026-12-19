/* Stage1069 live manager integration test (requires FLAT_DBMAR_DSN). */
#include "flat_dbmar_manager.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    const char *dsn = getenv("FLAT_DBMAR_DSN");
    FlatDbmarManager manager, other;
    uint64_t db1 = 0, db2 = 0, foreign_db = 0;
    uint64_t st1 = 0, st2 = 0;
    int has_row = 0;
    char error[1024] = {0};

    if (!dsn || !dsn[0]) {
        fputs("FLAT_DBMAR_DSN is required\n", stderr);
        return 2;
    }
    assert(flat_dbmar_manager_init(&manager) == 0);
    assert(flat_dbmar_manager_init(&other) == 0);

    assert(flat_dbmar_manager_open(&manager, dsn, &db1, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_open(&manager, dsn, &db2, error, sizeof(error)) == 0);
    assert(db1 != db2);
    assert(flat_dbmar_manager_exec(&manager, db1, "SET @manager_probe = 111", error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_exec(&manager, db2, "SET @manager_probe = 222", error, sizeof(error)) == 0);

    /* Prepared statements remain attached to their own persistent connection. */
    assert(flat_dbmar_manager_prepare(&manager, db1, "SELECT @manager_probe", &st1, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_prepare(&manager, db2, "SELECT @manager_probe", &st2, error, sizeof(error)) == 0);
    assert(st1 != st2);
    assert(flat_dbmar_manager_step(&manager, st1, &has_row, error, sizeof(error)) == 0 && has_row);
    has_row = 0;
    assert(flat_dbmar_manager_step(&manager, st2, &has_row, error, sizeof(error)) == 0 && has_row);

    /* Manager-issued IDs are not valid in a different manager. */
    assert(flat_dbmar_manager_open(&other, dsn, &foreign_db, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_close(&other, db1, error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_exec(&other, db2, "SELECT 1", error, sizeof(error)) != 0);

    /* Finalize invalidates the statement ID; closing db2 invalidates its statement. */
    assert(flat_dbmar_manager_finalize(&manager, st1, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_finalize(&manager, st1, error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_close(&manager, db2, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_step(&manager, st2, &has_row, error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_finalize(&manager, st2, error, sizeof(error)) != 0);

    assert(flat_dbmar_manager_close(&manager, db1, error, sizeof(error)) == 0);
    assert(flat_dbmar_manager_close(&manager, db1, error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_close(&other, foreign_db, error, sizeof(error)) == 0);
    flat_dbmar_manager_destroy(&manager);
    flat_dbmar_manager_destroy(&other);
    puts("dbmar manager live integration: OK");
    return 0;
}
