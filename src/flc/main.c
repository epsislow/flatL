#include "fgir.h"
#include "flat.h"
#include "flat_disasm.h"
#include "flat_link.h"
#include "flat_native_mods.h"
#include "flat_port.h"
#include "flat_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FLC_MAX_INPUTS 8192

static void print_version(void) {
    printf("flc %s (flatL compiler)\n", FLAT_TOOLCHAIN_VERSION);
}

static int usage(const char *prog) {
    fprintf(stderr, "Usage: %s --version\n", prog);
    fprintf(stderr, "       %s --mods\n", prog);
    fprintf(stderr, "       %s --dump-ir program.fl\n", prog);
    fprintf(stderr, "       %s --dump-bc [options] program.fl\n", prog);
    fprintf(stderr,
            "       %s [-v|--verbose] [--time] [--check] [--each] [-o out.fb] [--dump-bc] program.fl ...\n",
            prog);
    fprintf(stderr, "\n  --check       full compile validation; no .fb output (-o ignored); multiple .fl OK\n");
    fprintf(stderr, "  --each        with --check: verify every file (default: fail-fast)\n");
    fprintf(stderr, "  --dump-bc     bytecode disassembly to stdout (fbdump options allowed)\n");
    fprintf(stderr, "  --mods        list native modules built into this binary (one per line)\n");
    fprintf(stderr, "  --time        print phase timings on stderr (flc: time_ms …)\n");
    fprintf(stderr, "  FLAT_TIME=1   same as --time when flag omitted\n");
    return 2;
}

static int path_is_fl_source(const char *path) {
    size_t n;

    if (!path) {
        return 0;
    }
    n = strlen(path);
    return n >= 3 && strcmp(path + n - 3, ".fl") == 0;
}

static void flc_print_time(double link_ms, double compile_ms, int units, int fmod, double total_ms) {
    char body[512];

    flat_time_line_begin(body, sizeof body);
    flat_time_append_field(body, sizeof body, "link", link_ms);
    flat_time_append_field(body, sizeof body, "compile", compile_ms);
    flat_time_append_field(body, sizeof body, "total", total_ms);
    flat_time_append_int_field(body, sizeof body, "units", units);
    flat_time_append_int_field(body, sizeof body, "fmod", fmod);
    flat_time_fprintf_time_ms("flc", body);
}

static void flc_print_time_entry(const char *entry, int batch, double link_ms, double compile_ms,
                                 int units, int fmod, double total_ms) {
    char body[512];
    char prefix[FLAT_PORT_PATH_MAX + 8];

    flat_time_line_begin(body, sizeof body);
    flat_time_append_field(body, sizeof body, "link", link_ms);
    flat_time_append_field(body, sizeof body, "compile", compile_ms);
    flat_time_append_field(body, sizeof body, "total", total_ms);
    flat_time_append_int_field(body, sizeof body, "units", units);
    flat_time_append_int_field(body, sizeof body, "fmod", fmod);
    if (batch && entry && entry[0]) {
        snprintf(prefix, sizeof prefix, "flc: %s", entry);
        flat_time_fprintf_time_ms(prefix, body);
    } else {
        flc_print_time(link_ms, compile_ms, units, fmod, total_ms);
    }
}

static void flc_emit_line(const char *entry, int batch, const char *msg) {
    if (batch && entry && entry[0]) {
        fprintf(stderr, "flc: %s: %s\n", entry, msg);
    } else {
        fprintf(stderr, "flc: %s\n", msg);
    }
}

static void flc_emit_compile_error(const char *entry, int batch, const char *msg) {
    if (batch && entry && entry[0]) {
        fprintf(stderr, "flc: %s: compile error: %s\n", entry, msg);
    } else {
        fprintf(stderr, "flc: compile error: %s\n", msg);
    }
}

static void flc_emit_check_ok(int verbose, const char *entry, int batch) {
    if (!verbose) {
        return;
    }
    if (batch && entry && entry[0]) {
        fprintf(stderr, "flc: %s: check OK\n", entry);
    } else {
        fprintf(stderr, "flc: check OK\n");
    }
}

static int flc_check_one(FgirProgram *prog, const char *entry, int batch, FlatLinkOptions *link_opts,
                         int report_time, char *err, size_t err_size) {
    char tmp_fb[FLAT_PORT_PATH_MAX];
    FlatLinkReport link_report = {0};
    double t0 = 0.0;
    double t_link = 0.0;
    double t_end = 0.0;

    if (!path_is_fl_source(entry)) {
        snprintf(err, err_size, "expected a .fl source file");
        flc_emit_line(entry, batch, err);
        return 1;
    }

    flat_fgir_free(prog);
    link_opts->verbose_entry = (batch && entry[0]) ? entry : NULL;
    link_opts->verbose_prefix = NULL;

    if (report_time) {
        t0 = flat_time_monotonic_ms();
    }
    if (flat_link_program(entry, link_opts, prog, &link_report, err, err_size) != 0) {
        flc_emit_line(entry, batch, err);
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time_entry(entry, batch, t_end - t0, 0.0, 0, 0, t_end - t0);
        }
        return 1;
    }
    if (report_time) {
        t_link = flat_time_monotonic_ms();
    }

    if (flat_port_make_temp_fb_path(tmp_fb, sizeof tmp_fb, NULL) != 0) {
        flc_emit_line(entry, batch, "cannot create temp .fb path");
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time_entry(entry, batch, t_link - t0, 0.0, link_report.units,
                                 link_report.fmod, t_end - t0);
        }
        return 1;
    }

    if (flat_compile_fgir(prog, tmp_fb, err, err_size) != 0) {
        flc_emit_compile_error(entry, batch, err);
        unlink(tmp_fb);
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time_entry(entry, batch, t_link - t0, t_end - t_link, link_report.units,
                                 link_report.fmod, t_end - t0);
        }
        return 1;
    }
    unlink(tmp_fb);

    flc_emit_check_ok(link_opts->verbose, entry, batch);
    if (report_time) {
        t_end = flat_time_monotonic_ms();
        flc_print_time_entry(entry, batch, t_link - t0, t_end - t_link, link_report.units,
                             link_report.fmod, t_end - t0);
    }
    return 0;
}

int main(int argc, char **argv) {
    FgirProgram *prog;
    char err[512] = {0};
    const char *inputs[FLC_MAX_INPUTS];
    int ninputs = 0;
    const char *in_path = NULL;
    const char *out_path = NULL;
    int dump_ir = 0;
    int dump_bc = 0;
    int check_mode = 0;
    int check_each = 0;
    int report_time = 0;
    int disasm_arg_start = 0;
    FlatDisasmOpts disasm_opts;
    FlatLinkOptions link_opts = {0};
    FlatLinkReport link_report = {0};
    int i;
    int rc = 0;
    double t0 = 0.0;
    double t_link = 0.0;
    double t_compile = 0.0;
    double t_end = 0.0;

    report_time = flat_time_env_enabled();

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-V") == 0) {
            print_version();
            return 0;
        }
        if (strcmp(argv[i], "--mods") == 0) {
            flat_native_mods_print(stdout);
            return 0;
        }
    }

    prog = calloc(1, sizeof(FgirProgram));
    if (!prog) {
        fprintf(stderr, "flc: out of memory\n");
        return 1;
    }
    flat_disasm_opts_init(&disasm_opts);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dump-ir") == 0) {
            dump_ir = 1;
            continue;
        }
        if (strcmp(argv[i], "--dump-bc") == 0) {
            dump_bc = 1;
            disasm_arg_start = i + 1;
            continue;
        }
        if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) {
            link_opts.verbose = 1;
            continue;
        }
        if (strcmp(argv[i], "--time") == 0) {
            report_time = 1;
            continue;
        }
        if (strcmp(argv[i], "--check") == 0) {
            check_mode = 1;
            continue;
        }
        if (strcmp(argv[i], "--each") == 0) {
            check_each = 1;
            continue;
        }
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--summary") == 0 || strcmp(argv[i], "--sections-only") == 0 ||
            strcmp(argv[i], "--no-ffun") == 0 || strcmp(argv[i], "--no-natives") == 0) {
            continue;
        }
        if (strcmp(argv[i], "--block") == 0) {
            if (i + 1 < argc) {
                i++;
            }
            continue;
        }
        if (argv[i][0] == '-') {
            if (dump_bc) {
                continue;
            }
            rc = usage(argv[0]);
            goto done;
        }
        if (ninputs >= FLC_MAX_INPUTS) {
            fprintf(stderr, "flc: too many input files\n");
            rc = 2;
            goto done;
        }
        inputs[ninputs++] = argv[i];
    }

    if (dump_bc && disasm_arg_start > 0) {
        const char *parsed_in = NULL;
        int dpr = flat_disasm_parse_args(argc, argv, disasm_arg_start, &disasm_opts, &parsed_in);
        if (dpr == 1) {
            rc = flat_disasm_usage_fbdump(argv[0]);
            goto done;
        }
        if (parsed_in) {
            if (ninputs > 0 && strcmp(inputs[0], parsed_in) != 0) {
                fprintf(stderr, "flc: ambiguous input path\n");
                rc = 2;
                goto done;
            }
            if (ninputs == 0) {
                inputs[ninputs++] = parsed_in;
            }
        }
    }

    if (ninputs == 0) {
        rc = usage(argv[0]);
        goto done;
    }

    in_path = inputs[0];

    if (ninputs > 1 && !check_mode) {
        fprintf(stderr, "flc: multiple input files require --check\n");
        rc = 2;
        goto done;
    }
    if (ninputs > 1 && (dump_ir || dump_bc)) {
        fprintf(stderr, "flc: only one input file allowed\n");
        rc = 2;
        goto done;
    }

    if (dump_ir && dump_bc) {
        fprintf(stderr, "flc: --dump-ir and --dump-bc are mutually exclusive\n");
        rc = 2;
        goto done;
    }
    if (check_mode && dump_ir) {
        fprintf(stderr, "flc: --check and --dump-ir are mutually exclusive\n");
        rc = 2;
        goto done;
    }
    if (check_mode && dump_bc) {
        fprintf(stderr, "flc: --check and --dump-bc are mutually exclusive\n");
        rc = 2;
        goto done;
    }
    if (check_each && !check_mode) {
        fprintf(stderr, "flc: --each requires --check\n");
        rc = 2;
        goto done;
    }

    if (check_mode) {
        int batch = ninputs > 1;
        int failed = 0;

        for (i = 0; i < ninputs; i++) {
            if (flc_check_one(prog, inputs[i], batch, &link_opts, report_time, err, sizeof err) != 0) {
                failed++;
                if (!check_each) {
                    rc = 1;
                    goto done;
                }
            }
        }
        if (failed > 0) {
            rc = 1;
            if (check_each && link_opts.verbose) {
                fprintf(stderr, "flc: check failed %d of %d\n", failed, ninputs);
            }
        } else {
            rc = 0;
        }
        goto done;
    }

    if (report_time) {
        t0 = flat_time_monotonic_ms();
    }

    link_opts.verbose_entry = NULL;
    link_opts.verbose_prefix = NULL;
    if (flat_link_program(in_path, &link_opts, prog, &link_report, err, sizeof err) != 0) {
        fprintf(stderr, "flc: %s\n", err);
        rc = 1;
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time(t_end - t0, 0.0, 0, 0, t_end - t0);
        }
        goto done;
    }
    if (report_time) {
        t_link = flat_time_monotonic_ms();
    }

    if (dump_ir) {
        flat_fgir_dump(prog, stdout);
        rc = 0;
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time(t_link - t0, 0.0, link_report.units, link_report.fmod, t_end - t0);
        }
        goto done;
    }

    if (!dump_bc && !out_path) {
        fprintf(stderr, "flc: missing -o out.fb\n");
        rc = 1;
        if (report_time) {
            t_end = flat_time_monotonic_ms();
            flc_print_time(t_link - t0, 0.0, link_report.units, link_report.fmod, t_end - t0);
        }
        goto done;
    }

    {
        char tmp_fb[FLAT_PORT_PATH_MAX];
        const char *emit_path = out_path;
        int need_unlink = 0;

        if (dump_bc && !emit_path) {
            if (flat_port_make_temp_fb_path(tmp_fb, sizeof tmp_fb, NULL) != 0) {
                fprintf(stderr, "flc: cannot create temp .fb path\n");
                rc = 1;
                goto done;
            }
            emit_path = tmp_fb;
            need_unlink = 1;
        }

        if (flat_compile_fgir(prog, emit_path, err, sizeof err) != 0) {
            fprintf(stderr, "flc: compile error: %s\n", err);
            rc = 1;
            if (need_unlink) {
                unlink(emit_path);
            }
            if (report_time) {
                t_end = flat_time_monotonic_ms();
                flc_print_time(t_link - t0, t_end - t_link, link_report.units, link_report.fmod,
                               t_end - t0);
            }
            goto done;
        }

        if (dump_bc) {
            if (flat_disasm_file(emit_path, stdout, &disasm_opts) != 0) {
                rc = 1;
            } else {
                rc = 0;
            }
        }

        if (need_unlink) {
            unlink(emit_path);
        }
    }

    if (report_time) {
        t_compile = flat_time_monotonic_ms();
        t_end = t_compile;
        flc_print_time(t_link - t0, t_compile - t_link, link_report.units, link_report.fmod,
                       t_end - t0);
    }
done:
    flat_fgir_free(prog);
    free(prog);
    return rc;
}