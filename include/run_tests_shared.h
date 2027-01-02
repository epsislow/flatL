#ifndef RUN_TESTS_SHARED_H
#define RUN_TESTS_SHARED_H

#include "casefile.h"

#define RUN_TESTS_PARALLEL_MIN 2
#define RUN_TESTS_PARALLEL_MAX 16
/** Highest implemented parallel output style (`-yN` / `--pstyleN`); values above this are rejected. */
#define RUN_TESTS_PARALLEL_PSTYLE_MAX 4

typedef struct {
    char suite[FLAT_CASE_SUITE_LEN];
    int *ids;
    int id_count;
    int id_cap;
    int all_ids;
} RunTestsSuiteFilter;

typedef struct {
    RunTestsSuiteFilter *items;
    int count;
    int cap;
} RunTestsFilterList;

typedef struct {
    char tags[16][FLAT_CASE_CATEG_LEN];
    int count;
    int all;
    int explicit_spec;
} RunTestsCategFilter;

int run_tests_parse_args(int argc, char **argv, RunTestsFilterList *fl, RunTestsFilterList *exclude,
                         RunTestsCategFilter *categ, int *verbose, int *each, int *show_suites,
                         int *help, int *progress_width, int *use_flatl, int *show_time,
                         int *list_only, int *listcat_only, int *list_cases, int *no_fb_cache,
                         int *no_cc_cache, int *live_output, int *parallel_jobs, int *parallel_fill,
                         int *parallel_pstyle, int *show_skips, int *worker_mode, int *worker_fill_mode,
                         int *worker_slot, int *worker_wtotal, int *worker_assign_fd, int *worker_evt_fd);

void run_tests_categ_filter_init_default(RunTestsCategFilter *cf);
void run_tests_filters_free(RunTestsFilterList *fl);

int run_tests_categ_match(const RunTestsCategFilter *cf, const FlatCase *c);
int run_tests_filter_match(const RunTestsFilterList *fl, const FlatCase *c);
int run_tests_include_match(const RunTestsFilterList *fl, const FlatCase *c);
int run_tests_exclude_match(const RunTestsFilterList *ex, const FlatCase *c);
int run_tests_case_selected(const RunTestsFilterList *include, const RunTestsFilterList *exclude,
                            const RunTestsCategFilter *categ, const FlatCase *c);

int run_tests_count_filtered(const FlatCase *cases, int ncases, const RunTestsFilterList *include,
                             const RunTestsFilterList *exclude, const RunTestsCategFilter *categ,
                             const char *suite_only);

int run_tests_collect_suites(const FlatCase *cases, int ncases, const RunTestsFilterList *include,
                             const RunTestsFilterList *exclude, const RunTestsCategFilter *categ,
                             char names[][FLAT_CASE_SUITE_LEN], int max_names);

#endif