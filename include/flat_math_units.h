#ifndef FLAT_MATH_UNITS_H
#define FLAT_MATH_UNITS_H

#include <stddef.h>

/* Convert value v from unit `from` to `to` (case-insensitive symbols).
 * Strict mode (lossy=0): panic_msg math.unit.precision if round-trip does not restore v.
 * lossy=1: return best f64 approximation without precision panic.
 * Other panics: math.unit.unknown, math.unit.category, math.unit.args, math.unit.range
 * Returns 0 on success; panic_msg may be set on failure. */
int flat_math_conv_unit(double v, const char *from, const char *to, int lossy, double *out,
                        char *panic_msg, size_t panic_sz);

#endif