#include "flat_csv.h"

#include <stdio.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "physical line test failed at line %d: %s\n", __LINE__, #expr); \
        return 1; \
    } \
} while (0)

int main(void) {
    FILE *fp = tmpfile();
    long bookmark;
    int lines = -1;
    size_t i;

    CHECK(fp != NULL);
    for (i = 0; i < 4095; i++) {
        CHECK(fputc('x', fp) == 'x');
    }
    CHECK(fputc('\r', fp) == '\r');
    CHECK(fputc('\n', fp) == '\n');
    CHECK(fputc('y', fp) == 'y');
    bookmark = ftell(fp);
    CHECK(bookmark >= 0);

    CHECK(flat_csv_count_physical_lines_file(fp, bookmark, FLAT_CSV_LE_CRLF,
                                             '"', &lines) == 0);
    CHECK(lines == 2);
    CHECK(ftell(fp) == bookmark);

    /* A failed bookmark restore must be reported, not returned as a count. */
    CHECK(flat_csv_count_physical_lines_file(fp, -1, FLAT_CSV_LE_CRLF,
                                             '"', &lines) == -1);

    fclose(fp);
    puts("csv-physical-lines-chunk-boundary-ok");
    return 0;
}
