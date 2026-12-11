#define _XOPEN_SOURCE 700
#include "flat_file.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    char path[] = "/tmp/flatl-file-project-path-XXXXXX";
    int fd = mkstemp(path);
    FlatFileTable table;
    uint32_t id = 0;
    const char *stored;

    assert(fd >= 0);
    assert(write(fd, "sqlite-bytes", 12) == 12);
    assert(close(fd) == 0);

    flat_file_table_init(&table);
    assert(flat_file_open(&table, path, FLAT_FILE_MODE_READ, &id) == 0);
    assert(flat_file_set_project_path(&table, id, "data/orders.db") == 0);
    stored = flat_file_project_path(&table, id);
    assert(stored && strcmp(stored, "data/orders.db") == 0);
    assert(flat_file_close(&table, id) == 0);
    assert(flat_file_project_path(&table, id) == NULL);

    assert(flat_file_open(&table, path, FLAT_FILE_MODE_READ, &id) == 0);
    assert(flat_file_set_project_path(&table, id, "data/orders.db") == 0);
    flat_file_table_close_all(&table);
    assert(table.slots[id].in_use == 0 && table.slots[id].project_path == NULL);
    assert(unlink(path) == 0);
    puts("PASS flat_file_project_path_test");
    return 0;
}
