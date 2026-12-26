#include "flat_uibash_core.h"
#include "flat_native_mods.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

int main(void) {
    FlatUibashCore *core = flat_uibash_core_create();
    uint32_t a = 0, b = 0, c = 0;

    assert(core != NULL);
    assert(flat_native_mod_is_built("uibash") == 1);
    assert(flat_uibash_term_count(core) == 0);
    assert(flat_uibash_term_create(core, &a) == 0 && a == 1);
    assert(flat_uibash_term_create(core, &b) == 0 && b == 2);
    assert(flat_uibash_term_count(core) == 2);
    assert(flat_uibash_term_exists(core, a) == 1);
    assert(flat_uibash_term_exists(core, b) == 1);
    assert(flat_uibash_term_destroy(core, a) == 0);
    assert(flat_uibash_term_exists(core, a) == 0);
    assert(flat_uibash_term_destroy(core, a) == -1);
    assert(flat_uibash_term_create(core, &c) == 0 && c == 3);
    assert(flat_uibash_term_count(core) == 2);
    assert(flat_uibash_term_destroy(core, b) == 0);
    assert(flat_uibash_term_destroy(core, c) == 0);
    assert(flat_uibash_term_count(core) == 0);
    assert(flat_uibash_term_destroy(core, 0) == -1);
    flat_uibash_core_destroy(core);
    flat_uibash_core_destroy(NULL);
    puts("uibash-core-session-ok");
    return 0;
}
