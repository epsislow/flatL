#include "run_tests_parallel.h"

#ifndef _WIN32

#include <fcntl.h>

#include "flat_port.h"
#include "flat_time.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

#define RUN_TESTS_MAX_SUITES 128
#define RUN_TESTS_EVT_LINE 8192
#define RUN_TESTS_MAX_WORKERS RUN_TESTS_PARALLEL_MAX
#define PAR_PSTYLE3_INTERVAL_MS 20000.0
#define BUILT_MODS_MAX 64
#define BUILT_MOD_LEN 32

typedef struct {
    char ids[BUILT_MODS_MAX][BUILT_MOD_LEN];
    int count;
    int loaded;
} BuiltMods;

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int has_success;
} SuiteMark;

typedef struct {
    int cases_owned;
    int cases_steal;
    int snap_cases_owned;
    int snap_cases_steal;
    char suites[RUN_TESTS_MAX_SUITES][FLAT_CASE_SUITE_LEN];
    int suite_n;
} WorkerSlotStats;

typedef struct {
    pid_t pid;
    int slot;
    int assign_wr;
    int evt_rd;
    int active;
    char cur_suite[FLAT_CASE_SUITE_LEN];
    int fill_owned_si;
    int fill_stopping;
    int fill_waiting;
    int fill_inflight;
    int fill_inflight_id;
    char fill_inflight_suite[FLAT_CASE_SUITE_LEN];
    int cur_case_steal;
    WorkerSlotStats stats;
} WorkerProc;

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int *ids;
    int n;
    int claim_i;
} FillSuite;

static ssize_t read_evt_line(int fd, char *buf, size_t cap);

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int id;
    char desc[FLAT_CASE_MAX_DESC];
} ParFailEntry;

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int id;
    char desc[FLAT_CASE_MAX_DESC];
    char reason[512];
} ParSkipEntry;

static const FlatCase *parallel_find_case(const FlatCase *cases, int ncases, const char *suite,
                                          int id) {
    int i;
    for (i = 0; i < ncases; i++) {
        if (cases[i].id == id && strcmp(cases[i].suite, suite) == 0) {
            return &cases[i];
        }
    }
    return NULL;
}

static int par_fail_list_push(ParFailEntry **items, int *count, int *cap, const FlatCase *c) {
    ParFailEntry *p;

    if (!c) {
        return -1;
    }
    if (*count >= *cap) {
        int n = *cap ? *cap * 2 : 8;
        p = realloc(*items, (size_t)n * sizeof(ParFailEntry));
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

static int cmp_par_fail_entry(const void *a, const void *b) {
    const ParFailEntry *ca = a;
    const ParFailEntry *cb = b;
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

static void par_fail_list_print(ParFailEntry *items, int count) {
    int i;

    if (count <= 0) {
        return;
    }
    qsort(items, (size_t)count, sizeof items[0], cmp_par_fail_entry);
    printf("Fails list:\n");
    for (i = 0; i < count; i++) {
        printf("%s#%d — %s\n", items[i].suite, items[i].id, items[i].desc);
    }
}

static void par_fail_list_free(ParFailEntry *items) {
    free(items);
}

static int par_skip_list_push(ParSkipEntry **items, int *count, int *cap, const FlatCase *c,
                              const char *suite, int id, const char *reason) {
    ParSkipEntry *p;

    if (*count >= *cap) {
        int n = *cap ? *cap * 2 : 8;
        p = realloc(*items, (size_t)n * sizeof(ParSkipEntry));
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
        snprintf((*items)[*count].suite, sizeof (*items)[*count].suite, "%s", suite ? suite : "");
        (*items)[*count].id = id;
        (*items)[*count].desc[0] = '\0';
    }
    snprintf((*items)[*count].reason, sizeof (*items)[*count].reason, "%s", reason ? reason : "");
    (*count)++;
    return 0;
}

static int cmp_par_skip_entry(const void *a, const void *b) {
    const ParSkipEntry *ca = a;
    const ParSkipEntry *cb = b;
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

static void par_skip_list_print(ParSkipEntry *items, int count) {
    int i;

    if (count <= 0) {
        return;
    }
    qsort(items, (size_t)count, sizeof items[0], cmp_par_skip_entry);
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

static void par_skip_list_free(ParSkipEntry *items) {
    free(items);
}

static void evt_skip_reason_from_line(const char *line, char *reason, size_t cap) {
    const char *p = line + 5;
    int tabs = 0;
    size_t len;

    reason[0] = '\0';
    for (; *p; p++) {
        if (*p == '\t' && ++tabs == 3) {
            p++;
            break;
        }
    }
    if (tabs < 3 || !*p) {
        return;
    }
    len = strcspn(p, "\n\r");
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(reason, p, len);
    reason[len] = '\0';
}

static void par_note_done_skip(int show_skips, ParSkipEntry **items, int *count, int *cap,
                               const FlatCase *cases, int ncases, const char *suite, int id,
                               const char *line) {
    char reason[512];

    if (!show_skips) {
        return;
    }
    evt_skip_reason_from_line(line, reason, sizeof reason);
    {
        const FlatCase *fc = parallel_find_case(cases, ncases, suite, id);
        (void)par_skip_list_push(items, count, cap, fc, suite, id, reason);
    }
}

static int g_color;

#define ANSI_GREEN (g_color ? "\x1b[32m" : "")
#define ANSI_CYAN (g_color ? "\x1b[36m" : "")
#define ANSI_RED (g_color ? "\x1b[31m" : "")
#define ANSI_YELLOW (g_color ? "\x1b[33m" : "")
#define ANSI_RESET (g_color ? "\x1b[0m" : "")

int run_tests_parallel_available(void) {
    return 1;
}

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

static void evt_write_line(int fd, const char *line) {
    size_t n = strlen(line);
    (void)write(fd, line, n);
    (void)write(fd, "\n", 1);
}

static void evt_encode_field(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    const unsigned char *p;
    if (!dst || cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (!src) {
        return;
    }
    for (p = (const unsigned char *)src; *p && o + 2 < cap; p++) {
        if (*p == '\t' || *p == '\n' || *p == '\r') {
            if (o + 1 < cap) {
                dst[o++] = ' ';
            }
        } else {
            dst[o++] = (char)*p;
        }
    }
    dst[o] = '\0';
}

static void evt_emit_skip(int evt_fd, const char *suite, int id, const char *reason) {
    char enc[FLAT_CASE_MAX_DESC * 2];
    char line[RUN_TESTS_EVT_LINE];

    evt_encode_field(enc, sizeof enc, reason ? reason : "");
    snprintf(line, sizeof line, "done\t%s\tskip\t%d\t%s", suite, id, enc);
    evt_write_line(evt_fd, line);
}

static int set_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

static int assign_suite(int wr_fd, const char *suite) {
    if (!suite || !suite[0]) {
        return write(wr_fd, "\n", 1) == 1 ? 0 : -1;
    }
    return (int)write(wr_fd, suite, strlen(suite)) > 0 && write(wr_fd, "\n", 1) == 1 ? 0 : -1;
}

static int assign_run_case(int wr_fd, const char *suite, int id) {
    char buf[FLAT_CASE_SUITE_LEN + 32];

    snprintf(buf, sizeof buf, "run\t%s\t%d\n", suite, id);
    return write(wr_fd, buf, strlen(buf)) == (ssize_t)strlen(buf) ? 0 : -1;
}

static int fill_suites_free(FillSuite *suites, int nsuites) {
    int i;

    if (!suites) {
        return 0;
    }
    for (i = 0; i < nsuites; i++) {
        free(suites[i].ids);
    }
    free(suites);
    return 0;
}

static int fill_suites_build(const FlatCase *cases, int ncases, const RunTestsFilterList *include,
                             const RunTestsFilterList *exclude, const RunTestsCategFilter *categ,
                             char suite_names[][FLAT_CASE_SUITE_LEN], int nsuite_names,
                             FillSuite **out_suites) {
    FillSuite *suites;
    int si;
    int i;

    suites = calloc((size_t)nsuite_names, sizeof(FillSuite));
    if (!suites) {
        return -1;
    }
    for (si = 0; si < nsuite_names; si++) {
        int cap = 0;
        int n = 0;
        int *ids = NULL;

        snprintf(suites[si].suite, sizeof suites[si].suite, "%s", suite_names[si]);
        for (i = 0; i < ncases; i++) {
            const FlatCase *c = &cases[i];

            if (!run_tests_case_selected(include, exclude, categ, c)) {
                continue;
            }
            if (strcmp(c->suite, suite_names[si]) != 0) {
                continue;
            }
            if (n >= cap) {
                int nc = cap ? cap * 2 : 16;
                int *p = realloc(ids, (size_t)nc * sizeof(int));
                if (!p) {
                    free(ids);
                    fill_suites_free(suites, nsuite_names);
                    free(suites);
                    return -1;
                }
                ids = p;
                cap = nc;
            }
            ids[n++] = c->id;
        }
        suites[si].ids = ids;
        suites[si].n = n;
        suites[si].claim_i = 0;
    }
    *out_suites = suites;
    return 0;
}

static int fill_suite_claim(FillSuite *suites, int si, char *suite_out, int *id_out) {
    if (si < 0 || !suites || suites[si].claim_i >= suites[si].n) {
        return 0;
    }
    if (suite_out) {
        snprintf(suite_out, FLAT_CASE_SUITE_LEN, "%s", suites[si].suite);
    }
    *id_out = suites[si].ids[suites[si].claim_i++];
    return 1;
}

static int fill_suite_remaining(const FillSuite *suites, int si) {
    if (si < 0 || !suites) {
        return 0;
    }
    return suites[si].n - suites[si].claim_i;
}

static int fill_pick_steal_suite(FillSuite *suites, int nsuites) {
    int best = -1;
    int best_rem = 0;
    int i;

    for (i = 0; i < nsuites; i++) {
        int rem = fill_suite_remaining(suites, i);
        if (rem > best_rem) {
            best_rem = rem;
            best = i;
        }
    }
    return best_rem > 0 ? best : -1;
}

static int run_one_case_fill(const char *repo, FlatCase *cases, int ncases, const char *suite,
                             int id, const BuiltMods *built_mods, int evt_fd, int use_flatl,
                             int show_time, int no_fb_cache, int no_cc_cache) {
    const FlatCase *c = parallel_find_case(cases, ncases, suite, id);
    FlatCaseRunOptions run_opts = {0};
    char captured_output[4096];
    char err[512];
    char line[RUN_TESTS_EVT_LINE];
    char desc_enc[FLAT_CASE_MAX_DESC * 2];
    int run_rc;
    int ok;

    if (!c) {
        evt_emit_skip(evt_fd, suite, id, "case not in catalog");
        return 0;
    }
    run_opts.measure = 1;
    run_opts.inject_tool_time = show_time;
    run_opts.no_fb_cache = no_fb_cache;
    run_opts.no_cc_cache = no_cc_cache;
    run_opts.captured_output = captured_output;
    run_opts.captured_output_size = sizeof captured_output;
    run_opts.live_output = 0;

    {
        char missing[BUILT_MOD_LEN];
        if (case_missing_mod(c, built_mods, missing, sizeof missing)) {
            snprintf(err, sizeof err, "missing requirement %s", missing);
            evt_emit_skip(evt_fd, suite, id, err);
            return 0;
        }
        if (case_unwanted_mod(c, built_mods, missing, sizeof missing)) {
            snprintf(err, sizeof err, "unwanted capability %s", missing);
            evt_emit_skip(evt_fd, suite, id, err);
            return 0;
        }
    }

    captured_output[0] = '\0';
    run_rc = flat_case_run_ex(c, repo, use_flatl, &run_opts, NULL, err, sizeof err);
    if (run_rc == -2) {
        evt_emit_skip(evt_fd, suite, id, err);
        return 0;
    }
    ok = run_rc == 0;
    if (!ok) {
        evt_encode_field(desc_enc, sizeof desc_enc, err);
        snprintf(line, sizeof line, "fail\t%s\t%d\t%s", suite, id, desc_enc);
        evt_write_line(evt_fd, line);
    }
    snprintf(line, sizeof line, "done\t%s\t%s\t%d", suite, ok ? "ok" : "fail", id);
    evt_write_line(evt_fd, line);
    return ok ? 0 : 1;
}

int run_tests_fill_worker_main(const char *repo, FlatCase *cases, int ncases,
                               const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                               const RunTestsCategFilter *categ, int slot, int wtotal, int assign_fd,
                               int evt_fd, int use_flatl, int show_time, int no_fb_cache,
                               int no_cc_cache) {
    BuiltMods built_mods = {0};
    int exit_fail = 0;
    char assign_line[512];

    (void)slot;
    (void)wtotal;
    (void)filters;
    (void)exclude;
    (void)categ;

    if (load_built_mods(repo, &built_mods) != 0) {
        built_mods.loaded = 0;
    } else {
        load_built_gpu_flags(repo, &built_mods);
    }

    for (;;) {
        ssize_t ln;

        evt_write_line(evt_fd, "ready");
        ln = read_evt_line(assign_fd, assign_line, sizeof assign_line);
        if (ln <= 0) {
            return exit_fail ? 1 : 0;
        }
        if (assign_line[0] == '\0') {
            return exit_fail ? 1 : 0;
        }
        if (strncmp(assign_line, "run\t", 4) == 0) {
            char suite[FLAT_CASE_SUITE_LEN];
            int id;
            if (sscanf(assign_line + 4, "%63[^\t]\t%d", suite, &id) >= 2) {
                if (run_one_case_fill(repo, cases, ncases, suite, id, &built_mods, evt_fd,
                                      use_flatl, show_time, no_fb_cache, no_cc_cache) != 0) {
                    exit_fail = 1;
                }
            }
        }
    }
}

static int run_one_suite_worker(const char *repo, FlatCase *cases, int ncases,
                                const RunTestsFilterList *filters,
                                const RunTestsFilterList *exclude,
                                const RunTestsCategFilter *categ, const char *suite_only,
                                const BuiltMods *built_mods, int evt_fd, int each, int use_flatl,
                                int show_time, int no_fb_cache, int no_cc_cache, int *out_failed) {
    int i;
    int suite_run = 0;
    int suite_total = run_tests_count_filtered(cases, ncases, filters, exclude, categ, suite_only);
    FlatCaseRunOptions run_opts = {0};
    char captured_output[4096];
    char err[512];
    char line[RUN_TESTS_EVT_LINE];
    int failed = 0;

    run_opts.measure = 1;
    run_opts.inject_tool_time = each && show_time;
    run_opts.no_fb_cache = no_fb_cache;
    run_opts.no_cc_cache = no_cc_cache;
    run_opts.captured_output = captured_output;
    run_opts.captured_output_size = sizeof captured_output;
    run_opts.live_output = 0;

    for (i = 0; i < ncases; i++) {
        FlatCase *c = &cases[i];
        FlatCaseTiming timing = {0};
        int ok;
        int run_rc;
        char desc_enc[FLAT_CASE_MAX_DESC * 2];

        if (!run_tests_case_selected(filters, exclude, categ, c)) {
            continue;
        }
        if (strcmp(c->suite, suite_only) != 0) {
            continue;
        }
        suite_run++;
        if (each) {
            evt_encode_field(desc_enc, sizeof desc_enc, c->desc);
            snprintf(line, sizeof line, "each\t%s\t%d\t%d\t%d\t%s", c->suite, c->id, suite_run,
                     suite_total, desc_enc);
            evt_write_line(evt_fd, line);
        }

        {
            char missing[BUILT_MOD_LEN];
            if (case_missing_mod(c, built_mods, missing, sizeof missing)) {
                snprintf(err, sizeof err, "missing requirement %s", missing);
                evt_emit_skip(evt_fd, c->suite, c->id, err);
                continue;
            }
            if (case_unwanted_mod(c, built_mods, missing, sizeof missing)) {
                snprintf(err, sizeof err, "unwanted capability %s", missing);
                evt_emit_skip(evt_fd, c->suite, c->id, err);
                continue;
            }
        }

        captured_output[0] = '\0';
        run_rc = flat_case_run_ex(c, repo, use_flatl, &run_opts, &timing, err, sizeof err);
        if (run_rc == -2) {
            evt_emit_skip(evt_fd, c->suite, c->id, err);
            continue;
        }
        ok = run_rc == 0;
        if (!ok) {
            failed++;
            evt_encode_field(desc_enc, sizeof desc_enc, err);
            snprintf(line, sizeof line, "fail\t%s\t%d\t%s", c->suite, c->id, desc_enc);
            evt_write_line(evt_fd, line);
        }
        snprintf(line, sizeof line, "done\t%s\t%s\t%d", c->suite, ok ? "ok" : "fail", c->id);
        evt_write_line(evt_fd, line);
        (void)timing;
    }

    snprintf(line, sizeof line, "suite_done\t%s", suite_only);
    evt_write_line(evt_fd, line);
    *out_failed = failed;
    return failed > 0 ? 1 : 0;
}

int run_tests_worker_main(const char *repo, FlatCase *cases, int ncases,
                          const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                          const RunTestsCategFilter *categ, int slot, int wtotal, int assign_fd,
                          int evt_fd, int verbose, int each, int use_flatl, int show_time,
                          int no_fb_cache, int no_cc_cache) {
    BuiltMods built_mods = {0};
    char assign_buf[FLAT_CASE_SUITE_LEN];
    size_t assign_len = 0;
    ssize_t nr;
    int exit_fail = 0;

    (void)slot;
    (void)wtotal;
    (void)verbose;

    if (load_built_mods(repo, &built_mods) != 0) {
        built_mods.loaded = 0;
    } else {
        load_built_gpu_flags(repo, &built_mods);
    }

    for (;;) {
        char suite[FLAT_CASE_SUITE_LEN];
        int f = 0;

        assign_len = 0;
        while (assign_len + 1 < sizeof assign_buf) {
            nr = read(assign_fd, assign_buf + assign_len, 1);
            if (nr == 0) {
                return exit_fail ? 1 : 0;
            }
            if (nr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return 1;
            }
            if (assign_buf[assign_len] == '\n') {
                assign_buf[assign_len] = '\0';
                break;
            }
            assign_len++;
        }
        if (assign_buf[0] == '\0') {
            return exit_fail ? 1 : 0;
        }
        snprintf(suite, sizeof suite, "%s", assign_buf);
        if (run_one_suite_worker(repo, cases, ncases, filters, exclude, categ, suite, &built_mods,
                                 evt_fd, each, use_flatl, show_time, no_fb_cache, no_cc_cache,
                                 &f) != 0) {
            exit_fail = 1;
        }
    }
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} ParPendingSlotLines;

typedef struct {
    int run;
    int total;
    int width;
    int chars_on_line;
    SuiteMark marks[RUN_TESTS_MAX_SUITES];
    int mark_n;
    ParPendingSlotLines pending_slot;
} ParProgress;

static int suite_mark_has(SuiteMark *marks, int n, const char *suite) {
    int i;
    for (i = 0; i < n; i++) {
        if (strcmp(marks[i].suite, suite) == 0) {
            return marks[i].has_success;
        }
    }
    return 0;
}

static void suite_mark_set(SuiteMark *marks, int *n, int cap, const char *suite) {
    int i;
    for (i = 0; i < *n; i++) {
        if (strcmp(marks[i].suite, suite) == 0) {
            marks[i].has_success = 1;
            return;
        }
    }
    if (*n >= cap) {
        return;
    }
    snprintf(marks[*n].suite, sizeof marks[*n].suite, "%s", suite);
    marks[*n].has_success = 1;
    (*n)++;
}

static int par_pending_append(ParPendingSlotLines *pl, const char *line) {
    size_t n = strlen(line);

    if (pl->len + n + 1 > pl->cap) {
        size_t need = pl->len + n + 1;
        size_t nc = pl->cap ? pl->cap * 2 : 256;
        char *p;

        while (nc < need) {
            nc *= 2;
        }
        p = realloc(pl->buf, nc);
        if (!p) {
            return -1;
        }
        pl->buf = p;
        pl->cap = nc;
    }
    memcpy(pl->buf + pl->len, line, n);
    pl->len += n;
    return 0;
}

static void par_pending_flush(ParPendingSlotLines *pl) {
    if (pl->len == 0) {
        return;
    }
    fwrite(pl->buf, 1, pl->len, stdout);
    pl->len = 0;
    fflush(stdout);
}

static void par_pending_free(ParPendingSlotLines *pl) {
    free(pl->buf);
    pl->buf = NULL;
    pl->len = 0;
    pl->cap = 0;
}

static void worker_stats_note_suite(WorkerSlotStats *st, const char *suite) {
    int i;

    if (!st || !suite || !suite[0]) {
        return;
    }
    for (i = 0; i < st->suite_n; i++) {
        if (strcmp(st->suites[i], suite) == 0) {
            return;
        }
    }
    if (st->suite_n >= RUN_TESTS_MAX_SUITES) {
        return;
    }
    snprintf(st->suites[st->suite_n], sizeof st->suites[st->suite_n], "%s", suite);
    st->suite_n++;
}

static void worker_stats_note_case(WorkerSlotStats *st, const char *suite, int is_steal) {
    worker_stats_note_suite(st, suite);
    if (is_steal) {
        st->cases_steal++;
    } else {
        st->cases_owned++;
    }
}

static const char *worker_stats_live_suffix(const WorkerProc *w, int with_fill) {
    if (!w->active) {
        return "-end-";
    }
    if (with_fill && w->fill_waiting) {
        return "-idle-";
    }
    if (with_fill && w->cur_case_steal) {
        return "-steal-";
    }
    if (w->cur_suite[0] != '\0') {
        return w->cur_suite;
    }
    return "-idle-";
}

static void par_print_worker_stats_lines(const WorkerProc *workers, int nw, int W, int with_fill,
                                         int live_suffix, int delta_mode) {
    int i;

    for (i = 0; i < nw; i++) {
        const WorkerProc *w = &workers[i];
        const WorkerSlotStats *st = &w->stats;
        const char *suffix = live_suffix ? worker_stats_live_suffix(w, with_fill) : NULL;
        int co = st->cases_owned;
        int cs = st->cases_steal;

        if (delta_mode && live_suffix) {
            co = st->cases_owned - st->snap_cases_owned;
            cs = st->cases_steal - st->snap_cases_steal;
        }

        if (with_fill) {
            if (live_suffix && delta_mode) {
                printf("-%d/%d: %d suites (+%d cases + %d steal) %s\n", w->slot, W, st->suite_n,
                       co, cs, suffix);
            } else if (live_suffix) {
                printf("-%d/%d: %d suites (%d cases + %d steal) %s\n", w->slot, W, st->suite_n, co,
                       cs, suffix);
            } else {
                printf("-%d/%d: %d suites (%d cases + %d steal)\n", w->slot, W, st->suite_n, co,
                       cs);
            }
        } else if (live_suffix && delta_mode) {
            printf("-%d/%d: %d suites (+%d cases) %s\n", w->slot, W, st->suite_n, co, suffix);
        } else if (live_suffix) {
            printf("-%d/%d: %d suites (%d cases) %s\n", w->slot, W, st->suite_n, co, suffix);
        } else {
            printf("-%d/%d: %d suites (%d cases)\n", w->slot, W, st->suite_n, co);
        }
    }
    fflush(stdout);
}

static void par_print_worker_stats_block(const WorkerProc *workers, int nw, int W, int with_fill,
                                         int live_suffix, int delta_mode) {
    printf("===\n");
    par_print_worker_stats_lines(workers, nw, W, with_fill, live_suffix, delta_mode);
}

static void worker_stats_snap_save(WorkerProc *workers, int nw) {
    int i;

    for (i = 0; i < nw; i++) {
        workers[i].stats.snap_cases_owned = workers[i].stats.cases_owned;
        workers[i].stats.snap_cases_steal = workers[i].stats.cases_steal;
    }
}

static void par_print_pstyle_final_summary(const WorkerProc *workers, int nw, int W,
                                           int parallel_pstyle, int with_fill) {
    if (parallel_pstyle != 2 && parallel_pstyle != 3 && parallel_pstyle != 4) {
        return;
    }
    par_print_worker_stats_block(workers, nw, W, with_fill, 0, 0);
}

static int par_pstyle_poll_timeout_ms(int parallel_pstyle, double next_tick_ms) {
    double now;
    double remain;

    if (parallel_pstyle != 3 && parallel_pstyle != 4) {
        return -1;
    }
    now = flat_time_monotonic_ms();
    if (now >= next_tick_ms) {
        return 0;
    }
    remain = next_tick_ms - now;
    if (remain > 2147483000.0) {
        remain = 2147483000.0;
    }
    if (remain < 1.0) {
        return 1;
    }
    return (int)remain;
}

static void par_progress_finish_line(ParProgress *p) {
    if (p->chars_on_line > 0) {
        printf(" (%d/%d)\n", p->run, p->total);
        p->chars_on_line = 0;
        fflush(stdout);
        par_pending_flush(&p->pending_slot);
    }
}

static void par_pstyle_periodic_snapshot(ParProgress *prog, WorkerProc *workers, int nw, int W,
                                         int with_fill, int parallel_pstyle) {
    int delta_mode = parallel_pstyle == 4;

    par_progress_finish_line(prog);
    par_print_worker_stats_block(workers, nw, W, with_fill, 1, delta_mode);
    if (delta_mode) {
        worker_stats_snap_save(workers, nw);
    }
}

static void par_progress_dot(ParProgress *p, const char *suite, const char *status, int dot_alt) {
    const char *dot_color = dot_alt ? ANSI_CYAN : ANSI_GREEN;
    if (strcmp(status, "skip") == 0) {
        printf("%ss%s", ANSI_YELLOW, ANSI_RESET);
    } else if (strcmp(status, "fail") == 0) {
        printf("%sF%s", ANSI_RED, ANSI_RESET);
    } else {
        const char *marker = suite_mark_has(p->marks, p->mark_n, suite) ? "." : ";";
        printf("%s%s%s", dot_color, marker, ANSI_RESET);
        if (strcmp(status, "ok") == 0) {
            suite_mark_set(p->marks, &p->mark_n, RUN_TESTS_MAX_SUITES, suite);
        }
    }
    p->run++;
    p->chars_on_line++;
    if (p->chars_on_line >= p->width) {
        par_progress_finish_line(p);
    }
    fflush(stdout);
}

static ssize_t read_evt_line(int fd, char *buf, size_t cap) {
    size_t n = 0;
    for (;;) {
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r == 0) {
            if (n > 0) {
                buf[n] = '\0';
                return (ssize_t)n;
            }
            return 0;
        }
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (c == '\n') {
            buf[n] = '\0';
            return (ssize_t)n;
        }
        if (n + 1 < cap) {
            buf[n++] = c;
        }
    }
}

static int dispatch_next_suite(WorkerProc *w, int W, char suites[][FLAT_CASE_SUITE_LEN],
                               int nsuites, int *queue_idx, ParProgress *prog,
                               int active_workers, int show_suites) {
    const char *next;
    int workers_left;
    char slot_line[256];

    if (*queue_idx >= nsuites) {
        workers_left = active_workers - 1;
        if (workers_left < 0) {
            workers_left = 0;
        }
        snprintf(slot_line, sizeof slot_line, "-%d/%d: %s (end/left %d)\n", w->slot, W,
                 w->cur_suite, workers_left);
        if (show_suites) {
            par_progress_finish_line(prog);
            fputs(slot_line, stdout);
            fflush(stdout);
        } else if (par_pending_append(&prog->pending_slot, slot_line) != 0) {
            return -1;
        }
        if (assign_suite(w->assign_wr, "") != 0) {
            return -1;
        }
        return 0;
    }
    next = suites[*queue_idx];
    (*queue_idx)++;
    if (show_suites) {
        par_progress_finish_line(prog);
        printf("-%d/%d: %s (done) => %s (start)\n", w->slot, W, w->cur_suite, next);
        fflush(stdout);
    }
    snprintf(w->cur_suite, sizeof w->cur_suite, "%s", next);
    if (assign_suite(w->assign_wr, next) != 0) {
        return -1;
    }
    return 0;
}

static int fill_assign_case(WorkerProc *w, const char *suite, int id) {
    if (!w || !suite) {
        return -1;
    }
    w->fill_waiting = 0;
    w->fill_inflight = 1;
    w->fill_inflight_id = id;
    snprintf(w->fill_inflight_suite, sizeof w->fill_inflight_suite, "%s", suite);
    if (assign_run_case(w->assign_wr, suite, id) != 0) {
        return -1;
    }
    return 0;
}

static int fill_dispatch_work(WorkerProc *w, int W, FillSuite *suites, int nsuites, int *suite_q,
                              ParProgress *prog, int active_workers, int show_suites,
                              int parallel_pstyle, int *stole) {
    char suite[FLAT_CASE_SUITE_LEN];
    char prev_suite[FLAT_CASE_SUITE_LEN];
    int id;
    int si;
    char slot_line[256];
    int workers_left;

    *stole = 0;
    if (w->fill_stopping) {
        return 0;
    }

    if (w->fill_owned_si >= 0) {
        si = w->fill_owned_si;
        if (fill_suite_claim(suites, si, suite, &id)) {
            snprintf(w->cur_suite, sizeof w->cur_suite, "%s", suite);
            worker_stats_note_case(&w->stats, suite, 0);
            w->cur_case_steal = 0;
            return fill_assign_case(w, suite, id);
        }
        w->fill_owned_si = -1;
    }

    if (*suite_q < nsuites) {
        prev_suite[0] = '\0';
        if (w->cur_suite[0] != '\0') {
            snprintf(prev_suite, sizeof prev_suite, "%s", w->cur_suite);
        }
        si = (*suite_q)++;
        w->fill_owned_si = si;
        if (show_suites) {
            par_progress_finish_line(prog);
            if (prev_suite[0] != '\0') {
                printf("-%d/%d: %s (done) => %s (start)\n", w->slot, W, prev_suite,
                       suites[si].suite);
            } else {
                printf("-%d/%d: %s (start)\n", w->slot, W, suites[si].suite);
            }
            fflush(stdout);
        }
        snprintf(w->cur_suite, sizeof w->cur_suite, "%s", suites[si].suite);
        if (fill_suite_claim(suites, si, suite, &id)) {
            worker_stats_note_case(&w->stats, suite, 0);
            w->cur_case_steal = 0;
            return fill_assign_case(w, suite, id);
        }
        w->fill_owned_si = -1;
    }

    si = fill_pick_steal_suite(suites, nsuites);
    if (si >= 0 && fill_suite_claim(suites, si, suite, &id)) {
        *stole = 1;
        snprintf(w->cur_suite, sizeof w->cur_suite, "%s", suite);
        worker_stats_note_case(&w->stats, suite, 1);
        w->cur_case_steal = 1;
        if (parallel_pstyle == 1) {
            printf("-%d/%d: %s #%d (steal)\n", w->slot, W, suite, id);
            fflush(stdout);
        }
        return fill_assign_case(w, suite, id);
    }

    if (prog->run < prog->total) {
        /* Keep the worker blocked on its assignment pipe until a case completes.
         * The controller will wake it when completed work makes stealing possible. */
        w->fill_waiting = 1;
        return 0;
    }

    workers_left = active_workers - 1;
    if (workers_left < 0) {
        workers_left = 0;
    }
    snprintf(slot_line, sizeof slot_line, "-%d/%d: %s (end/left %d)\n", w->slot, W, w->cur_suite,
             workers_left);
    if (show_suites) {
        par_progress_finish_line(prog);
        fputs(slot_line, stdout);
        fflush(stdout);
    } else if (par_pending_append(&prog->pending_slot, slot_line) != 0) {
        return -1;
    }
    w->fill_waiting = 0;
    w->fill_stopping = 1;
    return assign_suite(w->assign_wr, "");
}

static void close_worker_pipes(WorkerProc *w) {
    if (w->assign_wr >= 0) {
        close(w->assign_wr);
        w->assign_wr = -1;
    }
    if (w->evt_rd >= 0) {
        close(w->evt_rd);
        w->evt_rd = -1;
    }
}

static void fill_worker_reap(WorkerProc *w, FlatCase *cases, int ncases, int verbose,
                             ParProgress *prog, int dot_alt, int *failed, int *any_child_fail,
                             ParFailEntry **fail_list, int *fail_list_count, int *fail_list_cap,
                             int *active_workers) {
    int st = 0;
    pid_t wr;

    if (!w || !w->active) {
        return;
    }
    wr = waitpid(w->pid, &st, 0);
    if (wr != w->pid || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        *any_child_fail = 1;
    }

    if (w->fill_inflight) {
        const char *suite = w->fill_inflight_suite;
        int id = w->fill_inflight_id;
        const FlatCase *fc = parallel_find_case(cases, ncases, suite, id);

        if (verbose) {
            par_progress_finish_line(prog);
            printf("  FAIL %s#%d\n    worker %d exited before reporting completion\n", suite, id,
                   w->slot);
            fflush(stdout);
        }
        par_progress_dot(prog, suite, "fail", dot_alt);
        (*failed)++;
        if (fc) {
            (void)par_fail_list_push(fail_list, fail_list_count, fail_list_cap, fc);
        }
        w->fill_inflight = 0;
        w->fill_inflight_suite[0] = '\0';
        *any_child_fail = 1;
    } else if (!w->fill_stopping) {
        if (verbose) {
            par_progress_finish_line(prog);
            printf("  FAIL worker %d exited unexpectedly\n", w->slot);
            fflush(stdout);
        }
        *any_child_fail = 1;
    }

    close_worker_pipes(w);
    w->active = 0;
    w->fill_waiting = 0;
    if (*active_workers > 0) {
        (*active_workers)--;
    }
}

int run_tests_parallel_run(const char *repo, FlatCase *cases, int ncases,
                           const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                           const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                           int each, int show_suites, int parallel_pstyle, int progress_width,
                           int use_flatl, int show_time, int no_fb_cache, int no_cc_cache,
                           int show_skips, int color_enabled) {
    char suites[RUN_TESTS_MAX_SUITES][FLAT_CASE_SUITE_LEN];
    int nsuites;
    int W;
    int queue_idx = 0;
    WorkerProc workers[RUN_TESTS_MAX_WORKERS];
    int nw = 0;
    int active_workers = 0;
    ParProgress prog = {0};
    double session_t0;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    int any_child_fail = 0;
    ParFailEntry *fail_list = NULL;
    int fail_list_count = 0;
    int fail_list_cap = 0;
    ParSkipEntry *skip_list = NULL;
    int skip_list_count = 0;
    int skip_list_cap = 0;
    int i;

    g_color = color_enabled;

    nsuites = run_tests_collect_suites(cases, ncases, filters, exclude, categ, suites,
                                       RUN_TESTS_MAX_SUITES);
    if (nsuites < 2) {
        fprintf(stderr, "run_tests: -p requires at least 2 suites in the selection\n");
        return 2;
    }
    if (parallel_jobs < RUN_TESTS_PARALLEL_MIN || parallel_jobs > RUN_TESTS_PARALLEL_MAX) {
        fprintf(stderr, "run_tests: -p requires %d–%d (omit -p for serial)\n",
                RUN_TESTS_PARALLEL_MIN, RUN_TESTS_PARALLEL_MAX);
        return 2;
    }
    if (parallel_jobs == 1) {
        fprintf(stderr, "run_tests: -p1 is invalid; use -p2..-%d or run without -p\n",
                RUN_TESTS_PARALLEL_MAX);
        return 2;
    }

    W = parallel_jobs;
    if (W > nsuites) {
        W = nsuites;
    }

    prog.total = run_tests_count_filtered(cases, ncases, filters, exclude, categ, NULL);
    prog.width = progress_width > 0 ? progress_width : 40;

    memset(workers, 0, sizeof workers);
    session_t0 = flat_time_monotonic_ms();

    fflush(stdout);
    fflush(stderr);

    printf("[%d/%d children]\n", W, W);
    for (i = 0; i < W; i++) {
        const char *suite = suites[queue_idx++];
        int assign_pipe[2];
        int evt_pipe[2];
        pid_t pid;
        WorkerProc *w = &workers[nw];

        if (pipe(assign_pipe) != 0 || pipe(evt_pipe) != 0) {
            return 1;
        }
        pid = fork();
        if (pid < 0) {
            return 1;
        }
        if (pid == 0) {
            int wi;
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                close(devnull);
            }
            close(assign_pipe[1]);
            close(evt_pipe[0]);
            for (wi = 0; wi < i; wi++) {
                close(workers[wi].assign_wr);
                close(workers[wi].evt_rd);
            }
            exit(run_tests_worker_main(repo, cases, ncases, filters, exclude, categ, i + 1, W,
                                       assign_pipe[0], evt_pipe[1], verbose, each, use_flatl,
                                       show_time, no_fb_cache, no_cc_cache));
        }
        w->pid = pid;
        w->slot = i + 1;
        w->assign_wr = assign_pipe[1];
        w->evt_rd = evt_pipe[0];
        w->active = 1;
        snprintf(w->cur_suite, sizeof w->cur_suite, "%s", suite);
        close(assign_pipe[0]);
        close(evt_pipe[1]);
        printf("-%d/%d: %s (start)\n", w->slot, W, suite);
        if (assign_suite(w->assign_wr, suite) != 0) {
            return 1;
        }
        nw++;
        active_workers++;
    }
    printf("===\n");
    fflush(stdout);

    {
        double pstyle_tick_next_ms = session_t0 + PAR_PSTYLE3_INTERVAL_MS;

        while (active_workers > 0) {
            struct pollfd pfds[RUN_TESTS_MAX_WORKERS];
            int nfds = 0;
            int pi;
            char line[RUN_TESTS_EVT_LINE];

            for (i = 0; i < nw; i++) {
                if (!workers[i].active) {
                    continue;
                }
                pfds[nfds].fd = workers[i].evt_rd;
                pfds[nfds].events = POLLIN;
                pfds[nfds].revents = 0;
                nfds++;
            }
            if (nfds == 0) {
                break;
            }
            pi = poll(pfds, (nfds_t)nfds,
                      par_pstyle_poll_timeout_ms(parallel_pstyle, pstyle_tick_next_ms));
            if (pi < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (pi == 0 && (parallel_pstyle == 3 || parallel_pstyle == 4)) {
                double now = flat_time_monotonic_ms();

                if (now >= pstyle_tick_next_ms) {
                    par_pstyle_periodic_snapshot(&prog, workers, nw, W, 0, parallel_pstyle);
                    pstyle_tick_next_ms += PAR_PSTYLE3_INTERVAL_MS;
                }
                continue;
            }
            for (pi = 0; pi < nfds; pi++) {
                WorkerProc *w = NULL;
                int widx;
                ssize_t ln;
                char *tok;
                char *p;
                int dot_alt;

                if (!(pfds[pi].revents & POLLIN)) {
                    if (pfds[pi].revents & (POLLHUP | POLLERR)) {
                        for (widx = 0; widx < nw; widx++) {
                            if (workers[widx].evt_rd == pfds[pi].fd) {
                                w = &workers[widx];
                                break;
                            }
                        }
                        if (w) {
                            int st;
                            waitpid(w->pid, &st, 0);
                            if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
                                any_child_fail = 1;
                            }
                            close_worker_pipes(w);
                            w->active = 0;
                            active_workers--;
                        }
                    }
                    continue;
                }
                for (widx = 0; widx < nw; widx++) {
                    if (workers[widx].evt_rd == pfds[pi].fd) {
                        w = &workers[widx];
                        break;
                    }
                }
                if (!w) {
                    continue;
                }
                ln = read_evt_line(w->evt_rd, line, sizeof line);
                if (ln <= 0) {
                    int st;
                    waitpid(w->pid, &st, 0);
                    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
                        any_child_fail = 1;
                    }
                    close_worker_pipes(w);
                    w->active = 0;
                    active_workers--;
                    continue;
                }
                dot_alt = (w->slot % 2) == 0;
                if (strncmp(line, "each\t", 5) == 0) {
                    char suite[FLAT_CASE_SUITE_LEN];
                    int id;
                    int k;
                    int n;
                    char desc[FLAT_CASE_MAX_DESC];
                    if (sscanf(line + 5, "%63[^\t]\t%d\t%d\t%d\t%255[^\n]", suite, &id, &k, &n,
                               desc) >= 5) {
                        printf("-%d/%d: %s #%d (%d/%d) %s\n", w->slot, W, suite, id, k, n, desc);
                        fflush(stdout);
                    }
                } else if (strncmp(line, "fail\t", 5) == 0) {
                    char suite[FLAT_CASE_SUITE_LEN];
                    int id;
                    char msg[512];
                    if (sscanf(line + 5, "%63[^\t]\t%d\t%511[^\n]", suite, &id, msg) >= 3) {
                        if (verbose) {
                            par_progress_finish_line(&prog);
                            printf("  FAIL %s#%d\n    %s\n", suite, id, msg);
                            fflush(stdout);
                        }
                    }
                } else if (strncmp(line, "done\t", 5) == 0) {
                    char suite[FLAT_CASE_SUITE_LEN];
                    char status[16];
                    int id;
                    (void)id;
                    if (sscanf(line + 5, "%63[^\t]\t%15[^\t]\t%d", suite, status, &id) >= 2) {
                        worker_stats_note_case(&w->stats, suite, 0);
                        par_progress_dot(&prog, suite, status, dot_alt);
                        if (strcmp(status, "ok") == 0) {
                            passed++;
                        } else if (strcmp(status, "fail") == 0) {
                            const FlatCase *fc;
                            failed++;
                            if (!each) {
                                fc = parallel_find_case(cases, ncases, suite, id);
                                if (fc) {
                                    (void)par_fail_list_push(&fail_list, &fail_list_count,
                                                             &fail_list_cap, fc);
                                }
                            }
                        } else if (strcmp(status, "skip") == 0) {
                            skipped++;
                            par_note_done_skip(show_skips, &skip_list, &skip_list_count, &skip_list_cap,
                                               cases, ncases, suite, id, line);
                        }
                    }
                } else if (strncmp(line, "suite_done\t", 11) == 0) {
                    p = line + 11;
                    if (dispatch_next_suite(w, W, suites, nsuites, &queue_idx, &prog, active_workers,
                                            show_suites) != 0) {
                        any_child_fail = 1;
                    }
                    tok = p;
                    (void)tok;
                }
            }
        }
    }

    par_progress_finish_line(&prog);
    par_pending_flush(&prog.pending_slot);
    par_pending_free(&prog.pending_slot);
    par_print_pstyle_final_summary(workers, nw, W, parallel_pstyle, 0);
    printf("\n");
    printf("Passed: %s%d%s Failed: %s%d%s", ANSI_YELLOW, passed, ANSI_RESET, ANSI_YELLOW, failed,
           ANSI_RESET);
    if (skipped > 0) {
        printf(" Skipped: %s%d%s", ANSI_YELLOW, skipped, ANSI_RESET);
    }
    printf(" Total: %s%d%s\n", ANSI_YELLOW, passed + failed + skipped, ANSI_RESET);
    flat_time_print_tests_footer(flat_time_monotonic_ms() - session_t0);
    if (!each) {
        par_fail_list_print(fail_list, fail_list_count);
        par_skip_list_print(skip_list, skip_list_count);
    }
    par_fail_list_free(fail_list);
    par_skip_list_free(skip_list);

    if (any_child_fail || failed > 0) {
        return 1;
    }
    return 0;
}

int run_tests_parallel_fill_run(const char *repo, FlatCase *cases, int ncases,
                                const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                                const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                                int show_suites, int parallel_pstyle, int progress_width, int use_flatl,
                                int show_time, int no_fb_cache, int no_cc_cache, int show_skips,
                                int color_enabled) {
    char suite_names[RUN_TESTS_MAX_SUITES][FLAT_CASE_SUITE_LEN];
    int nsuites;
    int ncases_sel;
    FillSuite *fill_suites = NULL;
    int W;
    int suite_q = 0;
    WorkerProc workers[RUN_TESTS_MAX_WORKERS];
    int nw = 0;
    int active_workers = 0;
    ParProgress prog = {0};
    double session_t0;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    int any_child_fail = 0;
    ParFailEntry *fail_list = NULL;
    int fail_list_count = 0;
    int fail_list_cap = 0;
    ParSkipEntry *skip_list = NULL;
    int skip_list_count = 0;
    int skip_list_cap = 0;
    int i;
    struct sigaction ignore_sigpipe;
    struct sigaction old_sigpipe;
    int sigpipe_changed = 0;

    g_color = color_enabled;

    ncases_sel = run_tests_count_filtered(cases, ncases, filters, exclude, categ, NULL);
    if (ncases_sel < 2) {
        fprintf(stderr, "run_tests: -p with --pfill requires at least 2 cases in the selection\n");
        return 2;
    }
    if (parallel_jobs < RUN_TESTS_PARALLEL_MIN || parallel_jobs > RUN_TESTS_PARALLEL_MAX) {
        fprintf(stderr, "run_tests: -p requires %d–%d (omit -p for serial)\n",
                RUN_TESTS_PARALLEL_MIN, RUN_TESTS_PARALLEL_MAX);
        return 2;
    }

    nsuites = run_tests_collect_suites(cases, ncases, filters, exclude, categ, suite_names,
                                       RUN_TESTS_MAX_SUITES);
    if (nsuites <= 0) {
        fprintf(stderr, "run_tests: (no cases match filters)\n");
        return 2;
    }
    if (fill_suites_build(cases, ncases, filters, exclude, categ, suite_names, nsuites,
                          &fill_suites) != 0) {
        return 1;
    }

    W = parallel_jobs;
    if (W > ncases_sel) {
        W = ncases_sel;
    }

    prog.total = ncases_sel;
    prog.width = progress_width > 0 ? progress_width : 40;

    memset(workers, 0, sizeof workers);
    session_t0 = flat_time_monotonic_ms();

    fflush(stdout);
    fflush(stderr);

    printf("[%d/%d children]\n", W, parallel_jobs);
    for (i = 0; i < W; i++) {
        int assign_pipe[2];
        int evt_pipe[2];
        pid_t pid;
        WorkerProc *w = &workers[nw];

        if (pipe(assign_pipe) != 0 || pipe(evt_pipe) != 0) {
            fill_suites_free(fill_suites, nsuites);
            return 1;
        }
        pid = fork();
        if (pid < 0) {
            fill_suites_free(fill_suites, nsuites);
            return 1;
        }
        if (pid == 0) {
            int wi;
            int devnull;
            if (set_cloexec(assign_pipe[0]) != 0 || set_cloexec(evt_pipe[1]) != 0) {
                _exit(125);
            }
            devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                close(devnull);
            }
            close(assign_pipe[1]);
            close(evt_pipe[0]);
            for (wi = 0; wi < nw; wi++) {
                close(workers[wi].assign_wr);
                close(workers[wi].evt_rd);
            }
            exit(run_tests_fill_worker_main(repo, cases, ncases, filters, exclude, categ, i + 1, W,
                                            assign_pipe[0], evt_pipe[1], use_flatl, show_time,
                                            no_fb_cache, no_cc_cache));
        }
        w->pid = pid;
        w->slot = i + 1;
        w->assign_wr = assign_pipe[1];
        w->evt_rd = evt_pipe[0];
        w->active = 1;
        w->fill_owned_si = -1;
        w->fill_stopping = 0;
        w->fill_waiting = 0;
        w->fill_inflight = 0;
        w->fill_inflight_id = 0;
        w->fill_inflight_suite[0] = '\0';
        w->cur_suite[0] = '\0';
        close(assign_pipe[0]);
        close(evt_pipe[1]);
        if (suite_q < nsuites) {
            int si = suite_q++;
            w->fill_owned_si = si;
            snprintf(w->cur_suite, sizeof w->cur_suite, "%s", fill_suites[si].suite);
            printf("-%d/%d: %s (start)\n", w->slot, W, fill_suites[si].suite);
        }
        nw++;
        active_workers++;
    }
    printf("===\n");
    fflush(stdout);

    memset(&ignore_sigpipe, 0, sizeof ignore_sigpipe);
    ignore_sigpipe.sa_handler = SIG_IGN;
    sigemptyset(&ignore_sigpipe.sa_mask);
    if (sigaction(SIGPIPE, &ignore_sigpipe, &old_sigpipe) == 0) {
        sigpipe_changed = 1;
    }

    {
        double pstyle_tick_next_ms = session_t0 + PAR_PSTYLE3_INTERVAL_MS;

        while (active_workers > 0) {
            struct pollfd pfds[RUN_TESTS_MAX_WORKERS];
            int nfds = 0;
            int pi;
            char line[RUN_TESTS_EVT_LINE];

            for (i = 0; i < nw; i++) {
                if (!workers[i].active) {
                    continue;
                }
                pfds[nfds].fd = workers[i].evt_rd;
                pfds[nfds].events = POLLIN;
                pfds[nfds].revents = 0;
                nfds++;
            }
            if (nfds == 0) {
                break;
            }
            pi = poll(pfds, (nfds_t)nfds,
                      par_pstyle_poll_timeout_ms(parallel_pstyle, pstyle_tick_next_ms));
            if (pi < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (pi == 0 && (parallel_pstyle == 3 || parallel_pstyle == 4)) {
                double now = flat_time_monotonic_ms();

                if (now >= pstyle_tick_next_ms) {
                    par_pstyle_periodic_snapshot(&prog, workers, nw, W, 1, parallel_pstyle);
                    pstyle_tick_next_ms += PAR_PSTYLE3_INTERVAL_MS;
                }
                continue;
            }
            for (pi = 0; pi < nfds; pi++) {
                WorkerProc *w = NULL;
                int widx;
                ssize_t ln;
                int dot_alt;
                int stole;

                if (!(pfds[pi].revents & POLLIN)) {
                    if (pfds[pi].revents & (POLLHUP | POLLERR)) {
                        for (widx = 0; widx < nw; widx++) {
                            if (workers[widx].evt_rd == pfds[pi].fd) {
                                w = &workers[widx];
                                break;
                            }
                        }
                        if (w) {
                            fill_worker_reap(w, cases, ncases, verbose, &prog,
                                             (w->slot % 2) == 0, &failed, &any_child_fail,
                                             &fail_list, &fail_list_count, &fail_list_cap,
                                             &active_workers);
                            for (widx = 0; widx < nw; widx++) {
                                WorkerProc *idle = &workers[widx];
                                int idle_stole = 0;
                                if (!idle->active || !idle->fill_waiting) {
                                    continue;
                                }
                                idle->fill_waiting = 0;
                                if (fill_dispatch_work(idle, W, fill_suites, nsuites, &suite_q,
                                                       &prog, active_workers, show_suites,
                                                       parallel_pstyle, &idle_stole) != 0) {
                                    any_child_fail = 1;
                                }
                            }
                        }
                    }
                    continue;
                }
                for (widx = 0; widx < nw; widx++) {
                    if (workers[widx].evt_rd == pfds[pi].fd) {
                        w = &workers[widx];
                        break;
                    }
                }
                if (!w) {
                    continue;
                }
                dot_alt = (w->slot % 2) == 0;
                ln = read_evt_line(w->evt_rd, line, sizeof line);
                if (ln <= 0) {
                    fill_worker_reap(w, cases, ncases, verbose, &prog, dot_alt, &failed,
                                     &any_child_fail, &fail_list, &fail_list_count, &fail_list_cap,
                                     &active_workers);
                    for (widx = 0; widx < nw; widx++) {
                        WorkerProc *idle = &workers[widx];
                        int idle_stole = 0;
                        if (!idle->active || !idle->fill_waiting) {
                            continue;
                        }
                        idle->fill_waiting = 0;
                        if (fill_dispatch_work(idle, W, fill_suites, nsuites, &suite_q, &prog,
                                               active_workers, show_suites, parallel_pstyle,
                                               &idle_stole) != 0) {
                            any_child_fail = 1;
                        }
                    }
                    continue;
                }
                dot_alt = (w->slot % 2) == 0;
                if (strcmp(line, "ready") == 0) {
                    w->fill_waiting = 0;
                    if (fill_dispatch_work(w, W, fill_suites, nsuites, &suite_q, &prog,
                                           active_workers, show_suites, parallel_pstyle,
                                           &stole) != 0) {
                        any_child_fail = 1;
                    }
                    (void)stole;
                } else if (strncmp(line, "fail\t", 5) == 0) {
                    char suite[FLAT_CASE_SUITE_LEN];
                    int id;
                    char msg[512];
                    if (sscanf(line + 5, "%63[^\t]\t%d\t%511[^\n]", suite, &id, msg) >= 3) {
                        if (verbose) {
                            par_progress_finish_line(&prog);
                            printf("  FAIL %s#%d\n    %s\n", suite, id, msg);
                            fflush(stdout);
                        }
                    }
                } else if (strncmp(line, "done\t", 5) == 0) {
                    char suite[FLAT_CASE_SUITE_LEN];
                    char status[16];
                    int id;

                    if (sscanf(line + 5, "%63[^\t]\t%15[^\t]\t%d", suite, status, &id) >= 2) {
                        if (w->fill_inflight && w->fill_inflight_id == id &&
                            strcmp(w->fill_inflight_suite, suite) == 0) {
                            w->fill_inflight = 0;
                            w->fill_inflight_suite[0] = '\0';
                        }
                        par_progress_dot(&prog, suite, status, dot_alt);
                        if (strcmp(status, "ok") == 0) {
                            passed++;
                        } else if (strcmp(status, "fail") == 0) {
                            const FlatCase *fc;
                            failed++;
                            fc = parallel_find_case(cases, ncases, suite, id);
                            if (fc) {
                                (void)par_fail_list_push(&fail_list, &fail_list_count,
                                                         &fail_list_cap, fc);
                            }
                        } else if (strcmp(status, "skip") == 0) {
                            skipped++;
                            par_note_done_skip(show_skips, &skip_list, &skip_list_count, &skip_list_cap,
                                               cases, ncases, suite, id, line);
                        }

                        /* A completed case may make an unclaimed suite case stealable.
                         * Wake only workers that are actually blocked waiting for work. */
                        for (widx = 0; widx < nw; widx++) {
                            WorkerProc *idle = &workers[widx];
                            int idle_stole = 0;
                            if (!idle->active || !idle->fill_waiting) {
                                continue;
                            }
                            idle->fill_waiting = 0;
                            if (fill_dispatch_work(idle, W, fill_suites, nsuites, &suite_q, &prog,
                                                   active_workers, show_suites, parallel_pstyle,
                                                   &idle_stole) != 0) {
                                any_child_fail = 1;
                            }
                        }
                    }
                }
            }
        }
    }

    if (sigpipe_changed) {
        (void)sigaction(SIGPIPE, &old_sigpipe, NULL);
    }

    fill_suites_free(fill_suites, nsuites);
    par_progress_finish_line(&prog);
    par_pending_flush(&prog.pending_slot);
    par_pending_free(&prog.pending_slot);
    par_print_pstyle_final_summary(workers, nw, W, parallel_pstyle, 1);
    printf("\n");
    printf("Passed: %s%d%s Failed: %s%d%s", ANSI_YELLOW, passed, ANSI_RESET, ANSI_YELLOW, failed,
           ANSI_RESET);
    if (skipped > 0) {
        printf(" Skipped: %s%d%s", ANSI_YELLOW, skipped, ANSI_RESET);
    }
    printf(" Total: %s%d%s\n", ANSI_YELLOW, passed + failed + skipped, ANSI_RESET);
    flat_time_print_tests_footer(flat_time_monotonic_ms() - session_t0);
    par_fail_list_print(fail_list, fail_list_count);
    par_skip_list_print(skip_list, skip_list_count);
    par_fail_list_free(fail_list);
    par_skip_list_free(skip_list);

    if (any_child_fail || failed > 0) {
        return 1;
    }
    return 0;
}

#else

int run_tests_parallel_available(void) {
    return 0;
}

int run_tests_parallel_run(const char *repo, FlatCase *cases, int ncases,
                           const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                           const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                           int each, int show_suites, int parallel_pstyle, int progress_width,
                           int use_flatl, int show_time, int no_fb_cache, int no_cc_cache,
                           int show_skips, int color_enabled) {
    (void)show_suites;
    (void)parallel_pstyle;
    (void)show_skips;
    (void)repo;
    (void)cases;
    (void)ncases;
    (void)filters;
    (void)exclude;
    (void)categ;
    (void)parallel_jobs;
    (void)verbose;
    (void)each;
    (void)progress_width;
    (void)use_flatl;
    (void)show_time;
    (void)no_fb_cache;
    (void)no_cc_cache;
    (void)color_enabled;
    return 2;
}

int run_tests_worker_main(const char *repo, FlatCase *cases, int ncases,
                          const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                          const RunTestsCategFilter *categ, int slot, int wtotal, int assign_fd,
                          int evt_fd, int verbose, int each, int use_flatl, int show_time,
                          int no_fb_cache, int no_cc_cache) {
    (void)repo;
    (void)cases;
    (void)ncases;
    (void)filters;
    (void)exclude;
    (void)categ;
    (void)slot;
    (void)wtotal;
    (void)assign_fd;
    (void)evt_fd;
    (void)verbose;
    (void)each;
    (void)use_flatl;
    (void)show_time;
    (void)no_fb_cache;
    (void)no_cc_cache;
    return 1;
}

int run_tests_parallel_fill_run(const char *repo, FlatCase *cases, int ncases,
                                const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                                const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                                int show_suites, int parallel_pstyle, int progress_width, int use_flatl,
                                int show_time, int no_fb_cache, int no_cc_cache, int show_skips,
                                int color_enabled) {
    (void)repo;
    (void)cases;
    (void)ncases;
    (void)filters;
    (void)exclude;
    (void)categ;
    (void)parallel_jobs;
    (void)verbose;
    (void)show_suites;
    (void)parallel_pstyle;
    (void)show_skips;
    (void)progress_width;
    (void)use_flatl;
    (void)show_time;
    (void)no_fb_cache;
    (void)no_cc_cache;
    (void)color_enabled;
    return 2;
}

int run_tests_fill_worker_main(const char *repo, FlatCase *cases, int ncases,
                               const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                               const RunTestsCategFilter *categ, int slot, int wtotal, int assign_fd,
                               int evt_fd, int use_flatl, int show_time, int no_fb_cache,
                               int no_cc_cache) {
    (void)repo;
    (void)cases;
    (void)ncases;
    (void)filters;
    (void)exclude;
    (void)categ;
    (void)slot;
    (void)wtotal;
    (void)assign_fd;
    (void)evt_fd;
    (void)use_flatl;
    (void)show_time;
    (void)no_fb_cache;
    (void)no_cc_cache;
    return 1;
}

#endif