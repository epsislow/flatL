#include "flat_math_units.h"
#include "flat_number.h"
#include "flat_value.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    UNIT_CAT_DATA = 0,
    UNIT_CAT_LENGTH,
    UNIT_CAT_MASS,
    UNIT_CAT_TIME,
} UnitCategory;

typedef struct {
    const char *symbol;
    UnitCategory category;
    double to_base;
} UnitDef;

static const UnitDef k_units[] = {
    {"b", UNIT_CAT_DATA, 1.0},
    {"byte", UNIT_CAT_DATA, 1.0},
    {"bytes", UNIT_CAT_DATA, 1.0},
    {"kb", UNIT_CAT_DATA, 1e3},
    {"mb", UNIT_CAT_DATA, 1e6},
    {"gb", UNIT_CAT_DATA, 1e9},
    {"tb", UNIT_CAT_DATA, 1e12},
    {"kib", UNIT_CAT_DATA, 1024.0},
    {"mib", UNIT_CAT_DATA, 1048576.0},
    {"gib", UNIT_CAT_DATA, 1073741824.0},
    {"tib", UNIT_CAT_DATA, 1099511627776.0},
    {"mm", UNIT_CAT_LENGTH, 0.001},
    {"cm", UNIT_CAT_LENGTH, 0.01},
    {"dm", UNIT_CAT_LENGTH, 0.1},
    {"m", UNIT_CAT_LENGTH, 1.0},
    {"km", UNIT_CAT_LENGTH, 1000.0},
    {"in", UNIT_CAT_LENGTH, 0.0254},
    {"ft", UNIT_CAT_LENGTH, 0.3048},
    {"yd", UNIT_CAT_LENGTH, 0.9144},
    {"mi", UNIT_CAT_LENGTH, 1609.344},
    {"g", UNIT_CAT_MASS, 0.001},
    {"kg", UNIT_CAT_MASS, 1.0},
    {"t", UNIT_CAT_MASS, 1000.0},
    {"ms", UNIT_CAT_TIME, 0.001},
    {"s", UNIT_CAT_TIME, 1.0},
    {"sec", UNIT_CAT_TIME, 1.0},
    {"secs", UNIT_CAT_TIME, 1.0},
    {"min", UNIT_CAT_TIME, 60.0},
    {"h", UNIT_CAT_TIME, 3600.0},
    {"hr", UNIT_CAT_TIME, 3600.0},
    {"d", UNIT_CAT_TIME, 86400.0},
    {"day", UNIT_CAT_TIME, 86400.0},
};

static void unit_key_normalize(const char *in, char *out, size_t out_sz) {
    size_t i = 0;
    const unsigned char *p;

    if (!out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    if (!in) {
        return;
    }
    while (*in && isspace((unsigned char)*in)) {
        in++;
    }
    for (p = (const unsigned char *)in; *p && !isspace((unsigned char)*p); p++) {
        if (i + 1 >= out_sz) {
            out[0] = '\0';
            return;
        }
        out[i++] = (char)tolower(*p);
    }
    out[i] = '\0';
}

static int unit_lookup(const char *symbol, UnitCategory *cat_out, double *to_base_out) {
    char key[32];
    size_t i;

    unit_key_normalize(symbol, key, sizeof key);
    if (key[0] == '\0') {
        return -1;
    }
    for (i = 0; i < sizeof k_units / sizeof k_units[0]; i++) {
        if (strcmp(key, k_units[i].symbol) == 0) {
            if (cat_out) {
                *cat_out = k_units[i].category;
            }
            if (to_base_out) {
                *to_base_out = k_units[i].to_base;
            }
            return 0;
        }
    }
    return -1;
}

static int numbers_equal_f64(double a, double b) {
    FlatValue va;
    FlatValue vb;

    if (a != a || b != b || !isfinite(a) || !isfinite(b)) {
        return 0;
    }
    flat_value_set_number(&va, a);
    flat_value_set_number(&vb, b);
    return flat_number_equals(&va, &vb);
}

static int convert_core(double v, double from_base, double to_base, double *out) {
    double base;
    double result;

    if (!out || from_base <= 0.0 || to_base <= 0.0) {
        return -1;
    }
    if (v != v || !isfinite(v)) {
        return -1;
    }
    base = v * from_base;
    result = base / to_base;
    if (result != result || !isfinite(result)) {
        return -1;
    }
    *out = result;
    return 0;
}

int flat_math_conv_unit(double v, const char *from, const char *to, int lossy, double *out,
                        char *panic_msg, size_t panic_sz) {
    UnitCategory cat_from;
    UnitCategory cat_to;
    double fac_from;
    double fac_to;
    double converted;
    double roundtrip;

    if (!out || !from || !to) {
        if (panic_msg && panic_sz > 0) {
            snprintf(panic_msg, panic_sz, "math.conv_unit.args");
        }
        return -1;
    }
    if (unit_lookup(from, &cat_from, &fac_from) != 0) {
        if (panic_msg && panic_sz > 0) {
            snprintf(panic_msg, panic_sz, "math.unit.unknown");
        }
        return -1;
    }
    if (unit_lookup(to, &cat_to, &fac_to) != 0) {
        if (panic_msg && panic_sz > 0) {
            snprintf(panic_msg, panic_sz, "math.unit.unknown");
        }
        return -1;
    }
    if (cat_from != cat_to) {
        if (panic_msg && panic_sz > 0) {
            snprintf(panic_msg, panic_sz, "math.unit.category");
        }
        return -1;
    }
    if (convert_core(v, fac_from, fac_to, &converted) != 0) {
        if (panic_msg && panic_sz > 0) {
            snprintf(panic_msg, panic_sz, "math.conv_unit.range");
        }
        return -1;
    }
    if (!lossy) {
        if (convert_core(converted, fac_to, fac_from, &roundtrip) != 0) {
            if (panic_msg && panic_sz > 0) {
                snprintf(panic_msg, panic_sz, "math.conv_unit.range");
            }
            return -1;
        }
        if (!numbers_equal_f64(v, roundtrip)) {
            if (panic_msg && panic_sz > 0) {
                snprintf(panic_msg, panic_sz, "math.unit.precision");
            }
            return -1;
        }
    }
    *out = converted;
    return 0;
}