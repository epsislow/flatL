#include "flat_dbmar_backend.h"
#include <assert.h>
#include <string.h>

int main(void) {
    FlatDbmarBackend b;
    memset(&b, 0, sizeof b);
    assert(!flat_dbmar_backend_valid(&b));
    b.state = &b;
    assert(!flat_dbmar_backend_valid(&b));
    return 0;
}
