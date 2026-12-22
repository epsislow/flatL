#ifndef FB_V7_VALUES_H
#define FB_V7_VALUES_H

#include <stddef.h>
#include <stdint.h>

/* VALUE_ID is an immutable identity. UINT32_MAX is reserved as invalid. */
typedef uint32_t FlatFbV7ValueId;
#define FLAT_FB_V7_VALUE_ID_INVALID UINT32_MAX

typedef struct {
    char *name;
    FlatFbV7ValueId value_id;
} FlatFbV7NameBinding;

typedef struct {
    FlatFbV7ValueId next_value_id;
    FlatFbV7NameBinding *bindings;
    size_t binding_count;
    size_t binding_capacity;
} FlatFbV7Bindings;

/* Initialize an empty registry. The registry owns all copied binding names. */
void flat_fb_v7_bindings_init(FlatFbV7Bindings *bindings);
void flat_fb_v7_bindings_destroy(FlatFbV7Bindings *bindings);

/* Allocate a never-reused identity. IDs are local to this registry/program. */
int flat_fb_v7_value_id_new(FlatFbV7Bindings *bindings, FlatFbV7ValueId *out_id);
int flat_fb_v7_value_id_is_valid(const FlatFbV7Bindings *bindings, FlatFbV7ValueId value_id);

/* Bind/rebind a name to an existing identity. Aliases are permitted. */
int flat_fb_v7_bind_name(FlatFbV7Bindings *bindings, const char *name, FlatFbV7ValueId value_id);
int flat_fb_v7_lookup_name(const FlatFbV7Bindings *bindings, const char *name, FlatFbV7ValueId *out_id);
int flat_fb_v7_unbind_name(FlatFbV7Bindings *bindings, const char *name);

#endif
