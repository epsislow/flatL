#include "flat_ffi_library.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *what, const char *error) {
    fprintf(stderr, "ffi.exports test failed: %s (%s)\n", what, error ? error : "");
    return 1;
}

int main(int argc, char **argv) {
    FlatFfiLibraryManager *manager;
    FlatFfiLibraryHandle library = 0;
    FlatFfiExportInfo *exports = NULL;
    size_t count = 0, i;
    int found_function = 0, found_object = 0;
    char error[256] = {0};

    if (argc != 2) return fail("expected fixture path", "");
    manager = flat_ffi_library_manager_create();
    if (!manager) return fail("manager create", "");
    if (flat_ffi_library_open(manager, argv[1], &library, error, sizeof(error)))
        return fail("library open", error);
    if (flat_ffi_library_exports(manager, library, &exports, &count, error, sizeof(error)))
        return fail("ELF export enumeration", error);
    if (!count) return fail("empty export list", "");
    for (i = 0; i < count; ++i) {
        if (!exports[i].name || !exports[i].name[0]) return fail("empty symbol name", "");
        if (i && strcmp(exports[i - 1].name, exports[i].name) > 0)
            return fail("results not sorted", "");
        if (strcmp(exports[i].name, "flat_test_add") == 0) {
            found_function = strcmp(exports[i].kind, "function") == 0 &&
                              exports[i].address != 0 && exports[i].size != 0;
        }
        if (strcmp(exports[i].name, "flat_test_global_counter") == 0) {
            found_object = strcmp(exports[i].kind, "object") == 0 &&
                           exports[i].address != 0 && exports[i].size == sizeof(int32_t);
        }
    }
    flat_ffi_library_exports_free(exports, count);
    if (!found_function) return fail("function metadata", "");
    if (!found_object) return fail("global object metadata", "");
    if (flat_ffi_library_close(manager, library, error, sizeof(error)))
        return fail("library close", error);
    flat_ffi_library_manager_destroy(manager);
    puts("ffi.exports ELF enumeration: PASS");
    return 0;
}
