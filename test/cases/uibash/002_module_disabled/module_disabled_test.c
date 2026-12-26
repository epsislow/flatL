#include "flat_native_mods.h"

#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(flat_native_mod_is_built("uibash") == 0);
    puts("uibash-module-disabled-ok");
    return 0;
}
