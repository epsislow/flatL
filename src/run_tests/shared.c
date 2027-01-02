#include "run_tests_shared.h"

#include "flat_str.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_positive_int(const char *s, int fallback) {
    char *end;
    long v;

    if (!s || !*s) {
        return fallback;
    }
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v <= 0) {
        return fallback;
    }
    return (int)v;
}

static int parse_id_spec(const char *spec, int **out_ids, int *out_count) {
    char buf[256];
    char *bp;
    char *tok;
    int cap = 0;
    int count = 0;
    int *ids = NULL;

    snprintf(buf, sizeof buf, "%s", spec);
    bp = buf;
    while ((tok = flat_str_next(&bp, ',')) != NULL) {
        tok = flat_str_trim(tok);
        if (*tok == '\0') {
            continue;
        }
        {
            char *dash = strchr(tok, '-');
            if (dash) {
                int a = atoi(tok);
                int b = atoi(dash + 1);
                int i;
                if (a > b) {
                    int t = a;
                    a = b;
                    b = t;
                }
                for (i = a; i <= b; i++) {
                    if (count >= cap) {
                        cap = cap ? cap * 2 : 8;
                        ids = realloc(ids, (size_t)cap * sizeof(int));
                    }
                    ids[count++] = i;
                }
            } else {
                if (count >= cap) {
                    cap = cap ? cap * 2 : 8;
                    ids = realloc(ids, (size_t)cap * sizeof(int));
                }
                ids[count++] = atoi(tok);
            }
        }
    }
    *out_ids = ids;
    *out_count = count;
    return count > 0 ? 0 : -1;
}

static int filter_push(RunTestsFilterList *fl, const char *suite, const char *spec) {
    RunTestsSuiteFilter *sf;

    if (fl->count >= fl->cap) {
        int n = fl->cap ? fl->cap * 2 : 4;
        RunTestsSuiteFilter *p = realloc(fl->items, (size_t)n * sizeof(RunTestsSuiteFilter));
        if (!p) {
            return -1;
        }
        fl->items = p;
        fl->cap = n;
    }
    sf = &fl->items[fl->count++];
    memset(sf, 0, sizeof *sf);
    snprintf(sf->suite, sizeof sf->suite, "%s", suite);
    if (spec == NULL || spec[0] == '\0' || strcmp(spec, "*") == 0) {
        sf->all_ids = 1;
        return 0;
    }
    return parse_id_spec(spec, &sf->ids, &sf->id_count);
}

void run_tests_categ_filter_init_default(RunTestsCategFilter *cf) {
    memset(cf, 0, sizeof *cf);
    snprintf(cf->tags[0], sizeof cf->tags[0], "%s", FLAT_CASE_CATEG_DEFAULT);
    cf->count = 1;
}

static int categ_filter_add(RunTestsCategFilter *cf, const char *tag) {
    int i;

    if (!cf || !tag || tag[0] == '\0') {
        return -1;
    }
    if (strlen(tag) >= FLAT_CASE_CATEG_LEN) {
        return -1;
    }
    for (i = 0; i < cf->count; i++) {
        if (strcmp(cf->tags[i], tag) == 0) {
            return 0;
        }
    }
    if (cf->count >= 16) {
        return -1;
    }
    snprintf(cf->tags[cf->count], sizeof cf->tags[cf->count], "%s", tag);
    cf->count++;
    return 0;
}

static int categ_filter_parse_spec(RunTestsCategFilter *cf, const char *spec) {
    char buf[256];
    char *bp;
    char *tok;

    if (!cf || !spec) {
        return -1;
    }
    memset(cf, 0, sizeof *cf);
    cf->explicit_spec = 1;
    if (strcmp(spec, "all") == 0 || strcmp(spec, "*") == 0) {
        cf->all = 1;
        return 0;
    }
    snprintf(buf, sizeof buf, "%s", spec);
    bp = buf;
    while ((tok = flat_str_next(&bp, ',')) != NULL) {
        tok = flat_str_trim(tok);
        if (*tok == '\0') {
            continue;
        }
        if (categ_filter_add(cf, tok) != 0) {
            return -1;
        }
    }
    return cf->count > 0 ? 0 : -1;
}

int run_tests_categ_match(const RunTestsCategFilter *cf, const FlatCase *c) {
    int i;
    const char *tag;

    if (!cf || !c) {
        return 0;
    }
    if (cf->all) {
        return 1;
    }
    tag = c->categ[0] ? c->categ : FLAT_CASE_CATEG_DEFAULT;
    for (i = 0; i < cf->count; i++) {
        if (strcmp(cf->tags[i], tag) == 0) {
            return 1;
        }
    }
    return 0;
}

int run_tests_filter_match(const RunTestsFilterList *fl, const FlatCase *c) {
    int i;

    if (!fl || fl->count == 0) {
        return 0;
    }
    for (i = 0; i < fl->count; i++) {
        const RunTestsSuiteFilter *sf = &fl->items[i];
        int j;

        if (strcmp(sf->suite, c->suite) != 0) {
            continue;
        }
        if (sf->all_ids) {
            return 1;
        }
        for (j = 0; j < sf->id_count; j++) {
            if (sf->ids[j] == c->id) {
                return 1;
            }
        }
    }
    return 0;
}

int run_tests_include_match(const RunTestsFilterList *fl, const FlatCase *c) {
    if (!fl || fl->count == 0) {
        return 1;
    }
    return run_tests_filter_match(fl, c);
}

int run_tests_exclude_match(const RunTestsFilterList *ex, const FlatCase *c) {
    if (!ex || ex->count == 0) {
        return 0;
    }
    return run_tests_filter_match(ex, c);
}

int run_tests_case_selected(const RunTestsFilterList *include, const RunTestsFilterList *exclude,
                            const RunTestsCategFilter *categ, const FlatCase *c) {
    if (!run_tests_categ_match(categ, c)) {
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

int run_tests_count_filtered(const FlatCase *cases, int ncases, const RunTestsFilterList *include,
                             const RunTestsFilterList *exclude, const RunTestsCategFilter *categ,
                             const char *suite_only) {
    int i;
    int n = 0;

    for (i = 0; i < ncases; i++) {
        if (!run_tests_case_selected(include, exclude, categ, &cases[i])) {
            continue;
        }
        if (suite_only && strcmp(cases[i].suite, suite_only) != 0) {
            continue;
        }
        n++;
    }
    return n;
}

void run_tests_filters_free(RunTestsFilterList *fl) {
    int i;
    for (i = 0; i < fl->count; i++) {
        free(fl->items[i].ids);
    }
    free(fl->items);
    memset(fl, 0, sizeof *fl);
}

int run_tests_collect_suites(const FlatCase *cases, int ncases, const RunTestsFilterList *include,
                             const RunTestsFilterList *exclude, const RunTestsCategFilter *categ,
                             char names[][FLAT_CASE_SUITE_LEN], int max_names) {
    int i;
    int n = 0;
    char prev[FLAT_CASE_SUITE_LEN] = "";

    prev[0] = '\0';
    for (i = 0; i < ncases; i++) {
        const FlatCase *c = &cases[i];
        if (!run_tests_case_selected(include, exclude, categ, c)) {
            continue;
        }
        if (strcmp(c->suite, prev) == 0) {
            continue;
        }
        if (n >= max_names) {
            return -1;
        }
        snprintf(names[n], FLAT_CASE_SUITE_LEN, "%s", c->suite);
        snprintf(prev, sizeof prev, "%s", c->suite);
        n++;
    }
    return n;
}

static int parse_parallel_value(const char *s, int *out) {
    int v = parse_positive_int(s, 0);
    if (v <= 0) {
        return -1;
    }
    *out = v;
    return 0;
}

static int filter_push_arg(RunTestsFilterList *fl, const char *arg) {
    const char *lb = strchr(arg, '[');

    if (!lb) {
        return filter_push(fl, arg, NULL);
    }
    {
        char suite[FLAT_CASE_SUITE_LEN];
        char spec[256];
        size_t n = (size_t)(lb - arg);
        const char *rb = strchr(lb, ']');

        if (!rb || n >= sizeof suite) {
            fprintf(stderr, "Invalid filter: %s\n", arg);
            return -1;
        }
        memcpy(suite, arg, n);
        suite[n] = '\0';
        snprintf(spec, sizeof spec, "%.*s", (int)(rb - lb - 1), lb + 1);
        if (filter_push(fl, suite, spec) != 0) {
            fprintf(stderr, "Invalid id spec in: %s\n", arg);
            return -1;
        }
    }
    return 0;
}

static int parse_parallel_pstyle(const char *s, int *out) {
    char *end;
    long v;

    if (!s || !*s) {
        return -1;
    }
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < 0 || v > 9) {
        fprintf(stderr, "run_tests: parallel output style must be a digit 0–9 (got \"%s\")\n", s);
        return -1;
    }
    if (v > RUN_TESTS_PARALLEL_PSTYLE_MAX) {
        fprintf(stderr,
                "run_tests: parallel output style %ld is not supported (use 0–%d)\n", v,
                RUN_TESTS_PARALLEL_PSTYLE_MAX);
        return -1;
    }
    *out = (int)v;
    return 0;
}

static int filter_push_tokens(RunTestsFilterList *fl, const char *value) {
    const char *p;

    if (!value) {
        return 0;
    }
    p = value;
    while (*p) {
        char tok[FLAT_CASE_SUITE_LEN + 64];
        size_t n = 0;

        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        while (p[n] && p[n] != ' ' && p[n] != '\t' && n + 1 < sizeof tok) {
            tok[n] = p[n];
            n++;
        }
        tok[n] = '\0';
        p += n;
        if (filter_push_arg(fl, tok) != 0) {
            return -1;
        }
    }
    return 0;
}

int run_tests_parse_args(int argc, char **argv, RunTestsFilterList *fl, RunTestsFilterList *exclude,
                         RunTestsCategFilter *categ, int *verbose, int *each, int *show_suites,
                         int *help, int *progress_width, int *use_flatl, int *show_time,
                         int *list_only, int *listcat_only, int *list_cases, int *no_fb_cache,
                         int *no_cc_cache, int *live_output, int *parallel_jobs, int *parallel_fill,
                         int *parallel_pstyle, int *show_skips, int *worker_mode, int *worker_fill_mode,
                         int *worker_slot, int *worker_wtotal, int *worker_assign_fd, int *worker_evt_fd) {
    int i;
    int exclude_mode = 0;
    int pstyle_seen = 0;

    *parallel_jobs = 0;
    *parallel_fill = 0;
    *parallel_pstyle = 0;
    *show_skips = 0;
    *worker_mode = 0;
    *worker_fill_mode = 0;
    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--run-tests-worker") == 0) {
            exclude_mode = 0;
            if (i + 4 >= argc) {
                fprintf(stderr, "run_tests: --run-tests-worker requires slot wtotal assign_fd evt_fd\n");
                return -1;
            }
            *worker_mode = 1;
            *worker_fill_mode = 0;
            *worker_slot = atoi(argv[++i]);
            *worker_wtotal = atoi(argv[++i]);
            *worker_assign_fd = atoi(argv[++i]);
            *worker_evt_fd = atoi(argv[++i]);
        } else if (strcmp(arg, "--run-tests-fill-worker") == 0) {
            exclude_mode = 0;
            if (i + 4 >= argc) {
                fprintf(stderr,
                        "run_tests: --run-tests-fill-worker requires slot wtotal assign_fd evt_fd\n");
                return -1;
            }
            *worker_mode = 1;
            *worker_fill_mode = 1;
            *worker_slot = atoi(argv[++i]);
            *worker_wtotal = atoi(argv[++i]);
            *worker_assign_fd = atoi(argv[++i]);
            *worker_evt_fd = atoi(argv[++i]);
        } else if (strcmp(arg, "--pfill") == 0 || strcmp(arg, "-f") == 0) {
            exclude_mode = 0;
            *parallel_fill = 1;
        } else if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            exclude_mode = 0;
            *help = 1;
        } else if (strcmp(arg, "--listcat") == 0) {
            exclude_mode = 0;
            *listcat_only = 1;
        } else if (strcmp(arg, "--list") == 0) {
            exclude_mode = 0;
            *list_only = 1;
        } else if (strcmp(arg, "--listcases") == 0) {
            exclude_mode = 0;
            *list_cases = 1;
        } else if (strcmp(arg, "-v") == 0 || strcmp(arg, "--verbose") == 0) {
            exclude_mode = 0;
            *verbose = 1;
        } else if (strcmp(arg, "-k") == 0 || strcmp(arg, "--show-skips") == 0) {
            exclude_mode = 0;
            *show_skips = 1;
        } else if (strcmp(arg, "-e") == 0 || strcmp(arg, "--each") == 0) {
            exclude_mode = 0;
            *each = 1;
        } else if (strcmp(arg, "-s") == 0 || strcmp(arg, "--suites") == 0) {
            exclude_mode = 0;
            *show_suites = 1;
        } else if (strcmp(arg, "-y") == 0) {
            exclude_mode = 0;
            fprintf(stderr, "run_tests: -y requires a digit 0–9 (e.g. -y0, -y1)\n");
            return -1;
        } else if (arg[0] == '-' && arg[1] == 'y' && arg[2] != '\0' &&
                   isdigit((unsigned char)arg[2])) {
            exclude_mode = 0;
            if (pstyle_seen) {
                fprintf(stderr, "run_tests: only one -yN or --pstyleN allowed per command\n");
                return -1;
            }
            if (parse_parallel_pstyle(arg + 2, parallel_pstyle) != 0) {
                return -1;
            }
            pstyle_seen = 1;
        } else if (strncmp(arg, "--pstyle", 8) == 0) {
            const char *rest = arg + 8;

            exclude_mode = 0;
            if (*rest == '=') {
                rest++;
            }
            if (*rest == '\0') {
                fprintf(stderr, "run_tests: %s requires a digit 0–9 (e.g. --pstyle1)\n", arg);
                return -1;
            }
            if (pstyle_seen) {
                fprintf(stderr, "run_tests: only one -yN or --pstyleN allowed per command\n");
                return -1;
            }
            if (parse_parallel_pstyle(rest, parallel_pstyle) != 0) {
                return -1;
            }
            pstyle_seen = 1;
        } else if (strcmp(arg, "-t") == 0 || strcmp(arg, "--time") == 0) {
            exclude_mode = 0;
            *show_time = 1;
        } else if (strcmp(arg, "-b") == 0) {
            exclude_mode = 0;
            *no_fb_cache = 1;
        } else if (strcmp(arg, "-c") == 0) {
            exclude_mode = 0;
            *no_cc_cache = 1;
        } else if (strcmp(arg, "-o") == 0 || strcmp(arg, "--outlive") == 0) {
            exclude_mode = 0;
            *live_output = 1;
        } else if (strcmp(arg, "--flatl") == 0) {
            exclude_mode = 0;
            *use_flatl = 1;
        } else if (strncmp(arg, "-x=", 3) == 0) {
            if (filter_push_tokens(exclude, arg + 3) != 0) {
                return -1;
            }
            exclude_mode = 1;
        } else if (strncmp(arg, "--exclude=", 10) == 0) {
            if (filter_push_tokens(exclude, arg + 10) != 0) {
                return -1;
            }
            exclude_mode = 1;
        } else if (strcmp(arg, "-x") == 0 || strcmp(arg, "--exclude") == 0) {
            exclude_mode = 1;
        } else if (strncmp(arg, "-p", 2) == 0 && arg[2] != '\0' && isdigit((unsigned char)arg[2])) {
            exclude_mode = 0;
            if (parse_parallel_value(arg + 2, parallel_jobs) != 0) {
                fprintf(stderr, "Invalid -p value: %s\n", arg + 2);
                return -1;
            }
        } else if (strcmp(arg, "-p") == 0 || strcmp(arg, "--parallel-suites") == 0) {
            exclude_mode = 0;
            if (i + 1 >= argc) {
                fprintf(stderr, "%s requires a number (%d–%d)\n", arg, RUN_TESTS_PARALLEL_MIN,
                        RUN_TESTS_PARALLEL_MAX);
                return -1;
            }
            if (parse_parallel_value(argv[++i], parallel_jobs) != 0) {
                fprintf(stderr, "Invalid parallel job count\n");
                return -1;
            }
        } else if (strncmp(arg, "--parallel-suites=", 18) == 0) {
            exclude_mode = 0;
            if (parse_parallel_value(arg + 18, parallel_jobs) != 0) {
                fprintf(stderr, "Invalid --parallel-suites value\n");
                return -1;
            }
        } else if (strcmp(arg, "-w") == 0 || strcmp(arg, "--progress-width") == 0) {
            exclude_mode = 0;
            if (i + 1 >= argc) {
                fprintf(stderr, "%s requires a number\n", arg);
                return -1;
            }
            *progress_width = parse_positive_int(argv[++i], *progress_width);
        } else if (strncmp(arg, "--progress-width=", 17) == 0) {
            exclude_mode = 0;
            *progress_width = parse_positive_int(arg + 17, *progress_width);
        } else if (strncmp(arg, "--categ=", 8) == 0) {
            exclude_mode = 0;
            if (categ_filter_parse_spec(categ, arg + 8) != 0) {
                fprintf(stderr, "Invalid --categ: %s\n", arg + 8);
                return -1;
            }
        } else if (arg[0] == '-' && arg[1] == 'w' && arg[2] != '\0' && isdigit((unsigned char)arg[2])) {
            exclude_mode = 0;
            *progress_width = parse_positive_int(arg + 2, *progress_width);
        } else {
            RunTestsFilterList *dest = exclude_mode ? exclude : fl;

            if (filter_push_arg(dest, arg) != 0) {
                return -1;
            }
        }
    }
    return 0;
}