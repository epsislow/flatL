#include "fb_format.h"
#include "flat.h"
#include "flat_env.h"
#include "flat_path.h"
#include "flat_native_mods.h"
#include "flat_native_plugin.h"
#include "flat_time.h"
#include "flat_runtime_log.h"
#include "vm.h"
#include "flat_runtime.h"
#include "flat_port.h"
#if FLAT_WITH_MATH_GPU
#include "flat_math_gpu_runtime.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_version(void) {
    printf("flvm %s (flatL VM)\n", FLAT_TOOLCHAIN_VERSION);
}

static void flvm_print_gpu_flags(void) {
#if FLAT_WITH_MATH_GPU
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuDeviceInfo info;
    char error_text[256];
    if (flat_math_gpu_runtime_create(&runtime, &info, error_text,
                                     (uint32_t)sizeof(error_text)) == FLAT_MATH_GPU_OK) {
        puts("compute");
        /* Baseline shader paths (typed32 / reduction): always available when
         * a compute device is selected. This is not gated on shaderInt8. */
        puts("f32");
        puts("s8");
        puts("u8");
        puts("s32");
        puts("u32");
        if (info.shader_float64) {
            puts("f64");
        }
        if (info.shader_int16) {
            puts("s16");
            puts("u16");
        }
        if (info.shader_int64) {
            puts("s64");
            puts("u64");
        }
        flat_math_gpu_runtime_destroy(runtime);
    }
#endif
}

static int usage(const char *prog) {
    fprintf(stderr, "Usage: %s --version\n", prog);
    fprintf(stderr, "       %s --mods\n", prog);
    fprintf(stderr, "       %s --gpuflags\n", prog);
    fprintf(stderr,
            "       %s [--trace] [--trace-vars] [--max-steps N] [--time]\n"
            "           [--show-tasks-log] [--show-channel-log] [--log-buffer-size N]\n"
            "           [-r|--runtime] [-t|--threads N] [--env KEY=VAL]...\n"
            "           program.fb [-- arg...]\n",
            prog);
    fprintf(stderr, "\n  --trace       log each opcode to stderr\n");
    fprintf(stderr, "  --trace-vars  log opcode + variable snapshot to stderr\n");
    fprintf(stderr, "  --mods        list native modules built into this binary (one per line)\n");
    fprintf(stderr, "  --gpuflags    list Vulkan GPU capabilities available at runtime (one per line)\n");
    fprintf(stderr, "  --time        print load/run timings on stderr (flvm: time_ms …)\n");
    fprintf(stderr, "  --show-tasks-log    enable task runtime event output on stdout\n");
    fprintf(stderr, "  --show-channel-log  enable Channel event output on stdout\n");
    fprintf(stderr, "  --log-buffer-size N buffer log output up to N bytes (default: live)\n");
    fprintf(stderr, "  FLAT_TIME=1   same as --time when flag omitted\n");
    fprintf(stderr, "  --env KEY=VAL override / set env var for env.get / env.has (repeatable)\n");
    fprintf(stderr, "  --path-sep S  path separator override: / or \\ (file.sep / path.*)\n");
    fprintf(stderr, "  -- arg...     program argv for env.args / env.argc (after program.fb)\n");
    fprintf(stderr, "  --max-jumps N cap OP_JUMP count (default %u; 0 = default)\n",
            (unsigned)FLAT_VM_DEFAULT_MAX_JUMPS);
    fprintf(stderr, "  --no-jump-limit disable jump cap\n");
    fprintf(stderr, "  --max-steps N cap total opcode dispatches (0 = unlimited)\n");
    return 2;
}

static void flvm_print_time(double load_ms, double run_ms, int exit_code, double total_ms) {
    char body[256];

    flat_time_line_begin(body, sizeof body);
    flat_time_append_field(body, sizeof body, "load", load_ms);
    flat_time_append_field(body, sizeof body, "run", run_ms);
    flat_time_append_int_field(body, sizeof body, "exit", exit_code);
    flat_time_append_field(body, sizeof body, "total", total_ms);
    flat_time_fprintf_time_ms("flvm", body);
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatVmOptions opts = {0};
    const char *fb_path = NULL;
    int report_time = 0;
    int runtime_mode = 0;
    size_t thread_count = 0;
    uint32_t log_categories = 0;
    size_t log_buffer_size = 0;
    int log_buffer_size_set = 0;
    int rc;
    int i;
    double t0 = 0.0;
    double t_load = 0.0;
    double t_run = 0.0;

    /* Stdio mode is process configuration, not per-VM runtime state. */
    flat_port_stdio_setup();
    report_time = flat_time_env_enabled();

    flat_env_reset();
    flat_env_set_use_process(1);
    flat_path_sep_reset();

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-V") == 0) {
            print_version();
            return 0;
        }
        if (strcmp(argv[i], "--mods") == 0) {
            flat_native_mods_print(stdout);
            return 0;
        }
        if (strcmp(argv[i], "--gpuflags") == 0) {
            flvm_print_gpu_flags();
            return 0;
        }
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--runtime") == 0) {
            runtime_mode = 1;
            continue;
        }
        if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--threads") == 0) {
            char *end = NULL;
            unsigned long parsed;
            if (i + 1 >= argc || argv[i + 1][0] == '-') {
                fprintf(stderr, "flvm: %s requires a thread count (1..256)\n", argv[i]);
                return 2;
            }
            parsed = strtoul(argv[++i], &end, 10);
            if (!end || *end != '\0' || parsed == 0 || parsed > 256) {
                fprintf(stderr, "flvm: invalid thread count (expected 1..256)\n");
                return 2;
            }
            thread_count = (size_t)parsed;
            continue;
        }
        if (strcmp(argv[i], "--trace") == 0) {
            opts.trace = 1;
            continue;
        }
        if (strcmp(argv[i], "--trace-vars") == 0) {
            opts.trace = 1;
            opts.trace_vars = 1;
            continue;
        }
        if (strcmp(argv[i], "--time") == 0) {
            report_time = 1;
            continue;
        }
        if (strcmp(argv[i], "--show-tasks-log") == 0) {
            log_categories |= FLAT_RUNTIME_LOG_TASKS;
            continue;
        }
        if (strcmp(argv[i], "--show-channel-log") == 0) {
            log_categories |= FLAT_RUNTIME_LOG_CHANNELS;
            continue;
        }
        if (strcmp(argv[i], "--log-buffer-size") == 0) {
            char *end = NULL;
            unsigned long long parsed;
            if (i + 1 >= argc || argv[i + 1][0] == '-') return usage(argv[0]);
            parsed = strtoull(argv[++i], &end, 10);
            if (!end || *end != '\0' || parsed < 256u || parsed > (16u * 1024u * 1024u)) {
                fprintf(stderr, "flvm: invalid --log-buffer-size (expected 256..16777216 bytes)\n");
                return 2;
            }
            log_buffer_size = (size_t)parsed;
            log_buffer_size_set = 1;
            continue;
        }
        if (strcmp(argv[i], "--env") == 0) {
            if (i + 1 >= argc) {
                return usage(argv[0]);
            }
            if (flat_env_override_parse(argv[++i]) != 0) {
                fprintf(stderr, "flvm: invalid --env (expected KEY=VAL)\n");
                return 2;
            }
            continue;
        }
        if (strncmp(argv[i], "--path-sep=", 11) == 0) {
            if (flat_path_sep_set_str(argv[i] + 11) != 0) {
                fprintf(stderr, "flvm: invalid --path-sep (expected / or \\)\n");
                return 2;
            }
            continue;
        }
        if (strcmp(argv[i], "--path-sep") == 0) {
            if (i + 1 >= argc) {
                return usage(argv[0]);
            }
            if (flat_path_sep_set_str(argv[++i]) != 0) {
                fprintf(stderr, "flvm: invalid --path-sep (expected / or \\)\n");
                return 2;
            }
            continue;
        }
        if (strcmp(argv[i], "--max-steps") == 0) {
            if (i + 1 >= argc) {
                return usage(argv[0]);
            }
            opts.max_steps = (uint64_t)strtoull(argv[++i], NULL, 10);
            continue;
        }
        if (strcmp(argv[i], "--max-jumps") == 0) {
            if (i + 1 >= argc) {
                return usage(argv[0]);
            }
            opts.max_jumps = (uint64_t)strtoull(argv[++i], NULL, 10);
            continue;
        }
        if (strcmp(argv[i], "--no-jump-limit") == 0) {
            opts.no_jump_limit = 1;
            continue;
        }
        if (strcmp(argv[i], "--") == 0) {
            /* program args without a .fb yet — treat as usage error */
            return usage(argv[0]);
        }
        if (argv[i][0] == '-') {
            return usage(argv[0]);
        }
        fb_path = argv[i];
        /* Remaining: optional `--` then program args */
        i++;
        if (i < argc && strcmp(argv[i], "--") == 0) {
            i++;
        }
        for (; i < argc; i++) {
            if (flat_env_args_push(argv[i]) != 0) {
                fprintf(stderr, "flvm: too many program args (max %u)\n",
                        (unsigned)FLAT_ENV_MAX_ARGS);
                return 2;
            }
        }
        break;
    }
    if (!fb_path) {
        return usage(argv[0]);
    }
    if (thread_count != 0 && !runtime_mode) {
        fprintf(stderr, "flvm: --threads requires --runtime\n");
        return 2;
    }

    if (flat_runtime_log_configure(&(FlatRuntimeLogConfig){
            .categories = log_categories,
            .buffer_size = log_buffer_size_set ? log_buffer_size : 0u,
        }) != 0) {
        fprintf(stderr, "flvm: unable to initialize runtime log buffer\n");
        return 2;
    }

    flat_native_runtime_set_search_dir_from_argv0(argv[0]);

    if (report_time) {
        t0 = flat_time_monotonic_ms();
    }

    if (flat_fb_load_file(fb_path, &bc) != 0) {
        flat_runtime_log_shutdown();
        if (report_time) {
            double t_end = flat_time_monotonic_ms();
            flvm_print_time(0.0, 0.0, 1, t_end - t0);
        }
        return 1;
    }
    if (report_time) {
        t_load = flat_time_monotonic_ms();
    }

    if (thread_count != 0) {
        rc = flat_runtime_run_workers(&bc, &opts, thread_count, NULL);
    } else if (runtime_mode) {
        rc = flat_runtime_run_scheduled(&bc, &opts, NULL);
    } else {
        rc = flat_vm_run_opts(&bc, &opts);
    }
    flat_runtime_log_shutdown();

    if (report_time) {
        t_run = flat_time_monotonic_ms();
        flvm_print_time(t_load - t0, t_run - t_load, rc, t_run - t0);
    }

    flat_fb_free(&bc);
    return rc;
}
