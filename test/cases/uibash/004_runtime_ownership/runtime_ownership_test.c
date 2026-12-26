#include "flat_runtime.h"
#include "flat_uibash_core.h"

#include <stdio.h>

int main(void) {
    FlatRuntime *runtime_a = NULL, *runtime_b = NULL, *runtime_c = NULL;
    FlatUibashCore *core_a, *core_b, *core_c;
    uint32_t a1 = 0, a2 = 0, a3 = 0, b1 = 0, c1 = 0;
    int rc = 0;

    runtime_a = flat_runtime_create(NULL);
    runtime_b = flat_runtime_create(NULL);
    if (!runtime_a || !runtime_b) { rc = 1; goto done; }
    core_a = flat_runtime_uibash_core(runtime_a);
    core_b = flat_runtime_uibash_core(runtime_b);
    if (!core_a || !core_b || core_a == core_b) { rc = 2; goto done; }

    if (flat_uibash_term_create(core_a, &a1) != 0 || a1 != 1 ||
        flat_uibash_term_create(core_a, &a2) != 0 || a2 != 2 ||
        flat_uibash_term_create(core_b, &b1) != 0 || b1 != 1) {
        rc = 3; goto done;
    }
    if (flat_uibash_term_count(core_a) != 2 ||
        flat_uibash_term_count(core_b) != 1 ||
        flat_uibash_term_exists(core_a, b1) != 1 ||
        flat_uibash_term_exists(core_b, a2) != 0) {
        rc = 4; goto done;
    }
    if (flat_uibash_term_destroy(core_a, a1) != 0 ||
        flat_uibash_term_create(core_a, &a3) != 0 || a3 != 3 ||
        flat_uibash_term_count(core_a) != 2) {
        rc = 5; goto done;
    }

    /* Runtime destruction must release the Core even with a live entered session. */
    if (flat_uibash_term_enter(core_a, a2) != 0) { rc = 6; goto done; }
    if (flat_runtime_destroy(runtime_a) != 0) { rc = 7; goto done; }
    runtime_a = NULL;
    if (flat_uibash_term_count(core_b) != 1 ||
        flat_uibash_term_exists(core_b, b1) != 1) { rc = 8; goto done; }

    runtime_c = flat_runtime_create(NULL);
    if (!runtime_c) { rc = 9; goto done; }
    core_c = flat_runtime_uibash_core(runtime_c);
    if (!core_c || core_c == core_b ||
        flat_uibash_term_create(core_c, &c1) != 0 || c1 != 1 ||
        flat_uibash_term_count(core_c) != 1) {
        rc = 10; goto done;
    }

 done:
    if (runtime_a && flat_runtime_destroy(runtime_a) != 0 && !rc) rc = 11;
    if (runtime_b && flat_runtime_destroy(runtime_b) != 0 && !rc) rc = 12;
    if (runtime_c && flat_runtime_destroy(runtime_c) != 0 && !rc) rc = 13;
    if (rc) {
        fprintf(stderr, "uibash runtime ownership test failed: %d\n", rc);
        return rc;
    }
    return 0;
}
