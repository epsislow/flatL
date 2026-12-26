#include "flat_native_mods.h"

#include <assert.h>

int main(void) {
    assert(flat_native_mod_is_built("uibash") == 0);
    return 0;
}
