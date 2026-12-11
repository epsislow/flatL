#define _XOPEN_SOURCE 700
#include "flat_dbsl_runtime.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int has_name(char names[][FLAT_DBSL_PROJECT_PATH_NAME_MAX], int count, const char *name) {
    int i;
    for (i = 0; i < count; i++) if (strcmp(names[i], name) == 0) return 1;
    return 0;
}

int main(void) {
    char root[] = "/tmp/flatl-dbsl-fs-XXXXXX";
    char prefix[512];
    char resolved[4096];
    char names[8][FLAT_DBSL_PROJECT_PATH_NAME_MAX];
    char error[256];
    FlatDbslRuntime runtime;
    uint32_t orders_id = 0, nested_id = 0, reopened_id = 0;
    int count = 0;

    assert(mkdtemp(root) != NULL);
    assert(snprintf(prefix, sizeof(prefix), "%s/", root) < (int)sizeof(prefix));
    assert(flat_dbsl_set_path_prefix(prefix) == 0);
    assert(flat_dbsl_clear_project_paths() == 0);
    flat_dbsl_runtime_init(&runtime);

    /* Opening a relative project DB automatically registers it in the overlay. */
    assert(flat_dbsl_open(&runtime, "data/orders.db", &orders_id, error, sizeof(error)) == 0);
    assert(orders_id != 0);
    assert(flat_dbsl_resolve_project_path("data/orders.db", resolved, sizeof(resolved)) == 1);
    assert(strstr(resolved, "/data/orders.db") != NULL);
    assert(flat_dbsl_resolve_project_path("/fleditor/data/orders.db", resolved, sizeof(resolved)) == 1);
    assert(flat_dbsl_resolve_project_path("ordinary.db", resolved, sizeof(resolved)) == 0);
    assert(flat_dbsl_project_path_is_open("data/orders.db") == 1);
    assert(flat_dbsl_project_path_file_open("data/orders.db") == -2);
    assert(flat_dbsl_project_fs_merge_dir("data", names, 8, &count) == 0);
    assert(count == 1 && has_name(names, count, "orders.db"));
    assert(flat_dbsl_project_dir_has_children("data") == 1);

    /* Nested DB paths appear as directory entries, not flattened file names. */
    assert(flat_dbsl_open(&runtime, "data/nested/archive.sqlite", &nested_id, error, sizeof(error)) == 0);
    count = 0;
    assert(flat_dbsl_project_fs_merge_dir("data", names, 8, &count) == 0);
    assert(count == 2 && has_name(names, count, "orders.db") && has_name(names, count, "nested"));
    count = 0;
    assert(flat_dbsl_project_fs_merge_dir("data/nested", names, 8, &count) == 0);
    assert(count == 1 && strcmp(names[0], "archive.sqlite") == 0);
    assert(flat_dbsl_project_dir_has_children("data/nested") == 1);

    assert(flat_dbsl_close(&runtime, orders_id, error, sizeof(error)) == 0);
    assert(flat_dbsl_project_path_is_open("data/orders.db") == 0);
    assert(flat_dbsl_project_path_file_open("data/orders.db") == 0);
    assert(flat_dbsl_project_path_is_file_open("data/orders.db") == 1);
    assert(flat_dbsl_project_path_file_open("data/orders.db") == -3);
    assert(flat_dbsl_open(&runtime, "data/orders.db", &reopened_id, error, sizeof(error)) != 0);
    assert(strcmp(error, "dbsl.path.busy") == 0);
    assert(flat_dbsl_unregister_project_path("data/orders.db") == -3);
    flat_dbsl_project_path_file_close("data/orders.db");
    assert(flat_dbsl_project_path_is_file_open("data/orders.db") == 0);
    assert(flat_dbsl_open(&runtime, "data/orders.db", &reopened_id, error, sizeof(error)) == 0);
    assert(flat_dbsl_close(&runtime, reopened_id, error, sizeof(error)) == 0);
    assert(flat_dbsl_unregister_project_path("data/orders.db") == 0);
    assert(flat_dbsl_resolve_project_path("data/orders.db", resolved, sizeof(resolved)) == 0);
    assert(snprintf(resolved, sizeof(resolved), "%sdata/orders.db", prefix) < (int)sizeof(resolved));
    assert(unlink(resolved) == 0);
    count = 0;
    assert(flat_dbsl_project_fs_merge_dir("data", names, 8, &count) == 0);
    assert(count == 1 && strcmp(names[0], "nested") == 0);

    assert(flat_dbsl_close(&runtime, nested_id, error, sizeof(error)) == 0);
    assert(flat_dbsl_project_path_file_open("data/nested/archive.sqlite") == 0);
    /* Runtime teardown releases an abandoned file lease before file-table teardown. */
    flat_dbsl_runtime_destroy(&runtime);
    assert(flat_dbsl_project_path_is_file_open("data/nested/archive.sqlite") == 0);
    assert(flat_dbsl_unregister_project_path("data/nested/archive.sqlite") == 0);
    assert(snprintf(resolved, sizeof(resolved), "%sdata/nested/archive.sqlite", prefix) < (int)sizeof(resolved));
    assert(unlink(resolved) == 0);
    count = 0;
    assert(flat_dbsl_project_fs_merge_dir("data/nested", names, 8, &count) == 0);
    assert(count == 0);
    assert(flat_dbsl_project_dir_has_children("data") == 0);

    assert(flat_dbsl_clear_project_paths() == 0);
    assert(flat_dbsl_set_path_prefix("") == 0);
    {
        char nested_dir[512], data_dir[512];
        assert(snprintf(nested_dir, sizeof(nested_dir), "%s/data/nested", root) < (int)sizeof(nested_dir));
        assert(snprintf(data_dir, sizeof(data_dir), "%s/data", root) < (int)sizeof(data_dir));
        assert(rmdir(nested_dir) == 0);
        assert(rmdir(data_dir) == 0);
    }
    assert(rmdir(root) == 0);
    puts("PASS dbsl_fs_path_registry_test");
    return 0;
}
