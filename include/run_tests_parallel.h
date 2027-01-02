#ifndef RUN_TESTS_PARALLEL_H
#define RUN_TESTS_PARALLEL_H

#include "casefile.h"
#include "run_tests_shared.h"

int run_tests_parallel_available(void);

int run_tests_parallel_run(const char *repo, FlatCase *cases, int ncases,
                           const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                           const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                           int each, int show_suites, int parallel_pstyle, int progress_width,
                           int use_flatl, int show_time, int no_fb_cache, int no_cc_cache,
                           int show_skips, int color_enabled);

int run_tests_parallel_fill_run(const char *repo, FlatCase *cases, int ncases,
                                const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                                const RunTestsCategFilter *categ, int parallel_jobs, int verbose,
                                int show_suites, int parallel_pstyle, int progress_width, int use_flatl,
                                int show_time, int no_fb_cache, int no_cc_cache, int show_skips,
                                int color_enabled);

int run_tests_fill_worker_main(const char *repo, FlatCase *cases, int ncases,
                               const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                               const RunTestsCategFilter *categ, int slot, int wtotal, int assign_fd,
                               int evt_fd, int use_flatl, int show_time, int no_fb_cache,
                               int no_cc_cache);

int run_tests_worker_main(const char *repo, FlatCase *cases, int ncases,
                          const RunTestsFilterList *filters, const RunTestsFilterList *exclude,
                          const RunTestsCategFilter *categ,
                          int slot, int wtotal, int assign_fd, int evt_fd, int verbose, int each,
                          int use_flatl, int show_time, int no_fb_cache, int no_cc_cache);

#endif