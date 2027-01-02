#include "casefile.h"
#include "discover.h"
#include "flat_port.h"
#include "flat_str.h"
#include "flat_time.h"
#include "repo.h"
#include "run_tests_parallel.h"
#include "run_tests_shared.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#define RUN_TESTS_ISATTY(fd) _isatty(fd)
#define RUN_TESTS_FILENO(stream) _fileno(stream)
#else
#include <unistd.h>
#define RUN_TESTS_ISATTY(fd) isatty(fd)
#define RUN_TESTS_FILENO(stream) fileno(stream)
#endif

static int g_color_enabled = 1;

#define ANSI_GREEN (g_color_enabled ? "\x1b[32m" : "")
#define ANSI_CYAN (g_color_enabled ? "\x1b[36m" : "")
#define ANSI_RED (g_color_enabled ? "\x1b[31m" : "")
#define ANSI_YELLOW (g_color_enabled ? "\x1b[33m" : "")
#define ANSI_RESET (g_color_enabled ? "\x1b[0m" : "")

#define DEFAULT_PROGRESS_WIDTH 40

typedef struct {
    int run;
    int chars_on_line;
    int total;
    int width;
    const char *dot_color;
    int suite_has_success;
} Progress;

typedef RunTestsFilterList FilterList;
typedef RunTestsCategFilter CategFilter;

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int id;
    char desc[FLAT_CASE_MAX_DESC];
} FailEntry;

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int id;
    char desc[FLAT_CASE_MAX_DESC];
    char reason[512];
} SkipEntry;

static int catalog_case_ok(const FilterList *include, const FilterList *exclude,
                           const CategFilter *categ, const char *categ_tag, const FlatCase *c) {
    if (categ_tag != NULL) {
        const char *tag = c->categ[0] ? c->categ : FLAT_CASE_CATEG_DEFAULT;

        if (strcmp(tag, categ_tag) != 0) {
            return 0;
        }
        if (!run_tests_include_match(include, c)) {
            return 0;
        }
        if (run_tests_exclude_match(exclude, c)) {
            return 0;
        }
        return 1;
    }
    return run_tests_case_selected(include, exclude, categ, c);
}

static void print_help(const char *prog) {
    printf("flatL test runner\n\n");
    printf("Usage:\n");
    printf("  %s [filters...] [options]\n\n", prog);
    printf("Filters:\n");
    printf("  suite            e.g. flatl  json  (all cases in that suite)\n");
    printf("  suite[id-spec]   e.g. smoke[1]  smoke[1-3,5]  (omit = all cases)\n");
    printf("  -x / --exclude   after -x: suite filters to omit (same syntax; include\n");
    printf("                   filters must appear before -x). Also -x=SPEC / --exclude=SPEC\n");
    printf("                   (whitespace-separated in value). Example:\n");
    printf("                   %s -x io dbmar_mysql   (default categ, minus those suites)\n\n", prog);
    printf("Options:\n");
    printf("  -h, --help                 show help\n");
    printf("  -v, --verbose              print failure details\n");
    printf("  -k, --show-skips           after summary, list skipped cases (Skips list:)\n");
    printf("  -e, --each                 per suite: #id (k/N) desc + . / F (N = selected in suite)\n");
    printf("  -s, --suites               serial: suite line on each suite start (compact progress);\n");
    printf("                             with -p: also print (done) => (start) on worker handoff\n");
    printf("                             (not used with -e or --list*)\n");
    printf("  -t, --time                 per-case timings (use with -e; injects --time in toolchain)\n");
    printf("  -w, --progress-width N     max . / F characters per line (default: %d)\n",
           DEFAULT_PROGRESS_WIDTH);
    printf("  -b                         bypass test FlatL bytecode cache for selected cases\n");
    printf("  -c                         bypass native C object/launcher cache for selected cases\n");
    printf("  -o, --outlive              stream output live for cases with outlive=true in case.toml\n");
    printf("  -pN, -p N, --parallel-suites=N   run suites in parallel (%d–%d worker processes;\n",
           RUN_TESTS_PARALLEL_MIN, RUN_TESTS_PARALLEL_MAX);
    printf("                             need >=2 suites; omit -p for serial; not with -o;\n");
    printf("                             without -s: dot progress not broken on handoff;\n");
    printf("                             (end/left) after next (run/total) wrap\n");
    printf("  -f, --pfill                with -pN: suite-first parallel, then steal unstarted\n");
    printf("                             cases when a worker has no more suites (-p alone = suites\n");
    printf("                             only); not with -e or -o\n");
    printf("  -yN, --pstyleN             parallel output style for -p (default 0; one per run):\n");
    printf("                             0 = normal; 1 = log each stolen case under --pfill;\n");
    printf("                             2 = per-worker summary before Passed;\n");
    printf("                             3 = cumulative stats every 20s + final as 2;\n");
    printf("                             4 = delta cases/steal every 20s + cumulative final;\n");
    printf("                             5–9 rejected; only one -yN per command\n");
    printf("  --flatl                    pipeline: [flatl] in case.toml, else compile+run fallback\n");
    printf("  --categ=TAG[,TAG...]       run cases with categ TAG (default run: categ=default)\n");
    printf("  --categ=all                all categories (same as make test-all)\n");
    printf("  --list                     list suite names and case counts (no tests run)\n");
    printf("  --listcat                  list category tags and case counts (no tests run)\n");
    printf("  --list --listcat           categories, then indented suite lines per category\n");
    printf("  --listcases                under each suite, list #id and desc (needs --list)\n");
    printf("\nCases with mods= in case.toml are skipped when a required module or\n");
    printf("  gpu:<flag> is unavailable. mods_absent= skips when a module/flag is present.\n");
    printf("  GPU flags come from `bin/flvm --gpuflags`.\n");
    printf("  Examples: mods = \"gpu:f64\" or mods_absent = \"gpu:f64\"\n");
    printf("\nSession footer Total tests time: is always printed on stdout after the summary.\n");
}

#define BUILT_MODS_MAX 64
#define BUILT_MOD_LEN 32

typedef struct {
    char ids[BUILT_MODS_MAX][BUILT_MOD_LEN];
    int count;
    int loaded;
} BuiltMods;

static int built_mods_has(const BuiltMods *bm, const char *mod) {
    int i;
    if (!bm || !mod) {
        return 0;
    }
    for (i = 0; i < bm->count; i++) {
        if (strcmp(bm->ids[i], mod) == 0) {
            return 1;
        }
    }
    return 0;
}

static int case_missing_mod(const FlatCase *c, const BuiltMods *bm, char *missing, size_t missing_sz) {
    int i;
    if (!c || c->mods_count <= 0) {
        return 0;
    }
    if (!bm || !bm->loaded) {
        return 0;
    }
    for (i = 0; i < c->mods_count; i++) {
        if (!built_mods_has(bm, c->mods[i])) {
            if (missing && missing_sz > 0) {
                snprintf(missing, missing_sz, "%s", c->mods[i]);
            }
            return 1;
        }
    }
    return 0;
}

static int case_unwanted_mod(const FlatCase *c, const BuiltMods *bm, char *present, size_t present_sz) {
    int i;
    if (!c || c->mods_absent_count <= 0) {
        return 0;
    }
    if (!bm || !bm->loaded) {
        return 0;
    }
    for (i = 0; i < c->mods_absent_count; i++) {
        if (built_mods_has(bm, c->mods_absent[i])) {
            if (present && present_sz > 0) {
                snprintf(present, present_sz, "%s", c->mods_absent[i]);
            }
            return 1;
        }
    }
    return 0;
}

static int load_built_mods(const char *repo, BuiltMods *out) {
    char cmd[FLAT_CASE_MAX_PATH * 2];
    char buf[4096];
    int exit_code = 1;
    char *line;

    if (!repo || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    snprintf(cmd, sizeof cmd, "%s/bin/flvm --mods", repo);
    flat_port_prepare_shell_cmd(cmd, sizeof cmd);
    if (flat_port_shell_capture(cmd, &exit_code, buf, (int)sizeof buf, 0) != 0 || exit_code != 0) {
        snprintf(cmd, sizeof cmd, "%s/bin/flc --mods", repo);
        flat_port_prepare_shell_cmd(cmd, sizeof cmd);
        if (flat_port_shell_capture(cmd, &exit_code, buf, (int)sizeof buf, 0) != 0 || exit_code != 0) {
            snprintf(cmd, sizeof cmd, "%s/bin/flatl --mods", repo);
            flat_port_prepare_shell_cmd(cmd, sizeof cmd);
            if (flat_port_shell_capture(cmd, &exit_code, buf, (int)sizeof buf, 0) != 0 ||
                exit_code != 0) {
                return -1;
            }
        }
    }
    line = buf;
    while (*line) {
        char *p;
        char *eol;
        size_t n;
        eol = line;
        while (*eol && *eol != '\n' && *eol != '\r') {
            eol++;
        }
        p = line;
        line = (*eol) ? eol + 1 : eol;
        while (*line == '\n' || *line == '\r') {
            line++;
        }
        while (p < eol && isspace((unsigned char)*p)) {
            p++;
        }
        while (eol > p && isspace((unsigned char)eol[-1])) {
            eol--;
        }
        if (p >= eol || *p == '#') {
            continue;
        }
        n = (size_t)(eol - p);
        if (n == 0 || out->count >= BUILT_MODS_MAX) {
            continue;
        }
        if (n >= BUILT_MOD_LEN) {
            n = BUILT_MOD_LEN - 1;
        }
        memcpy(out->ids[out->count], p, n);
        out->ids[out->count][n] = '\0';
        out->count++;
    }
    out->loaded = 1;
    return 0;
}

static void load_built_gpu_flags(const char *repo, BuiltMods *out) {
    char cmd[FLAT_CASE_MAX_PATH * 2];
    char buf[4096];
    int exit_code = 1;
    char *line;

    if (!repo || !out || !out->loaded || out->count >= BUILT_MODS_MAX) return;
    snprintf(cmd, sizeof cmd, "%s/bin/flvm --gpuflags", repo);
    flat_port_prepare_shell_cmd(cmd, sizeof cmd);
    if (flat_port_shell_capture(cmd, &exit_code, buf, (int)sizeof buf, 0) != 0 || exit_code != 0)
        return;
    line = buf;
    while (*line && out->count < BUILT_MODS_MAX) {
        char *end = line;
        char *next;
        size_t n;
        while (*end && *end != '\n' && *end != '\r') end++;
        next = *end ? end + 1 : end;
        while (line < end && isspace((unsigned char)*line)) line++;
        while (end > line && isspace((unsigned char)end[-1])) end--;
        n = (size_t)(end - line);
        if (n > 0 && n + 4 < BUILT_MOD_LEN && *line != '#') {
            memcpy(out->ids[out->count], "gpu:", 4);
            memcpy(out->ids[out->count] + 4, line, n);
            out->ids[out->count][n + 4] = '\0';
            out->count++;
        }
        line = next;
        while (*line == '\n' || *line == '\r') line++;
    }
}

static int progress_ansi_suppressed(void) {
    const char *no_color = getenv("NO_COLOR");
    const char *term = getenv("TERM");

    return no_color != NULL || (term != NULL && strcmp(term, "dumb") == 0);
}

static int progress_detect_color(void) {
    if (progress_ansi_suppressed()) {
        return 0;
    }
    return RUN_TESTS_ISATTY(RUN_TESTS_FILENO(stdout)) != 0;
}

/* Suite headings with -s / -e: yellow even when stdout is not a TTY (respect NO_COLOR). */
static int progress_suite_heading_color(void) {
    return !progress_ansi_suppressed();
}

static void progress_flush(void) {
    fflush(stdout);
}

static void progress_finish_line(Progress *p) {
    if (p->chars_on_line > 0) {
        printf(" (%d/%d)\n", p->run, p->total);
        p->chars_on_line = 0;
        progress_flush();
    }
}

static void progress_emit_suite_name(Progress *p, const char *suite) {
    progress_finish_line(p);
    if (progress_suite_heading_color()) {
        printf("\x1b[33m%s\x1b[0m\n", suite);
    } else {
        printf("%s\n", suite);
    }
    progress_flush();
}

static void progress_init(Progress *p, int total, int width) {
    p->run = 0;
    p->chars_on_line = 0;
    p->total = total;
    p->width = width > 0 ? width : DEFAULT_PROGRESS_WIDTH;
    p->dot_color = ANSI_GREEN;
    p->suite_has_success = 0;
}

static void progress_on_fail(Progress *p, const FlatCase *c, int verbose, const char *err) {
    if (verbose) {
        printf("\n  FAIL %s#%d — %s\n    %s\n", c->suite, c->id, c->desc, err);
    } else {
        printf("\n  FAIL %s#%d — %s\n", c->suite, c->id, c->desc);
    }
    p->chars_on_line = 0;
    progress_flush();
}

static void progress_on_result(Progress *p, int ok, const FlatCase *c, int verbose, int each,
                                 int show_time, int use_flatl, const FlatCaseTiming *timing,
                                 const char *err) {
    char suffix[512];

    p->run++;
    if (each) {
        printf("  #%d (%d/%d) %s\n  ", c->id, p->run, p->total, c->desc);
    }
    if (ok) {
        const char *marker = p->suite_has_success ? "." : ";";
        printf("%s%s%s", p->dot_color ? p->dot_color : "", marker, ANSI_RESET);
        p->suite_has_success = 1;
    } else {
        printf("%sF%s", ANSI_RED, ANSI_RESET);
    }
    if (show_time && timing && timing->valid) {
        flat_case_format_time_suffix(c, use_flatl, timing, suffix, sizeof suffix);
        flat_time_print_runner_suffix(suffix);
    }
    if (each || show_time) {
        printf("\n");
        p->chars_on_line = 0;
    } else if (ok) {
        p->chars_on_line++;
        if (p->chars_on_line >= p->width) {
            progress_finish_line(p);
        }
    } else {
        progress_on_fail(p, c, verbose, err);
        return;
    }
    progress_flush();
    if (!ok && !each && !show_time) {
        progress_on_fail(p, c, verbose, err);
    } else if (!ok && (each || show_time)) {
        if (verbose) {
            printf("    %s\n", err);
        }
    }
}

static int fail_list_push(FailEntry **items, int *count, int *cap, const FlatCase *c) {
    FailEntry *p;

    if (*count >= *cap) {
        int n = *cap ? *cap * 2 : 8;
        p = realloc(*items, (size_t)n * sizeof(FailEntry));
        if (!p) {
            return -1;
        }
        *items = p;
        *cap = n;
    }
    snprintf((*items)[*count].suite, sizeof (*items)[*count].suite, "%s", c->suite);
    (*items)[*count].id = c->id;
    snprintf((*items)[*count].desc, sizeof (*items)[*count].desc, "%s", c->desc);
    (*count)++;
    return 0;
}

static void fail_list_print(const FailEntry *items, int count) {
    int i;

    if (count <= 0) {
        return;
    }
    printf("Fails list:\n");
    for (i = 0; i < count; i++) {
        printf("%s#%d — %s\n", items[i].suite, items[i].id, items[i].desc);
    }
}

static void fail_list_free(FailEntry *items) {
    free(items);
}

static int skip_list_push(SkipEntry **items, int *count, int *cap, const FlatCase *c,
                          const char *reason) {
    SkipEntry *p;

    if (*count >= *cap) {
        int n = *cap ? *cap * 2 : 8;
        p = realloc(*items, (size_t)n * sizeof(SkipEntry));
        if (!p) {
            return -1;
        }
        *items = p;
        *cap = n;
    }
    if (c) {
        snprintf((*items)[*count].suite, sizeof (*items)[*count].suite, "%s", c->suite);
        (*items)[*count].id = c->id;
        snprintf((*items)[*count].desc, sizeof (*items)[*count].desc, "%s", c->desc);
    } else {
        (*items)[*count].suite[0] = '\0';
        (*items)[*count].id = 0;
        (*items)[*count].desc[0] = '\0';
    }
    snprintf((*items)[*count].reason, sizeof (*items)[*count].reason, "%s", reason ? reason : "");
    (*count)++;
    return 0;
}

static int cmp_skip_entry(const void *a, const void *b) {
    const SkipEntry *ca = a;
    const SkipEntry *cb = b;
    int s = strcmp(ca->suite, cb->suite);
    if (s != 0) {
        return s;
    }
    if (ca->id < cb->id) {
        return -1;
    }
    if (ca->id > cb->id) {
        return 1;
    }
    return 0;
}

static void skip_list_print(SkipEntry *items, int count) {
    int i;

    if (count <= 0) {
        return;
    }
    qsort(items, (size_t)count, sizeof items[0], cmp_skip_entry);
    printf("Skips list:\n");
    for (i = 0; i < count; i++) {
        if (items[i].desc[0]) {
            if (items[i].reason[0]) {
                printf("%s#%d — %s (%s)\n", items[i].suite, items[i].id, items[i].desc,
                       items[i].reason);
            } else {
                printf("%s#%d — %s\n", items[i].suite, items[i].id, items[i].desc);
            }
        } else if (items[i].reason[0]) {
            printf("%s#%d — %s\n", items[i].suite, items[i].id, items[i].reason);
        } else {
            printf("%s#%d\n", items[i].suite, items[i].id);
        }
    }
}

static void skip_list_free(SkipEntry *items) {
    free(items);
}

static void print_catalog_footer(int case_total, int group_count, const char *group_label,
                               int ncases, const CategFilter *categ) {
    if (case_total == 0) {
        printf("(no cases match filters)\n");
        return;
    }
    printf("\nTotal: %d cases in %d %s", case_total, group_count, group_label);
    if (ncases != case_total) {
        printf("  (%d discovered)", ncases);
    }
    if (categ != NULL && !categ->all && categ->count > 0) {
        int ci;
        printf("; categ");
        for (ci = 0; ci < categ->count; ci++) {
            printf(ci ? ",%s" : "=%s", categ->tags[ci]);
        }
    } else if (categ != NULL && categ->all) {
        printf("; categ=all");
    }
    printf("\n");
}

static void catalog_emit_suite_indented(const char *indent, const char *suite, int count, int min_id,
                                        int max_id, int *suite_count, int *case_total) {
    if (count <= 0) {
        return;
    }
    if (suite_count) {
        (*suite_count)++;
    }
    if (case_total) {
        *case_total += count;
    }
    if (count == 1) {
        printf("%s%-24s  %d case   (id %d)\n", indent ? indent : "", suite, count, min_id);
    } else if (min_id == max_id) {
        printf("%s%-24s  %d cases  (id %d)\n", indent ? indent : "", suite, count, min_id);
    } else {
        printf("%s%-24s  %d cases  (ids %d–%d)\n", indent ? indent : "", suite, count, min_id,
               max_id);
    }
}

static void print_cases_for_suite(const FlatCase *cases, int ncases, const FilterList *include,
                                  const FilterList *exclude, const CategFilter *categ,
                                  const char *suite, const char *categ_tag, const char *indent) {
    int i;

    if (!suite || !suite[0]) {
        return;
    }
    for (i = 0; i < ncases; i++) {
        const FlatCase *c = &cases[i];
        const char *desc;

        if (!catalog_case_ok(include, exclude, categ, categ_tag, c)) {
            continue;
        }
        if (strcmp(c->suite, suite) != 0) {
            continue;
        }
        desc = c->desc[0] ? c->desc : "(no description)";
        printf("%s#%-4d %s\n", indent ? indent : "", c->id, desc);
    }
}

static void catalog_emit_suite_block(const char *suite_indent, const char *suite, int count,
                                     int min_id, int max_id, int *suite_count, int *case_total,
                                     const FlatCase *cases, int ncases, const FilterList *include,
                                     const FilterList *exclude, const CategFilter *categ,
                                     const char *categ_tag, int list_cases) {
    char case_indent[16];

    catalog_emit_suite_indented(suite_indent, suite, count, min_id, max_id, suite_count,
                                case_total);
    if (!list_cases || count <= 0 || !suite[0]) {
        return;
    }
    snprintf(case_indent, sizeof case_indent, "%s  ", suite_indent ? suite_indent : "");
    print_cases_for_suite(cases, ncases, include, exclude, categ, suite, categ_tag, case_indent);
}

static void print_suite_catalog(const FlatCase *cases, int ncases, const FilterList *include,
                                const FilterList *exclude, const CategFilter *categ,
                                int list_cases) {
    int i;
    int suite_count = 0;
    int case_total = 0;
    char cur_suite[FLAT_CASE_SUITE_LEN];
    int count = 0;
    int min_id = 0;
    int max_id = 0;

    cur_suite[0] = '\0';

    if (ncases <= 0) {
        printf("(no cases)\n");
        return;
    }
    for (i = 0; i < ncases; i++) {
        const FlatCase *c = &cases[i];
        if (!catalog_case_ok(include, exclude, categ, NULL, c)) {
            continue;
        }
        if (strcmp(cur_suite, c->suite) != 0) {
            catalog_emit_suite_block("", cur_suite, count, min_id, max_id, &suite_count,
                                     &case_total, cases, ncases, include, exclude, categ, NULL,
                                     list_cases);
            snprintf(cur_suite, sizeof cur_suite, "%s", c->suite);
            count = 1;
            min_id = c->id;
            max_id = c->id;
            continue;
        }
        if (c->id < min_id) {
            min_id = c->id;
        }
        if (c->id > max_id) {
            max_id = c->id;
        }
        count++;
    }
    catalog_emit_suite_block("", cur_suite, count, min_id, max_id, &suite_count, &case_total, cases,
                             ncases, include, exclude, categ, NULL, list_cases);

    print_catalog_footer(case_total, suite_count, "suite(s)", ncases, categ);
}

typedef struct {
    char tag[FLAT_CASE_CATEG_LEN];
    int count;
} CategBucket;

static int cmp_categ_bucket(const void *a, const void *b) {
    const CategBucket *ca = a;
    const CategBucket *cb = b;
    return strcmp(ca->tag, cb->tag);
}

static int categ_bucket_find(CategBucket *buckets, int nb, const char *tag) {
    int i;
    for (i = 0; i < nb; i++) {
        if (strcmp(buckets[i].tag, tag) == 0) {
            return i;
        }
    }
    return -1;
}

static int categ_catalog_collect(const FlatCase *cases, int ncases, const FilterList *include,
                                 const FilterList *exclude, const CategFilter *categ,
                                 CategBucket *buckets, int bucket_max, int *out_nb,
                                 int *out_case_total) {
    int nb = 0;
    int case_total = 0;
    int i;
    int apply_categ_filter = (categ != NULL && categ->explicit_spec);

    *out_nb = 0;
    *out_case_total = 0;
    for (i = 0; i < ncases; i++) {
        const FlatCase *c = &cases[i];
        const char *tag;
        int bi;

        if (!run_tests_include_match(include, c)) {
            continue;
        }
        if (run_tests_exclude_match(exclude, c)) {
            continue;
        }
        if (apply_categ_filter && !run_tests_categ_match(categ, c)) {
            continue;
        }
        tag = c->categ[0] ? c->categ : FLAT_CASE_CATEG_DEFAULT;
        bi = categ_bucket_find(buckets, nb, tag);
        if (bi < 0) {
            if (nb >= bucket_max) {
                return -1;
            }
            bi = nb++;
            snprintf(buckets[bi].tag, sizeof buckets[bi].tag, "%s", tag);
            buckets[bi].count = 0;
        }
        buckets[bi].count++;
        case_total++;
    }
    *out_nb = nb;
    *out_case_total = case_total;
    return 0;
}

static void print_suites_for_categ_tag(const FlatCase *cases, int ncases, const FilterList *include,
                                       const FilterList *exclude, const CategFilter *categ,
                                       const char *categ_tag, const char *indent, int list_cases) {
    int i;
    char cur_suite[FLAT_CASE_SUITE_LEN];
    int count = 0;
    int min_id = 0;
    int max_id = 0;

    cur_suite[0] = '\0';
    for (i = 0; i < ncases; i++) {
        const FlatCase *c = &cases[i];

        if (!catalog_case_ok(include, exclude, categ, categ_tag, c)) {
            continue;
        }
        if (strcmp(cur_suite, c->suite) != 0) {
            catalog_emit_suite_block(indent, cur_suite, count, min_id, max_id, NULL, NULL, cases,
                                     ncases, include, exclude, categ, categ_tag, list_cases);
            snprintf(cur_suite, sizeof cur_suite, "%s", c->suite);
            count = 1;
            min_id = c->id;
            max_id = c->id;
            continue;
        }
        if (c->id < min_id) {
            min_id = c->id;
        }
        if (c->id > max_id) {
            max_id = c->id;
        }
        count++;
    }
    catalog_emit_suite_block(indent, cur_suite, count, min_id, max_id, NULL, NULL, cases, ncases,
                             include, exclude, categ, categ_tag, list_cases);
}

static void print_categ_catalog(const FlatCase *cases, int ncases, const FilterList *include,
                                const FilterList *exclude, const CategFilter *categ, int nest_suites,
                                int list_cases) {
    CategBucket buckets[64];
    int nb = 0;
    int case_total = 0;
    int i;

    memset(buckets, 0, sizeof buckets);
    if (categ_catalog_collect(cases, ncases, include, exclude, categ, buckets,
                              (int)(sizeof buckets / sizeof buckets[0]), &nb,
                              &case_total) != 0) {
        fprintf(stderr, "run_tests: too many distinct categories (max %d)\n",
                (int)(sizeof buckets / sizeof buckets[0]));
        print_catalog_footer(0, 0, "categories", ncases, categ);
        return;
    }

    if (case_total == 0) {
        print_catalog_footer(0, 0, "categories", ncases, categ);
        return;
    }

    qsort(buckets, (size_t)nb, sizeof buckets[0], cmp_categ_bucket);
    for (i = 0; i < nb; i++) {
        if (buckets[i].count == 1) {
            printf("%-24s  %d case\n", buckets[i].tag, buckets[i].count);
        } else {
            printf("%-24s  %d cases\n", buckets[i].tag, buckets[i].count);
        }
        if (nest_suites) {
            print_suites_for_categ_tag(cases, ncases, include, exclude, categ, buckets[i].tag, "  ",
                                       list_cases);
            if (i + 1 < nb) {
                printf("\n");
            }
        }
    }
    print_catalog_footer(case_total, nb, "categories", ncases, categ);
}

int main(int argc, char **argv) {
    char repo[512];
    FlatCase *cases = NULL;
    int ncases = 0;
    FilterList filters = {0};
    FilterList excludes = {0};
    CategFilter categ = {0};
    int verbose = 0;
    int each = 0;
    int show_suites = 0;
    int show_skips = 0;
    int show_time = 0;
    int help = 0;
    int progress_width = DEFAULT_PROGRESS_WIDTH;
    int use_flatl = 0;
    int list_only = 0;
    int listcat_only = 0;
    int list_cases = 0;
    int no_fb_cache = 0;
    int no_cc_cache = 0;
    int live_output = 0;
    int parallel_jobs = 0;
    int parallel_fill = 0;
    int parallel_pstyle = 0;
    int worker_mode = 0;
    int worker_fill_mode = 0;
    int worker_slot = 0;
    int worker_wtotal = 0;
    int worker_assign_fd = -1;
    int worker_evt_fd = -1;
    Progress progress;
    int run_total = 0;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    int i;
    double session_t0;
    FlatCaseRunOptions run_opts = {0};
    char captured_output[4096];
    FailEntry *fail_list = NULL;
    int fail_list_count = 0;
    int fail_list_cap = 0;
    SkipEntry *skip_list = NULL;
    int skip_list_count = 0;
    int skip_list_cap = 0;
    BuiltMods built_mods = {0};

    run_tests_categ_filter_init_default(&categ);

    if (run_tests_parse_args(argc, argv, &filters, &excludes, &categ, &verbose, &each, &show_suites,
                             &help, &progress_width, &use_flatl, &show_time, &list_only,
                             &listcat_only, &list_cases, &no_fb_cache, &no_cc_cache, &live_output,
                             &parallel_jobs, &parallel_fill, &parallel_pstyle, &show_skips,
                             &worker_mode, &worker_fill_mode, &worker_slot, &worker_wtotal,
                             &worker_assign_fd, &worker_evt_fd) != 0) {
        return 2;
    }
    if (parallel_fill && parallel_jobs <= 0) {
        fprintf(stderr, "run_tests: --pfill / -f requires -p2..-%d\n", RUN_TESTS_PARALLEL_MAX);
        return 2;
    }
    if (parallel_fill && each) {
        fprintf(stderr, "run_tests: --pfill cannot be used with -e/--each\n");
        return 2;
    }
    if (parallel_jobs > 0 && live_output) {
        fprintf(stderr, "run_tests: -p and -o/--outlive cannot be used together\n");
        return 2;
    }
    if (parallel_jobs == 1) {
        fprintf(stderr, "run_tests: -p1 is invalid; use -p2..-%d or run without -p\n",
                RUN_TESTS_PARALLEL_MAX);
        return 2;
    }
    if (parallel_jobs > RUN_TESTS_PARALLEL_MAX) {
        fprintf(stderr, "run_tests: maximum parallel jobs is -p%d\n", RUN_TESTS_PARALLEL_MAX);
        return 2;
    }
    if (list_cases && !list_only && !listcat_only) {
        list_only = 1;
    }
    g_color_enabled = progress_detect_color();
    if (live_output) {
        flat_port_stdio_setup();
        (void)setvbuf(stdout, NULL, _IOLBF, 0);
        (void)setvbuf(stderr, NULL, _IOLBF, 0);
    }
    if (help) {
        print_help(argv[0]);
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return 0;
    }

    if (flat_find_repo_root(repo, sizeof repo) != 0) {
        fprintf(stderr, "run_tests: could not find repo root (Makefile + include/flat.h)\n");
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return 1;
    }

    if (flat_discover_cases(repo, &cases, &ncases) != 0 || ncases == 0) {
        fprintf(stderr, "run_tests: no cases under test/cases/\n");
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return 1;
    }

    if (listcat_only) {
        print_categ_catalog(cases, ncases, &filters, &excludes, &categ, list_only || list_cases,
                            list_cases);
        flat_discover_free(cases);
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return 0;
    }
    if (list_only) {
        print_suite_catalog(cases, ncases, &filters, &excludes, &categ, list_cases);
        flat_discover_free(cases);
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return 0;
    }

    if (worker_mode) {
        int wrc;

        if (worker_fill_mode) {
            wrc = run_tests_fill_worker_main(repo, cases, ncases, &filters, &excludes, &categ,
                                           worker_slot, worker_wtotal, worker_assign_fd,
                                           worker_evt_fd, use_flatl, show_time, no_fb_cache,
                                           no_cc_cache);
        } else {
            wrc = run_tests_worker_main(repo, cases, ncases, &filters, &excludes, &categ,
                                        worker_slot, worker_wtotal, worker_assign_fd, worker_evt_fd,
                                        verbose, each, use_flatl, show_time, no_fb_cache,
                                        no_cc_cache);
        }
        flat_discover_free(cases);
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return wrc;
    }

    if (parallel_jobs > 0) {
        int prc;
        if (!run_tests_parallel_available()) {
            fprintf(stderr, "run_tests: -p is not supported on this platform\n");
            flat_discover_free(cases);
            run_tests_filters_free(&filters);
            run_tests_filters_free(&excludes);
            return 2;
        }
        if (parallel_fill) {
            printf("Running parallel fill (-p%d", parallel_jobs);
        } else {
            printf("Running parallel (-p%d", parallel_jobs);
        }
        if (use_flatl) {
            printf(", flatl driver");
        }
        printf("):\n");
        fflush(stdout);
        if (parallel_fill) {
            prc = run_tests_parallel_fill_run(repo, cases, ncases, &filters, &excludes, &categ,
                                              parallel_jobs, verbose, show_suites, parallel_pstyle,
                                              progress_width, use_flatl, show_time, no_fb_cache,
                                              no_cc_cache, show_skips, g_color_enabled);
        } else {
            prc = run_tests_parallel_run(repo, cases, ncases, &filters, &excludes, &categ,
                                       parallel_jobs, verbose, each, show_suites, parallel_pstyle,
                                       progress_width, use_flatl, show_time, no_fb_cache, no_cc_cache,
                                       show_skips, g_color_enabled);
        }
        flat_discover_free(cases);
        run_tests_filters_free(&filters);
        run_tests_filters_free(&excludes);
        return prc;
    }

    run_total = run_tests_count_filtered(cases, ncases, &filters, &excludes, &categ, NULL);
    progress_init(&progress, run_total, progress_width);
    session_t0 = flat_time_monotonic_ms();
    run_opts.measure = 1;
    run_opts.inject_tool_time = each && show_time;
    run_opts.no_fb_cache = no_fb_cache;
    run_opts.no_cc_cache = no_cc_cache;
    run_opts.captured_output = captured_output;
    run_opts.captured_output_size = sizeof captured_output;

    if (load_built_mods(repo, &built_mods) != 0) {
        fprintf(stderr,
                "run_tests: warning: could not read flvm/flc/flatl --mods; mods= skips disabled\n");
        built_mods.loaded = 0;
    } else {
        load_built_gpu_flags(repo, &built_mods);
    }

    printf("Running (%d selected", run_total);
    if (run_total != ncases) {
        printf(", %d discovered", ncases);
    }
    if (!categ.all && categ.count > 0) {
        int ci;
        printf("; categ");
        for (ci = 0; ci < categ.count; ci++) {
            printf(ci ? ",%s" : "=%s", categ.tags[ci]);
        }
    } else if (categ.all) {
        printf("; categ=all");
    }
    printf(")");
    if (use_flatl) {
        printf("  %s[driver: flatl]%s", ANSI_YELLOW, ANSI_RESET);
    }
    printf(":\n");
    if (each) {
        printf("\n");
    }

    {
        const char *cur_suite = "";
        int suite_color_index = 0;
        for (i = 0; i < ncases; i++) {
            FlatCase *c = &cases[i];
            char err[512];
            FlatCaseTiming timing = {0};
            int ok;

            if (!run_tests_case_selected(&filters, &excludes, &categ, c)) {
                continue;
            }
            if (strcmp(cur_suite, c->suite) != 0) {
                if (each && cur_suite[0] != '\0') {
                    progress_finish_line(&progress);
                    printf("\n");
                }
                cur_suite = c->suite;
                progress.suite_has_success = 0;
                if (each) {
                    progress_init(&progress,
                                  run_tests_count_filtered(cases, ncases, &filters, &excludes,
                                                           &categ, cur_suite),
                                  progress_width);
                }
                progress.dot_color = (suite_color_index++ % 2 == 0) ? ANSI_GREEN : ANSI_CYAN;
                if (each) {
                    if (progress_suite_heading_color()) {
                        printf("\x1b[33m%s:\x1b[0m\n", c->suite);
                    } else {
                        printf("%s:\n", c->suite);
                    }
                } else if (show_suites) {
                    progress_emit_suite_name(&progress, c->suite);
                }
            }

            {
                char missing[BUILT_MOD_LEN];
                if (case_missing_mod(c, &built_mods, missing, sizeof missing)) {
                    if (show_skips) {
                        char reason[512];
                        snprintf(reason, sizeof reason, "missing requirement %s", missing);
                        (void)skip_list_push(&skip_list, &skip_list_count, &skip_list_cap, c,
                                             reason);
                    }
                    skipped++;
                    progress.run++;
                    if (each) {
                        printf("  #%d (%d/%d) %s\n  %ss%s  skip (missing requirement %s)\n", c->id,
                               progress.run, progress.total, c->desc, ANSI_YELLOW, ANSI_RESET,
                               missing);
                    } else {
                        printf("%ss%s", ANSI_YELLOW, ANSI_RESET);
                        progress.chars_on_line++;
                        if (progress.chars_on_line >= progress.width) {
                            progress_finish_line(&progress);
                        }
                    }
                    fflush(stdout);
                    continue;
                }
                if (case_unwanted_mod(c, &built_mods, missing, sizeof missing)) {
                    if (show_skips) {
                        char reason[512];
                        snprintf(reason, sizeof reason, "unwanted capability %s", missing);
                        (void)skip_list_push(&skip_list, &skip_list_count, &skip_list_cap, c,
                                             reason);
                    }
                    skipped++;
                    progress.run++;
                    if (each) {
                        printf("  #%d (%d/%d) %s\n  %ss%s  skip (unwanted capability %s)\n", c->id,
                               progress.run, progress.total, c->desc, ANSI_YELLOW, ANSI_RESET,
                               missing);
                    } else {
                        printf("%ss%s", ANSI_YELLOW, ANSI_RESET);
                        progress.chars_on_line++;
                        if (progress.chars_on_line >= progress.width) {
                            progress_finish_line(&progress);
                        }
                    }
                    fflush(stdout);
                    continue;
                }
            }

            captured_output[0] = '\0';
            run_opts.live_output = live_output && c->outlive;
            {
                int run_rc =
                    flat_case_run_ex(c, repo, use_flatl, &run_opts, &timing, err, sizeof err);
                if (run_rc == -2) {
                    if (show_skips) {
                        (void)skip_list_push(&skip_list, &skip_list_count, &skip_list_cap, c, err);
                    }
                    skipped++;
                    progress.run++;
                    if (each) {
                        printf("  #%d (%d/%d) %s\n  %ss%s  %s\n", c->id, progress.run,
                               progress.total, c->desc, ANSI_YELLOW, ANSI_RESET, err);
                    } else {
                        printf("%ss%s", ANSI_YELLOW, ANSI_RESET);
                        progress.chars_on_line++;
                        if (progress.chars_on_line >= progress.width) {
                            progress_finish_line(&progress);
                        }
                    }
                    fflush(stdout);
                    continue;
                }
                ok = run_rc == 0;
            }
            if (ok) {
                passed++;
            } else {
                failed++;
                if (!each) {
                    (void)fail_list_push(&fail_list, &fail_list_count, &fail_list_cap, c);
                }
            }
            if (each && show_time) {
                progress_on_result(&progress, ok, c, verbose, each, 1, use_flatl, &timing, err);
            } else {
                progress_on_result(&progress, ok, c, verbose, each, 0, use_flatl, NULL, err);
            }
            if (!run_opts.live_output && c->show_output && captured_output[0] != '\0') {
                size_t output_len = strlen(captured_output);
                printf("%s", captured_output);
                if (output_len > 0 && captured_output[output_len - 1] != '\n') {
                    printf("\n");
                }
                fflush(stdout);
            }
        }
        progress_finish_line(&progress);
        if (progress.run == 0) {
            printf(" (0/%d)\n", progress.total);
        }
        printf("\n");
    }

    printf("Passed: %s%d%s Failed: %s%d%s", ANSI_YELLOW, passed, ANSI_RESET, ANSI_YELLOW, failed,
           ANSI_RESET);
    if (skipped > 0) {
        printf(" Skipped: %s%d%s", ANSI_YELLOW, skipped, ANSI_RESET);
    }
    printf(" Total: %s%d%s\n", ANSI_YELLOW, passed + failed + skipped, ANSI_RESET);
    flat_time_print_tests_footer(flat_time_monotonic_ms() - session_t0);
    if (!each) {
        fail_list_print(fail_list, fail_list_count);
        skip_list_print(skip_list, skip_list_count);
    }

    fail_list_free(fail_list);
    skip_list_free(skip_list);
    flat_discover_free(cases);
    run_tests_filters_free(&filters);
    run_tests_filters_free(&excludes);
    return failed ? 1 : 0;
}
