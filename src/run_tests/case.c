#include "casefile.h"
#include "flat_port.h"
#include "flat_time.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) {
        *end-- = '\0';
    }
    return s;
}

/* TOML basic escapes inside "..." (our case.toml loader is not a full TOML parser). */
static void unescape_toml_basic(char *s) {
    char *r;
    char *w;
    if (!s) {
        return;
    }
    for (r = s, w = s; *r; r++) {
        if (r[0] == '\\' && r[1] != '\0') {
            if (r[1] == '"' || r[1] == '\\' || r[1] == '\'') {
                *w++ = r[1];
                r++;
                continue;
            }
            if (r[1] == 'n') {
                *w++ = '\n';
                r++;
                continue;
            }
            if (r[1] == 't') {
                *w++ = '\t';
                r++;
                continue;
            }
            if (r[1] == 'r') {
                *w++ = '\r';
                r++;
                continue;
            }
        }
        *w++ = *r;
    }
    *w = '\0';
}

static void strip_quotes(char *s) {
    size_t n = strlen(s);
    int dq;
    int sq;
    if (!s || n < 2) {
        return;
    }
    dq = (s[0] == '"' && s[n - 1] == '"');
    sq = (s[0] == '\'' && s[n - 1] == '\'');
    if (!dq && !sq) {
        return;
    }
    s[n - 1] = '\0';
    memmove(s, s + 1, n - 1);
    if (dq) {
        unescape_toml_basic(s);
    }
}

static int parse_kind(const char *v, CaseKind *out) {
    if (strcmp(v, "files") == 0) {
        *out = CASE_KIND_FILES;
        return 0;
    }
    if (strcmp(v, "exec") == 0) {
        *out = CASE_KIND_EXEC;
        return 0;
    }
    if (strcmp(v, "pipeline") == 0) {
        *out = CASE_KIND_PIPELINE;
        return 0;
    }
    return -1;
}

static void apply_kv_flatl(FlatCase *c, const char *key, char *val) {
    strip_quotes(val);
    if (strcmp(key, "crun") == 0) {
        snprintf(c->flatl_crun, sizeof c->flatl_crun, "%s", val);
    } else if (strcmp(key, "compile") == 0) {
        snprintf(c->flatl_compile, sizeof c->flatl_compile, "%s", val);
    } else if (strcmp(key, "run") == 0) {
        snprintf(c->flatl_run, sizeof c->flatl_run, "%s", val);
    } else if (strcmp(key, "expect_exit") == 0) {
        c->flatl_expect_exit = atoi(val);
        c->flatl_expect_exit_set = 1;
    } else if (strncmp(key, "stdout_contains", 15) == 0) {
        if (strcmp(key, "stdout_contains") == 0) {
            snprintf(c->flatl_stdout_contains, sizeof c->flatl_stdout_contains, "%s", val);
            c->flatl_stdout_contains_set = 1;
        } else if (key[15] == '_' && key[16] != '\0') {
            int n = atoi(key + 16);
            int ix;
            if (n >= 2 && n <= FLAT_CASE_MAX_STDOUT_EXTRA + 1) {
                ix = n - 2;
                snprintf(c->flatl_stdout_contains_extra[ix], sizeof c->flatl_stdout_contains_extra[ix],
                         "%s", val);
                if (c->flatl_stdout_contains_extra_count < ix + 1) {
                    c->flatl_stdout_contains_extra_count = ix + 1;
                }
                if (!c->flatl_stdout_contains_set)
                    c->flatl_stdout_contains_set = 1;
            }
        }
    } else if (strcmp(key, "stdout_must_not_contain") == 0) {
        snprintf(c->flatl_stdout_must_not_contain, sizeof c->flatl_stdout_must_not_contain, "%s",
                 val);
        c->flatl_stdout_must_not_contain_set = 1;
    } else if (strcmp(key, "stderr_contains") == 0) {
        snprintf(c->flatl_stderr_contains, sizeof c->flatl_stderr_contains, "%s", val);
        c->flatl_stderr_contains_set = 1;
    }
}

static void parse_mod_list(char *val, char mods[][FLAT_CASE_MOD_LEN], int *mods_count, int max) {
    char *p = val;
    while (*p && *mods_count < max) {
        char *start;
        char *end;
        size_t n;
        while (*p && (isspace((unsigned char)*p) || *p == ',')) {
            p++;
        }
        if (!*p) {
            break;
        }
        start = p;
        while (*p && *p != ',' && !isspace((unsigned char)*p)) {
            p++;
        }
        end = p;
        n = (size_t)(end - start);
        if (n == 0) {
            continue;
        }
        if (n >= FLAT_CASE_MOD_LEN) {
            n = FLAT_CASE_MOD_LEN - 1;
        }
        memcpy(mods[*mods_count], start, n);
        mods[*mods_count][n] = '\0';
        (*mods_count)++;
    }
}

static void apply_kv(FlatCase *c, const char *key, char *val) {
    strip_quotes(val);
    if (strcmp(key, "suite") == 0) {
        snprintf(c->suite, sizeof c->suite, "%s", val);
    } else if (strcmp(key, "id") == 0) {
        c->id = atoi(val);
    } else if (strcmp(key, "desc") == 0) {
        snprintf(c->desc, sizeof c->desc, "%s", val);
    } else if (strcmp(key, "categ") == 0) {
        snprintf(c->categ, sizeof c->categ, "%s", val);
    } else if (strcmp(key, "kind") == 0) {
        parse_kind(val, &c->kind);
    } else if (strcmp(key, "path_exists") == 0 || strcmp(key, "check") == 0) {
        if (c->path_check_count < FLAT_CASE_MAX_CHECKS) {
            snprintf(c->path_checks[c->path_check_count], FLAT_CASE_MAX_PATH, "%s", val);
            c->path_check_count++;
        }
    } else if (strcmp(key, "cmd") == 0) {
        snprintf(c->cmd, sizeof c->cmd, "%s", val);
    } else if (strcmp(key, "expect_exit") == 0) {
        c->expect_exit = atoi(val);
    } else if (strncmp(key, "stdout_contains", 15) == 0) {
        if (strcmp(key, "stdout_contains") == 0) {
            snprintf(c->stdout_contains, sizeof c->stdout_contains, "%s", val);
        } else if (key[15] == '_' && key[16] != '\0') {
            int n = atoi(key + 16);
            int ix;
            if (n >= 2 && n <= FLAT_CASE_MAX_STDOUT_EXTRA + 1) {
                ix = n - 2;
                snprintf(c->stdout_contains_extra[ix], sizeof c->stdout_contains_extra[ix], "%s",
                         val);
                if (c->stdout_contains_extra_count < ix + 1) {
                    c->stdout_contains_extra_count = ix + 1;
                }
            }
        }
    } else if (strcmp(key, "stdout_must_not_contain") == 0) {
        snprintf(c->stdout_must_not_contain, sizeof c->stdout_must_not_contain, "%s", val);
    } else if (strcmp(key, "stderr_contains") == 0) {
        snprintf(c->stderr_contains, sizeof c->stderr_contains, "%s", val);
        c->stderr_contains[sizeof c->stderr_contains - 1] = '\0';
    } else if (strcmp(key, "show_output") == 0) {
        c->show_output = strcmp(val, "true") == 0 || strcmp(val, "1") == 0;
    } else if (strcmp(key, "outlive") == 0) {
        c->outlive = strcmp(val, "true") == 0 || strcmp(val, "1") == 0;
    } else if (strcmp(key, "mods") == 0) {
        parse_mod_list(val, c->mods, &c->mods_count, FLAT_CASE_MAX_MODS);
    } else if (strcmp(key, "mods_absent") == 0) {
        parse_mod_list(val, c->mods_absent, &c->mods_absent_count, FLAT_CASE_MAX_MODS);
    } else if (strcmp(key, "source") == 0) {
        snprintf(c->pipeline_source, sizeof c->pipeline_source, "%s", val);
    } else if (strcmp(key, "compile") == 0) {
        snprintf(c->pipeline_compile, sizeof c->pipeline_compile, "%s", val);
    } else if (strcmp(key, "run") == 0) {
        snprintf(c->pipeline_run, sizeof c->pipeline_run, "%s", val);
    }
}

int flat_case_load(const char *case_toml_path, FlatCase *out) {
    FILE *f;
    /* A quoted case.toml command can occupy the full command field plus key syntax. */
    char line[FLAT_CASE_MAX_CMD + 128];
    char section[64] = "";

    if (!case_toml_path || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->expect_exit = 0;

    {
        const char *slash = strrchr(case_toml_path, '/');
        if (slash) {
            size_t n = (size_t)(slash - case_toml_path);
            if (n >= sizeof out->case_dir) {
                n = sizeof out->case_dir - 1;
            }
            memcpy(out->case_dir, case_toml_path, n);
            out->case_dir[n] = '\0';
        }
    }

    f = fopen(case_toml_path, "r");
    if (!f) {
        return -1;
    }

    while (fgets(line, sizeof line, f)) {
        size_t line_len = strlen(line);
        char *p;
        /* Do not parse a silently truncated TOML line as multiple records. */
        if (line_len == sizeof line - 1 && line[line_len - 1] != '\n' && !feof(f)) {
            fclose(f);
            return -1;
        }
        p = trim(line);
        if (*p == '\0' || *p == '#') {
            continue;
        }
        if (*p == '[') {
            char *end = strchr(p, ']');
            if (end) {
                *end = '\0';
                snprintf(section, sizeof section, "%s", p + 1);
                if (strcmp(section, "http.mock") == 0) out->http_mock_enabled = 1;
            }
            continue;
        }
        {
            char *eq = strchr(p, '=');
            if (!eq) {
                continue;
            }
            *eq = '\0';
            char *key = trim(p);
            char *val = trim(eq + 1);
            if (strcmp(section, "flatl") == 0) {
                out->flatl_section_seen = 1;
                apply_kv_flatl(out, key, val);
            } else if (strcmp(section, "env") == 0) {
                if (out->env_count < FLAT_CASE_MAX_ENV && key[0]) {
                    char *vcopy = val;
                    strip_quotes(vcopy);
                    snprintf(out->env_keys[out->env_count], FLAT_CASE_ENV_KEY_LEN, "%s", key);
                    snprintf(out->env_vals[out->env_count], FLAT_CASE_ENV_VAL_LEN, "%s", vcopy);
                    out->env_count++;
                }
            } else if (strcmp(section, "http.mock") != 0) {
                apply_kv(out, key, val);
            }
        }
    }
    fclose(f);

    if (out->categ[0] == '\0') {
        snprintf(out->categ, sizeof out->categ, "%s", FLAT_CASE_CATEG_DEFAULT);
    }
    if (out->suite[0] == '\0' || out->id <= 0) {
        return -1;
    }
    return 0;
}

static int path_exists_at(const char *repo, const char *rel) {
    char full[FLAT_CASE_MAX_PATH];
    snprintf(full, sizeof full, "%s/%s", repo, rel);
    return flat_port_path_exists(full);
}

static int expand_append(char **dst, size_t *left, const char *value) {
    size_t n;
    if (!dst || !*dst || !left || !value) {
        return -1;
    }
    n = strlen(value);
    if (n > *left) {
        return -1;
    }
    memcpy(*dst, value, n);
    *dst += n;
    *left -= n;
    return 0;
}

static int expand_placeholders(char *dst, size_t dst_size, const char *repo, const char *case_dir,
                               const char *tmp, const char *src_path, const char *cmd) {
    const char *src = cmd;
    char *d = dst;
    size_t left;

    if (!dst || dst_size == 0 || !repo || !cmd) {
        return -1;
    }
    dst[0] = '\0';
    left = dst_size - 1;
    while (*src) {
        const char *replacement = NULL;
        size_t token_len = 0;
        char tmp_fallback[FLAT_CASE_MAX_PATH];

        if (strncmp(src, "{root}", 6) == 0) {
            replacement = repo;
            token_len = 6;
        } else if (strncmp(src, "{case}", 6) == 0) {
            replacement = case_dir ? case_dir : "";
            token_len = 6;
        } else if (strncmp(src, "{tmp}", 5) == 0) {
            replacement = tmp;
            token_len = 5;
            if (!replacement) {
                if (flat_port_temp_parent(tmp_fallback, sizeof tmp_fallback, repo) == 0) {
                    replacement = tmp_fallback;
                } else {
                    replacement = "/tmp";
                }
            }
        } else if (strncmp(src, "{src}", 5) == 0) {
            replacement = src_path ? src_path : "";
            token_len = 5;
        }

        if (replacement) {
            if (expand_append(&d, &left, replacement) != 0) {
                dst[0] = '\0';
                return -1;
            }
            src += token_len;
        } else {
            if (left == 0) {
                dst[0] = '\0';
                return -1;
            }
            *d++ = *src++;
            left--;
        }
    }
    *d = '\0';
    return 0;
}

static int check_output(const char *hay, const char *needle, char *err, int err_size) {
    if (needle[0] == '\0') {
        return 0;
    }
    if (!hay || !strstr(hay, needle)) {
        snprintf(err, (size_t)err_size, "output missing substring: %s", needle);
        return -1;
    }
    return 0;
}

static int check_stdout_all(const FlatCase *c, const char *out, char *err, int err_size) {
    int i;
    if (check_output(out, c->stdout_contains, err, err_size) != 0) {
        return -1;
    }
    for (i = 0; i < c->stdout_contains_extra_count; i++) {
        if (check_output(out, c->stdout_contains_extra[i], err, err_size) != 0) {
            return -1;
        }
    }
    if (c->stdout_must_not_contain[0] != '\0' && out && strstr(out, c->stdout_must_not_contain)) {
        snprintf(err, (size_t)err_size, "output must not contain: %s", c->stdout_must_not_contain);
        return -1;
    }
    return 0;
}

static int check_stdout_flatl(const FlatCase *c, const char *out, char *err, int err_size) {
    int i;
    if (c->flatl_stdout_contains_set &&
        check_output(out, c->flatl_stdout_contains, err, err_size) != 0) {
        return -1;
    }
    for (i = 0; i < c->flatl_stdout_contains_extra_count; i++) {
        if (check_output(out, c->flatl_stdout_contains_extra[i], err, err_size) != 0) {
            return -1;
        }
    }
    if (c->flatl_stdout_must_not_contain_set && out &&
        strstr(out, c->flatl_stdout_must_not_contain)) {
        snprintf(err, (size_t)err_size, "output must not contain: %s",
                 c->flatl_stdout_must_not_contain);
        return -1;
    }
    return 0;
}

static int run_tests_append_flvm_diagnostic(char *err, size_t err_size, const char *captured) {
    const char *scan;
    const char *last;
    const char *eol;
    size_t used;
    size_t line_len;

    if (!err || err_size == 0 || !captured || !captured[0]) {
        return 0;
    }
    last = NULL;
    for (scan = captured; (scan = strstr(scan, "flvm:")) != NULL; scan += 5) {
        if (strncmp(scan, "flvm: unhandled PANIC:", 22) == 0 ||
            strncmp(scan, "flvm: unmapped guard", 20) == 0) {
            last = scan;
        }
    }
    if (!last) {
        return 0;
    }
    eol = last;
    while (*eol != '\0' && *eol != '\n' && *eol != '\r') {
        eol++;
    }
    line_len = (size_t)(eol - last);
    used = strlen(err);
    if (used + 1 >= err_size) {
        return 1;
    }
    snprintf(err + used, err_size - used, "\n%.*s", (int)line_len, last);
    return 1;
}

static void run_tests_format_exit_mismatch(char *err, size_t err_size, const char *what, int code,
                                           int want, const char *captured) {
    snprintf(err, err_size, "%s exit %d want %d", what, code, want);
    run_tests_append_flvm_diagnostic(err, err_size, captured);
}

static int check_exit_want(int code, int want, const char *what, const char *captured, char *err,
                           int err_size) {
    if (want < 0) {
        return 0;
    }
    if (code != want) {
        run_tests_format_exit_mismatch(err, (size_t)err_size, what, code, want, captured);
        return -1;
    }
    return 0;
}

static int check_stderr_flatl(const FlatCase *c, const char *out, char *err, int err_size) {
    if (!c->flatl_stderr_contains_set) {
        return 0;
    }
    return check_output(out, c->flatl_stderr_contains, err, err_size);
}

static const char FLATL_COMPILE[] = "{root}/bin/flatl compile -o {tmp}/out.fb {src}";

static void replace_token(char *cmd, size_t cap, const char *from, const char *to) {
    size_t fl = strlen(from);
    size_t tl = strlen(to);
    char *pos;

    if (fl == 0 || !cmd) {
        return;
    }
    pos = cmd;
    while ((pos = strstr(pos, from)) != NULL) {
        size_t tail = strlen(pos + fl);
        if ((size_t)(pos - cmd) + tl + tail + 1 > cap) {
            return;
        }
        memmove(pos + tl, pos + fl, tail + 1);
        memcpy(pos, to, tl);
        /* Advance past the inserted text so a `to` that still contains `from`
           as a prefix (e.g. "/bin/flc " -> "/bin/flc --time ") cannot loop. */
        pos += tl;
    }
}

static void subst_flvm_with_flatl_run(char *cmd, size_t cap) {
    replace_token(cmd, cap, "/bin/flvm --trace ", "/bin/flatl run --trace ");
    replace_token(cmd, cap, "/bin/flvm.exe --trace ", "/bin/flatl.exe run --trace ");
    replace_token(cmd, cap, "\\bin\\flvm --trace ", "\\bin\\flatl run --trace ");
    replace_token(cmd, cap, "\\bin\\flvm.exe --trace ", "\\bin\\flatl.exe run --trace ");
    replace_token(cmd, cap, "/bin/flvm ", "/bin/flatl run ");
    replace_token(cmd, cap, "/bin/flvm.exe ", "/bin/flatl.exe run ");
    replace_token(cmd, cap, "\\bin\\flvm ", "\\bin\\flatl run ");
    replace_token(cmd, cap, "\\bin\\flvm.exe ", "\\bin\\flatl.exe run ");
}

static void inject_tool_time(char *cmd, size_t cap) {
    replace_token(cmd, cap, "/bin/flc ", "/bin/flc --time ");
    replace_token(cmd, cap, "/bin/flc.exe ", "/bin/flc.exe --time ");
    replace_token(cmd, cap, "\\bin\\flc ", "\\bin\\flc --time ");
    replace_token(cmd, cap, "\\bin\\flc.exe ", "\\bin\\flc.exe --time ");
    replace_token(cmd, cap, "/bin/flvm ", "/bin/flvm --time ");
    replace_token(cmd, cap, "/bin/flvm.exe ", "/bin/flvm.exe --time ");
    replace_token(cmd, cap, "\\bin\\flvm ", "\\bin\\flvm --time ");
    replace_token(cmd, cap, "\\bin\\flvm.exe ", "\\bin\\flvm.exe --time ");
    replace_token(cmd, cap, "/bin/flatl crun ", "/bin/flatl crun --time ");
    replace_token(cmd, cap, "/bin/flatl.exe crun ", "/bin/flatl.exe crun --time ");
    replace_token(cmd, cap, "/bin/flatl compile ", "/bin/flatl compile --time ");
    replace_token(cmd, cap, "/bin/flatl.exe compile ", "/bin/flatl.exe compile --time ");
    /* More specific `run --trace` before generic `run`. */
    replace_token(cmd, cap, "/bin/flatl run --trace ", "/bin/flatl run --time --trace ");
    replace_token(cmd, cap, "/bin/flatl.exe run --trace ", "/bin/flatl.exe run --time --trace ");
    replace_token(cmd, cap, "/bin/flatl run ", "/bin/flatl run --time ");
    replace_token(cmd, cap, "/bin/flatl.exe run ", "/bin/flatl.exe run --time ");
}

static void append_shell_env_assign(char *prefix, size_t cap, size_t *o, const char *key,
                                    const char *val) {
    size_t i;
    if (!prefix || !o || !key || !key[0]) return;
    /* Always POSIX: flat_port_shell_capture runs via sh even on Windows (not cmd.exe). */
    *o += (size_t)snprintf(prefix + *o, cap > *o ? cap - *o : 0, "%s='", key);
    for (i = 0; val && val[i] && *o + 5 < cap; ++i) {
        if (val[i] == '\'') {
            prefix[(*o)++] = '\\';
            prefix[(*o)++] = '\'';
        } else if (val[i] == '\\') {
            /* Prefer forward slashes in values that may be Windows paths. */
            prefix[(*o)++] = '/';
        } else {
            prefix[(*o)++] = val[i];
        }
    }
    if (*o + 2 < cap) {
        prefix[(*o)++] = '\'';
        prefix[(*o)++] = ' ';
        prefix[*o] = '\0';
    }
}

static void inject_http_mock(char *cmd, size_t cap, const FlatCase *c) {
    char path[FLAT_CASE_MAX_PATH * 2];
    char prefix[FLAT_CASE_MAX_PATH * 2 + 64];
    char original[FLAT_CASE_MAX_CMD];
    size_t o = 0;
    if (!cmd || !c || !c->http_mock_enabled || !c->case_dir[0]) return;
    snprintf(path, sizeof path, "%s/case.toml", c->case_dir);
    /* Keep slash form for sh; do not force Windows backslashes. */
    {
        char *p;
        for (p = path; *p; p++) {
            if (*p == '\\') {
                *p = '/';
            }
        }
    }
    snprintf(original, sizeof original, "%s", cmd);
    prefix[0] = '\0';
    append_shell_env_assign(prefix, sizeof prefix, &o, "FLAT_HTTP_MOCK_FILE", path);
    if (!prefix[0]) return;
    snprintf(cmd, cap, "%s%s", prefix, original);
}

static void append_shell_env_export(char *prefix, size_t cap, size_t *o, const char *key,
                                    const char *val) {
    if (!prefix || !o || !key || !key[0]) return;
    append_shell_env_assign(prefix, cap, o, key, val);
    if (*o + strlen(key) + 10 < cap) {
        *o += (size_t)snprintf(prefix + *o, cap - *o, "export %s; ", key);
    }
}

static void inject_case_env(char *cmd, size_t cap, const FlatCase *c, const char *repo_root,
                            const char *tmp, const char *src_path) {
    char prefix[FLAT_CASE_MAX_CMD];
    char original[FLAT_CASE_MAX_CMD];
    size_t o = 0;
    int i;
    if (!cmd || !c || c->env_count <= 0) return;
    prefix[0] = '\0';
    for (i = 0; i < c->env_count; i++) {
        char value[FLAT_CASE_MAX_PATH];
        if (expand_placeholders(value, sizeof value, repo_root, c->case_dir, tmp, src_path,
                                c->env_vals[i]) != 0) {
            snprintf(value, sizeof value, "%s", c->env_vals[i]);
        }
        append_shell_env_export(prefix, sizeof prefix, &o, c->env_keys[i], value);
    }
    if (!prefix[0]) return;
    snprintf(original, sizeof original, "%s", cmd);
    snprintf(cmd, cap, "%s%s", prefix, original);
}

static void inject_runner_cache_options(char *cmd, size_t cap, const FlatCaseRunOptions *opts) {
    char prefix[128];
    size_t o = 0;
    char original[FLAT_CASE_MAX_CMD];
    if (!cmd || !opts || (!opts->no_fb_cache && !opts->no_cc_cache)) return;
    prefix[0] = '\0';
    if (opts->no_fb_cache) {
        append_shell_env_export(prefix, sizeof prefix, &o, "FLAT_RUN_TESTS_NO_FB_CACHE", "1");
    }
    if (opts->no_cc_cache) {
        append_shell_env_export(prefix, sizeof prefix, &o, "FLAT_RUN_TESTS_NO_CC_CACHE", "1");
    }
    if (!prefix[0]) return;
    snprintf(original, sizeof original, "%s", cmd);
    snprintf(cmd, cap, "%s%s", prefix, original);
}

static int cmd_invokes_make(const char *cmd) {
    const char *p;
    if (!cmd) {
        return 0;
    }
    p = strstr(cmd, "make ");
    if (p) {
        return 1;
    }
    p = strstr(cmd, "make\t");
    if (p) {
        return 1;
    }
    return strncmp(cmd, "make ", 5) == 0 || strncmp(cmd, "make\t", 5) == 0;
}

#ifndef _WIN32
static int with_test_obj_make_lock(const char *repo_root, int (*run)(void *), void *ctx) {
    char lock_path[FLAT_CASE_MAX_PATH];
    char dir_path[FLAT_CASE_MAX_PATH];
    int fd;
    int rc;

    if (!repo_root || !run) {
        return run ? run(ctx) : -1;
    }
    {
        int n = snprintf(dir_path, sizeof dir_path, "%s/bin/test-obj", repo_root);
        if (n < 0 || (size_t)n >= sizeof dir_path) {
            /* Fall through without lock when the cache path is too long. */
            return run(ctx);
        }
    }
    if (flat_port_mkdir(dir_path, 0755) != 0 && !flat_port_dir_writable(dir_path)) {
        /* Fall through without lock if the cache dir cannot be created. */
        return run(ctx);
    }
    {
        int n = snprintf(lock_path, sizeof lock_path, "%s/.run_tests_make.lock", dir_path);
        if (n < 0 || (size_t)n >= sizeof lock_path) {
            /* Fall through without lock when the lock path is too long. */
            return run(ctx);
        }
    }
    fd = open(lock_path, O_CREAT | O_RDWR, 0666);
    if (fd < 0) {
        return run(ctx);
    }
    while (flock(fd, LOCK_EX) != 0) {
        if (errno == EINTR) {
            continue;
        }
        close(fd);
        return run(ctx);
    }
    rc = run(ctx);
    flock(fd, LOCK_UN);
    close(fd);
    return rc;
}

struct shell_capture_ctx {
    const char *cmd;
    int *code;
    char *out;
    size_t out_sz;
    int live_output;
};

static int shell_capture_locked_run(void *vp) {
    struct shell_capture_ctx *c = vp;
    return flat_port_shell_capture(c->cmd, c->code, c->out, (int)c->out_sz, c->live_output);
}
#endif

static int shell_capture_timed(const char *repo_root, const char *cmd, int *code, char *out,
                               size_t out_sz, double *ms_out, int live_output) {
    double t0 = flat_time_monotonic_ms();
    int rc;

#ifndef _WIN32
    if (repo_root && cmd_invokes_make(cmd)) {
        struct shell_capture_ctx ctx = {cmd, code, out, out_sz, live_output};
        rc = with_test_obj_make_lock(repo_root, shell_capture_locked_run, &ctx);
    } else
#endif
    {
        rc = flat_port_shell_capture(cmd, code, out, (int)out_sz, live_output);
    }
    if (ms_out) {
        *ms_out = flat_time_monotonic_ms() - t0;
    }
    return rc;
}

static void timing_finish(FlatCaseTiming *timing, double t_case_start, int measure) {
    if (!timing || !measure) {
        return;
    }
    timing->total_ms = flat_time_monotonic_ms() - t_case_start;
    timing->valid = 1;
}

static void parse_flatl_crun_capture(const char *out, FlatCaseTiming *timing) {
    const char *line = strstr(out, "flatl: time_ms");
    if (!line) {
        return;
    }
    if (flat_time_parse_field_ms(line, "compile", &timing->compile_ms) == 0) {
        timing->have_compile = 1;
    }
    if (flat_time_parse_field_ms(line, "run", &timing->run_ms) == 0) {
        timing->have_run = 1;
    }
    flat_time_parse_tool_line(out, "flatl", &timing->units, &timing->fmod, &timing->have_units,
                              &timing->have_fmod);
}

void flat_case_format_time_suffix(const FlatCase *c, int use_flatl, const FlatCaseTiming *t,
                                  char *buf, size_t buf_sz) {
    if (!t || !t->valid || !buf || buf_sz == 0) {
        if (buf && buf_sz > 0) {
            buf[0] = '\0';
        }
        return;
    }
    flat_time_line_begin(buf, buf_sz);
    flat_time_append_field(buf, buf_sz, "prep", t->prep_ms);
    if (c->kind == CASE_KIND_EXEC && t->have_exec) {
        flat_time_append_field(buf, buf_sz, "exec", t->exec_ms);
    } else if (c->kind == CASE_KIND_PIPELINE) {
        if (t->have_flc) {
            flat_time_append_field(buf, buf_sz, "flc", t->flc_ms);
        }
        if (t->have_flvm) {
            flat_time_append_field(buf, buf_sz, "flvm", t->flvm_ms);
        }
        if (t->have_compile) {
            flat_time_append_field(buf, buf_sz, "compile", t->compile_ms);
        }
        if (t->have_run) {
            flat_time_append_field(buf, buf_sz, "run", t->run_ms);
        }
        if (t->have_units) {
            flat_time_append_int_field(buf, buf_sz, "units", t->units);
        }
        if (t->have_fmod) {
            flat_time_append_int_field(buf, buf_sz, "fmod", t->fmod);
        }
    }
    flat_time_append_field(buf, buf_sz, "total", t->total_ms);
    (void)use_flatl;
}

int flat_case_run(const FlatCase *c, const char *repo_root, int use_flatl, char *err, int err_size) {
    return flat_case_run_ex(c, repo_root, use_flatl, NULL, NULL, err, err_size);
}

int flat_case_run_ex(const FlatCase *c, const char *repo_root, int use_flatl,
                     const FlatCaseRunOptions *opts, FlatCaseTiming *timing, char *err, int err_size) {
    int i;

    int inject = opts && opts->inject_tool_time;
    int measure = opts && opts->measure;
    double t_case = 0.0;
    double t_prep_done = 0.0;

    if (!c || !repo_root) {
        snprintf(err, (size_t)err_size, "invalid arguments");
        return -1;
    }
    if (measure) {
        t_case = flat_time_monotonic_ms();
        if (timing) {
            memset(timing, 0, sizeof *timing);
        }
    }

    if (c->kind == CASE_KIND_FILES) {
        t_prep_done = flat_time_monotonic_ms();
        for (i = 0; i < c->path_check_count; i++) {
            if (!path_exists_at(repo_root, c->path_checks[i])) {
                snprintf(err, (size_t)err_size, "missing path: %s", c->path_checks[i]);
                timing_finish(timing, t_case, measure);
                return -1;
            }
        }
        if (timing && measure) {
            timing->prep_ms = t_prep_done - t_case;
            timing_finish(timing, t_case, measure);
        }
        return 0;
    }

    if (c->kind == CASE_KIND_EXEC) {
        char cmd[FLAT_CASE_MAX_CMD];
        char tmpdir[FLAT_CASE_MAX_PATH];
        const char *tmp = NULL;
        char out[4096];
        int code = -1;
        double exec_ms = 0.0;

        if (strstr(c->cmd, "{tmp}") != NULL) {
            if (flat_port_make_temp_dir(tmpdir, sizeof tmpdir, repo_root) != 0) {
                snprintf(err, (size_t)err_size,
                         "no writable temp dir (try export TMPDIR=$HOME/tmp or PREFIX/tmp on Termux)");
                timing_finish(timing, t_case, measure);
                return -1;
            }
            flat_port_path_to_native(tmpdir);
            tmp = tmpdir;
        }
        if (expand_placeholders(cmd, sizeof cmd, repo_root, c->case_dir, tmp, NULL, c->cmd) != 0) {
            snprintf(err, (size_t)err_size,
                     "expanded exec command exceeds limit (%u bytes)",
                     (unsigned)(sizeof cmd - 1));
            timing_finish(timing, t_case, measure);
            return -1;
        }
        {
            /* Detect before unwrap; rewrite after prepare_shell so we don't break sh -c '...'. */
            int need_node = (strncmp(cmd, "node ", 5) == 0 || strncmp(cmd, "node.exe ", 9) == 0 ||
                             strstr(cmd, " node ") != NULL || strstr(cmd, " node.exe ") != NULL);
            int need_py = (strncmp(cmd, "python3 ", 8) == 0 || strncmp(cmd, "python ", 7) == 0 ||
                           strstr(cmd, " python3 ") != NULL || strstr(cmd, " python ") != NULL ||
                           strstr(cmd, "&& python3 ") != NULL || strstr(cmd, "&& python ") != NULL);
            inject_http_mock(cmd, sizeof cmd, c);
            inject_case_env(cmd, sizeof cmd, c, repo_root, tmp, NULL);
            inject_runner_cache_options(cmd, sizeof cmd, opts);
            if (inject) {
                inject_tool_time(cmd, sizeof cmd);
            }
            flat_port_prepare_shell_cmd(cmd, sizeof cmd);
            if (need_node) {
                char bin[FLAT_PORT_PATH_MAX];
                char quoted[FLAT_PORT_PATH_MAX + 4];
                if (flat_port_resolve_node(bin, sizeof bin) != 0) {
                    snprintf(err, (size_t)err_size, "skip: node not on PATH");
                    timing_finish(timing, t_case, measure);
                    return -2;
                }
                if (snprintf(quoted, sizeof quoted, "'%s' ", bin) >= (int)sizeof quoted) {
                    snprintf(err, (size_t)err_size, "node path too long");
                    timing_finish(timing, t_case, measure);
                    return -1;
                }
                replace_token(cmd, sizeof cmd, "node.exe ", quoted);
                replace_token(cmd, sizeof cmd, "node ", quoted);
            }
            if (need_py) {
                char bin[FLAT_PORT_PATH_MAX];
                char quoted[FLAT_PORT_PATH_MAX + 4];
                if (flat_port_resolve_python(bin, sizeof bin) != 0) {
                    snprintf(err, (size_t)err_size, "skip: python3 not on PATH");
                    timing_finish(timing, t_case, measure);
                    return -2;
                }
                if (snprintf(quoted, sizeof quoted, "'%s' ", bin) >= (int)sizeof quoted) {
                    snprintf(err, (size_t)err_size, "python path too long");
                    timing_finish(timing, t_case, measure);
                    return -1;
                }
                replace_token(cmd, sizeof cmd, "python3 ", quoted);
                replace_token(cmd, sizeof cmd, "python ", quoted);
            }
        }
        t_prep_done = flat_time_monotonic_ms();
        if (timing && measure) {
            timing->prep_ms = t_prep_done - t_case;
        }
        if (shell_capture_timed(repo_root, cmd, &code, out, sizeof out, &exec_ms,
                                opts && opts->live_output) != 0) {
            snprintf(err, (size_t)err_size, "failed to run: %s", cmd);
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (opts && opts->captured_output && opts->captured_output_size > 0) {
            snprintf(opts->captured_output, opts->captured_output_size, "%s", out);
        }
        if (code != c->expect_exit) {
            size_t output_len = strlen(out);
            const char *output_tail = out;
            int have_flvm = 0;
            if (output_len > 420) output_tail = out + output_len - 420;
            if (code < 0) {
                snprintf(err, (size_t)err_size, "terminated by signal %d; want exit %d", -code,
                         c->expect_exit);
                have_flvm = run_tests_append_flvm_diagnostic(err, (size_t)err_size, out);
            } else {
                run_tests_format_exit_mismatch(err, (size_t)err_size, "exit", code, c->expect_exit,
                                               out);
                have_flvm = strstr(err, "flvm:") != NULL;
            }
            if (!have_flvm && output_len > 0) {
                size_t used = strlen(err);
                if (used + 1 < (size_t)err_size) {
                    snprintf(err + used, err_size - used, "; output tail:\n%.420s", output_tail);
                }
            }
            if (timing && measure) {
                timing->exec_ms = exec_ms;
                timing->have_exec = 1;
            }
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (check_stdout_all(c, out, err, err_size) != 0) {
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (check_output(out, c->stderr_contains, err, err_size) != 0) {
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (timing && measure) {
            timing->exec_ms = exec_ms;
            timing->have_exec = 1;
            timing_finish(timing, t_case, measure);
        }
        return 0;
    }

    if (c->kind == CASE_KIND_PIPELINE) {
        char tmpdir[FLAT_CASE_MAX_PATH];
        char src_path[FLAT_CASE_MAX_PATH + 64];
        char compile_cmd[FLAT_CASE_MAX_CMD];
        char run_cmd[FLAT_CASE_MAX_CMD];
        char out[4096];
        int code;

        if (c->pipeline_compile[0] == '\0' || c->pipeline_run[0] == '\0') {
            snprintf(err, (size_t)err_size, "pipeline missing compile/run");
            return -1;
        }
        if (flat_port_make_temp_dir(tmpdir, sizeof tmpdir, repo_root) != 0) {
            snprintf(err, (size_t)err_size,
                     "no writable temp dir (try export TMPDIR=$HOME/tmp or PREFIX/tmp on Termux)");
            return -1;
        }
        flat_port_path_to_native(tmpdir);
        if (snprintf(src_path, sizeof src_path, "%s/%s", c->case_dir,
                     c->pipeline_source[0] ? c->pipeline_source : "program.fl") >=
            (int)sizeof src_path) {
            snprintf(err, (size_t)err_size, "pipeline source path too long");
            return -1;
        }
        flat_port_path_to_native(src_path);

        if (use_flatl && c->flatl_crun[0] != '\0') {
            double crun_ms = 0.0;
            if (c->flatl_compile[0] != '\0' || c->flatl_run[0] != '\0') {
                snprintf(err, (size_t)err_size, "[flatl]: use crun or compile+run, not both");
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (expand_placeholders(compile_cmd, sizeof compile_cmd, repo_root, c->case_dir, tmpdir,
                                    src_path, c->flatl_crun) != 0) {
                snprintf(err, (size_t)err_size, "expanded flatl crun command exceeds limit");
                timing_finish(timing, t_case, measure);
                return -1;
            }
            inject_http_mock(compile_cmd, sizeof compile_cmd, c);
            inject_case_env(compile_cmd, sizeof compile_cmd, c, repo_root, tmpdir, src_path);
            inject_runner_cache_options(compile_cmd, sizeof compile_cmd, opts);
            if (inject) {
                inject_tool_time(compile_cmd, sizeof compile_cmd);
            }
            flat_port_prepare_shell_cmd(compile_cmd, sizeof compile_cmd);
            t_prep_done = flat_time_monotonic_ms();
            if (timing && measure) {
                timing->prep_ms = t_prep_done - t_case;
            }
            if (shell_capture_timed(repo_root, compile_cmd, &code, out, sizeof out, &crun_ms,
                                    opts && opts->live_output) != 0) {
                snprintf(err, (size_t)err_size, "flatl crun failed: %s", compile_cmd);
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (timing && measure) {
                parse_flatl_crun_capture(out, timing);
                if (!timing->have_compile && !timing->have_run) {
                    timing->compile_ms = crun_ms;
                    timing->have_compile = 1;
                }
            }
            if (check_exit_want(code, c->flatl_expect_exit_set ? c->flatl_expect_exit : -1,
                                "flatl crun", out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (check_stdout_flatl(c, out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (check_stderr_flatl(c, out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            timing_finish(timing, t_case, measure);
            return 0;
        }

        if (use_flatl && c->flatl_compile[0] != '\0' && c->flatl_run[0] != '\0') {
            double compile_ms = 0.0;
            double run_ms = 0.0;
            if (expand_placeholders(compile_cmd, sizeof compile_cmd, repo_root, c->case_dir, tmpdir,
                                    src_path, c->flatl_compile) != 0 ||
                expand_placeholders(run_cmd, sizeof run_cmd, repo_root, c->case_dir, tmpdir, src_path,
                                    c->flatl_run) != 0) {
                snprintf(err, (size_t)err_size, "expanded flatl compile/run command exceeds limit");
                timing_finish(timing, t_case, measure);
                return -1;
            }
            inject_http_mock(run_cmd, sizeof run_cmd, c);
            inject_case_env(run_cmd, sizeof run_cmd, c, repo_root, tmpdir, src_path);
            inject_runner_cache_options(compile_cmd, sizeof compile_cmd, opts);
            inject_runner_cache_options(run_cmd, sizeof run_cmd, opts);
            if (inject) {
                inject_tool_time(compile_cmd, sizeof compile_cmd);
                inject_tool_time(run_cmd, sizeof run_cmd);
            }
            flat_port_prepare_shell_cmd(compile_cmd, sizeof compile_cmd);
            flat_port_prepare_shell_cmd(run_cmd, sizeof run_cmd);
            t_prep_done = flat_time_monotonic_ms();
            if (timing && measure) {
                timing->prep_ms = t_prep_done - t_case;
            }
            if (shell_capture_timed(repo_root, compile_cmd, &code, out, sizeof out,
                                    measure ? &compile_ms : NULL, opts && opts->live_output) != 0) {
                snprintf(err, (size_t)err_size, "flatl compile failed: %s", compile_cmd);
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (timing && measure) {
                timing->compile_ms = compile_ms;
                timing->have_compile = 1;
                flat_time_parse_tool_line(out, "flatl", &timing->units, &timing->fmod,
                                          &timing->have_units, &timing->have_fmod);
            }
            if (code != 0) {
                snprintf(err, (size_t)err_size, "flatl compile exit %d: %s", code, compile_cmd);
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (shell_capture_timed(repo_root, run_cmd, &code, out, sizeof out, measure ? &run_ms : NULL,
                                    opts && opts->live_output) != 0) {
                snprintf(err, (size_t)err_size, "flatl run failed: %s", run_cmd);
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (timing && measure) {
                timing->run_ms = run_ms;
                timing->have_run = 1;
            }
            if (check_exit_want(code, c->flatl_expect_exit_set ? c->flatl_expect_exit : -1,
                                "flatl run", out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (check_stdout_flatl(c, out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            if (check_stderr_flatl(c, out, err, err_size) != 0) {
                timing_finish(timing, t_case, measure);
                return -1;
            }
            timing_finish(timing, t_case, measure);
            return 0;
        }

        if (use_flatl && c->flatl_section_seen) {
            snprintf(err, (size_t)err_size,
                     "[flatl] section incomplete (need crun or compile+run)");
            return -1;
        }

        if (use_flatl) {
            if (expand_placeholders(compile_cmd, sizeof compile_cmd, repo_root, c->case_dir, tmpdir,
                                    src_path, FLATL_COMPILE) != 0) {
                snprintf(err, (size_t)err_size, "expanded flatl compile command exceeds limit");
                timing_finish(timing, t_case, measure);
                return -1;
            }
        } else if (expand_placeholders(compile_cmd, sizeof compile_cmd, repo_root, c->case_dir,
                                       tmpdir, src_path, c->pipeline_compile) != 0) {
            snprintf(err, (size_t)err_size, "expanded pipeline compile command exceeds limit");
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (expand_placeholders(run_cmd, sizeof run_cmd, repo_root, c->case_dir, tmpdir, src_path,
                                c->pipeline_run) != 0) {
            snprintf(err, (size_t)err_size, "expanded pipeline run command exceeds limit");
            timing_finish(timing, t_case, measure);
            return -1;
        }
        inject_http_mock(run_cmd, sizeof run_cmd, c);
        inject_case_env(run_cmd, sizeof run_cmd, c, repo_root, tmpdir, src_path);
        inject_runner_cache_options(compile_cmd, sizeof compile_cmd, opts);
        inject_runner_cache_options(run_cmd, sizeof run_cmd, opts);
        if (use_flatl) {
            subst_flvm_with_flatl_run(run_cmd, sizeof run_cmd);
        }
        if (inject) {
            inject_tool_time(compile_cmd, sizeof compile_cmd);
            inject_tool_time(run_cmd, sizeof run_cmd);
        }
        flat_port_prepare_shell_cmd(compile_cmd, sizeof compile_cmd);
        flat_port_prepare_shell_cmd(run_cmd, sizeof run_cmd);
        t_prep_done = flat_time_monotonic_ms();
        if (timing && measure) {
            timing->prep_ms = t_prep_done - t_case;
        }
        {
            double flc_ms = 0.0;
            double flvm_ms = 0.0;
        if (shell_capture_timed(repo_root, compile_cmd, &code, out, sizeof out, measure ? &flc_ms : NULL,
                                opts && opts->live_output) != 0) {
            snprintf(err, (size_t)err_size, "compile failed: %s", compile_cmd);
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (timing && measure) {
            if (use_flatl) {
                timing->have_compile = 1;
                timing->compile_ms = flc_ms;
                timing->have_flc = 0;
                flat_time_parse_tool_line(out, "flatl", &timing->units, &timing->fmod,
                                          &timing->have_units, &timing->have_fmod);
            } else {
                timing->flc_ms = flc_ms;
                timing->have_flc = 1;
                flat_time_parse_tool_line(out, "flc", &timing->units, &timing->fmod,
                                          &timing->have_units, &timing->have_fmod);
            }
        }
        if (code != 0) {
            snprintf(err, (size_t)err_size, "%s exit %d: %s", use_flatl ? "flatl compile" : "flc",
                     code, compile_cmd);
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (shell_capture_timed(repo_root, run_cmd, &code, out, sizeof out, measure ? &flvm_ms : NULL,
                                opts && opts->live_output) != 0) {
            snprintf(err, (size_t)err_size, "run failed: %s", run_cmd);
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (timing && measure) {
            if (use_flatl) {
                timing->have_run = 1;
                timing->run_ms = flvm_ms;
                timing->have_flvm = 0;
            } else {
                timing->flvm_ms = flvm_ms;
                timing->have_flvm = 1;
            }
        }
        if (code != c->expect_exit) {
            run_tests_format_exit_mismatch(err, (size_t)err_size, use_flatl ? "flatl run" : "vm",
                                           code, c->expect_exit, out);
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (check_stdout_all(c, out, err, err_size) != 0) {
            timing_finish(timing, t_case, measure);
            return -1;
        }
        if (check_output(out, c->stderr_contains, err, err_size) != 0) {
            timing_finish(timing, t_case, measure);
            return -1;
        }
        timing_finish(timing, t_case, measure);
        return 0;
        }
    }

    snprintf(err, (size_t)err_size, "unknown or unset case kind");
    timing_finish(timing, t_case, measure);
    return -1;
}
