#include "fb_v7_values.h"

#include <assert.h>
#include <string.h>

int main(void) {
    FlatFbV7Bindings bindings;
    FlatFbV7ValueId v0, v1, got;
    static const char utf8_name[] = "caf\xc3\xa9";

    flat_fb_v7_bindings_init(&bindings);
    assert(flat_fb_v7_value_id_new(&bindings, &v0) == 0 && v0 == 0);
    assert(flat_fb_v7_value_id_new(&bindings, &v1) == 0 && v1 == 1);
    assert(flat_fb_v7_value_id_is_valid(&bindings, v0));
    assert(flat_fb_v7_value_id_is_valid(&bindings, v1));
    assert(!flat_fb_v7_value_id_is_valid(&bindings, 2));

    /* Two names may alias one immutable value identity. */
    assert(flat_fb_v7_bind_name(&bindings, "x", v0) == 0);
    assert(flat_fb_v7_bind_name(&bindings, "alias", v0) == 0);
    assert(flat_fb_v7_lookup_name(&bindings, "x", &got) == 0 && got == v0);
    assert(flat_fb_v7_lookup_name(&bindings, "alias", &got) == 0 && got == v0);

    /* Rebinding x changes only its name mapping; v0 and alias remain intact. */
    assert(flat_fb_v7_bind_name(&bindings, "x", v1) == 0);
    assert(flat_fb_v7_lookup_name(&bindings, "x", &got) == 0 && got == v1);
    assert(flat_fb_v7_lookup_name(&bindings, "alias", &got) == 0 && got == v0);
    assert(flat_fb_v7_value_id_is_valid(&bindings, v0));

    /* Unbinding a name does not invalidate an aliased value or another name. */
    assert(flat_fb_v7_unbind_name(&bindings, "x") == 0);
    assert(flat_fb_v7_lookup_name(&bindings, "x", &got) == -1);
    assert(flat_fb_v7_lookup_name(&bindings, "alias", &got) == 0 && got == v0);
    assert(flat_fb_v7_unbind_name(&bindings, "missing") == -1);

    /* Name storage is owned, UTF-8 is accepted, invalid IDs/names are rejected. */
    assert(flat_fb_v7_bind_name(&bindings, utf8_name, v1) == 0);
    assert(flat_fb_v7_lookup_name(&bindings, utf8_name, &got) == 0 && got == v1);
    assert(flat_fb_v7_bind_name(&bindings, "", v0) == -1);
    assert(flat_fb_v7_bind_name(&bindings, "bad\xc0\xaf", v0) == -1);
    assert(flat_fb_v7_bind_name(&bindings, "bad-id", 99) == -1);

    /* IDs are monotonic and are not recycled after a name is removed. */
    assert(flat_fb_v7_value_id_new(&bindings, &got) == 0 && got == 2);
    assert(flat_fb_v7_value_id_is_valid(&bindings, v0));
    flat_fb_v7_bindings_destroy(&bindings);
    assert(bindings.bindings == NULL && bindings.binding_count == 0);
    return 0;
}
