#include "flat_dblm_numeric_key.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    static const int64_t values[] = {
        INT64_MIN, INT64_MIN + 1, -INT64_C(1000000000000), -2, -1,
        0, 1, 2, INT64_C(1000000000000), INT64_MAX - 1, INT64_MAX
    };
    unsigned char previous[8], current[8];
    size_t i;
    for (i = 0; i < sizeof values / sizeof values[0]; ++i) {
        flat_dblm_numeric_key_encode(values[i], current);
        if (flat_dblm_numeric_key_decode(current) != values[i]) return 1;
        if (i && memcmp(previous, current, sizeof current) >= 0) return 2;
        memcpy(previous, current, sizeof previous);
    }
    puts("dblm-numeric-key-encoding-ok");
    return 0;
}
