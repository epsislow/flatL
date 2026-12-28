#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "flat_guard.h"
#include "flat_ascii.h"
#include "flat_func.h"
#include "flat_func_tag.h"
#include "flat_link.h"
#include "fgir.h"
#include "flat_native_use.h"
#include "flat_schema.h"
#include "flat_jump_block.h"
#include "flat_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <limits.h>
#endif

#define FLAT_LINK_MAX_MODULES 128
#define FLAT_LINK_MAX_USE_PER_FILE 32

static void link_verbose_tried_path(const FlatLinkOptions *opts, const char *try_path) {
    const char *tag;

    if (!opts || !opts->verbose || !try_path) {
        return;
    }
    tag = (opts->verbose_prefix && opts->verbose_prefix[0]) ? opts->verbose_prefix : "flc";
    if (opts->verbose_entry && opts->verbose_entry[0]) {
        fprintf(stderr, "%s: %s: verbose: tried absolute path %s\n", tag, opts->verbose_entry,
                try_path);
    } else {
        fprintf(stderr, "%s: verbose: tried absolute path %s\n", tag, try_path);
    }
}

typedef struct {
    char quoted[FLAT_PORT_PATH_MAX];
    char prefix[FGIR_MAX_LABEL];
    int line_no;
} FlatUseLine;

typedef struct {
    char canonical[FLAT_PORT_PATH_MAX];
    char prefix[FGIR_MAX_LABEL];
    char source_display[FLAT_PORT_PATH_MAX];
} FlatModEntry;

typedef struct {
    char quoted[FLAT_PORT_PATH_MAX];
    char ident[64];
    int line_no;
} FlatFmodUse;

static char *trim_local(char *s) {
    while (*s && flat_ascii_is_space((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    {
        char *e = s + strlen(s) - 1;
        while (e > s && flat_ascii_is_space((unsigned char)*e)) {
            *e-- = '\0';
        }
    }
    return s;
}

static int line_is_comment_or_blank(const char *p) {
    return *p == '\0' || (p[0] == '-' && p[1] == '-');
}

static int validate_as_prefix(const char *prefix, char *err, size_t err_size) {
    size_t i;
    if (!prefix || prefix[0] != '#') {
        snprintf(err, err_size, "use: as requires #Prefix");
        return -1;
    }
    if (prefix[1] == '\0') {
        snprintf(err, err_size, "use: empty as prefix");
        return -1;
    }
    if (!flat_ascii_is_alpha((unsigned char)prefix[1])) {
        snprintf(err, err_size, "use: as prefix must start with a letter after #");
        return -1;
    }
    for (i = 2; prefix[i]; i++) {
        unsigned char c = (unsigned char)prefix[i];
        if (flat_ascii_is_alnum(c) || c == '_' || c == '-' || c == ':') {
            continue;
        }
        snprintf(err, err_size, "use: invalid character in as prefix");
        return -1;
    }
    return 0;
}

static void path_dirname_of(const char *path, char *out, size_t out_sz) {
    char tmp[FLAT_PORT_PATH_MAX];
    const char *slash;
    size_t n;

    snprintf(tmp, sizeof tmp, "%s", path);
    slash = strrchr(tmp, '/');
#ifdef _WIN32
    {
        const char *bs = strrchr(tmp, '\\');
        if (!slash || (bs && bs > slash)) {
            slash = bs;
        }
    }
#endif
    if (!slash) {
        snprintf(out, out_sz, ".");
        return;
    }
    n = (size_t)(slash - tmp);
    if (n == 0) {
        snprintf(out, out_sz, "/");
        return;
    }
    snprintf(out, out_sz, "%.*s", (int)n, tmp);
}

static int path_join2(const char *dir, const char *rel, char *out, size_t out_sz) {
    if (!dir || !rel || !out || out_sz == 0) {
        return -1;
    }
    if (dir[0] == '\0') {
        snprintf(out, out_sz, "%s", rel);
        return 0;
    }
    {
        size_t dlen = strlen(dir);
        int need_sep = dlen > 0 && dir[dlen - 1] != '/' && dir[dlen - 1] != '\\';
        snprintf(out, out_sz, need_sep ? "%s/%s" : "%s%s", dir, rel);
    }
    return 0;
}

static int file_exists(const char *path) {
    return flat_port_path_exists(path);
}

static int canonicalize_existing(const char *path, char *canonical, size_t canon_sz) {
#ifdef _WIN32
    DWORD n = GetFullPathNameA(path, (DWORD)canon_sz, canonical, NULL);
    if (n == 0 || n >= canon_sz) {
        return -1;
    }
    return 0;
#else
    (void)path;
    snprintf(canonical, canon_sz, "%s", path);
    return 0;
#endif
}

static int resolve_use_path(const char *source_file, const char *quoted, char *canonical,
                            char *try_rel, size_t try_sz, char *err, size_t err_size) {
    char dir[FLAT_PORT_PATH_MAX];
    char candidate[FLAT_PORT_PATH_MAX];

    path_dirname_of(source_file, dir, sizeof dir);
    if (path_join2(dir, quoted, candidate, sizeof candidate) != 0) {
        snprintf(err, err_size, "use: path too long");
        return -1;
    }
    snprintf(try_rel, try_sz, "%s", candidate);
    if (!file_exists(candidate)) {
        snprintf(err, err_size, "cannot resolve \"%s\" relative to this file", quoted);
        return -1;
    }
    if (canonicalize_existing(candidate, canonical, FLAT_PORT_PATH_MAX) != 0) {
        snprintf(err, err_size, "cannot resolve \"%s\" relative to this file", quoted);
        return -1;
    }
    return 0;
}

static int starts_with_use(const char *s) {
    return strncmp(s, "use", 3) == 0 && (s[3] == '\0' || flat_ascii_is_space((unsigned char)s[3]));
}

static int starts_with_use_fmod(const char *s) {
    const char *p;
    if (!starts_with_use(s)) {
        return 0;
    }
    p = s + 3;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    return strncmp(p, "fmod", 4) == 0 &&
           (p[4] == '\0' || flat_ascii_is_space((unsigned char)p[4]));
}

static int validate_fmod_ident(const char *ident, char *err, size_t err_size) {
    size_t i;
    if (!ident || !ident[0]) {
        snprintf(err, err_size, "use fmod: missing import name");
        return -1;
    }
    if (!(flat_ascii_is_alpha((unsigned char)ident[0]) || ident[0] == '_')) {
        snprintf(err, err_size, "use fmod: import name must start with letter or _");
        return -1;
    }
    for (i = 1; ident[i]; i++) {
        unsigned char c = (unsigned char)ident[i];
        if (!flat_ascii_is_alnum(c) && c != '_') {
            snprintf(err, err_size, "use fmod: invalid import name");
            return -1;
        }
    }
    return 0;
}

static int parse_use_fmod_line(const char *line, FlatFmodUse *out, char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE];
    char *p;
    char *qstart;
    char *qend;

    snprintf(buf, sizeof buf, "%s", line);
    p = trim_local(buf);
    if (!starts_with_use_fmod(p)) {
        return -1;
    }
    p += 3;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (strncmp(p, "fmod", 4) != 0) {
        return -1;
    }
    p += 4;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '"') {
        snprintf(err, err_size, "use fmod: expected quoted path");
        return -1;
    }
    qstart = p + 1;
    qend = strchr(qstart, '"');
    if (!qend) {
        snprintf(err, err_size, "use fmod: unterminated string");
        return -1;
    }
    *qend = '\0';
    snprintf(out->quoted, sizeof out->quoted, "%s", qstart);
    p = qend + 1;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (strncmp(p, "as", 2) != 0 || (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) {
        snprintf(err, err_size, "use fmod: missing as name");
        return -1;
    }
    p += 2;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0' || flat_ascii_is_space((unsigned char)*p)) {
        snprintf(err, err_size, "use fmod: missing import name");
        return -1;
    }
    {
        char *e = p;
        while (*e && !flat_ascii_is_space((unsigned char)*e)) {
            e++;
        }
        if (*e) {
            *e = '\0';
        }
        snprintf(out->ident, sizeof out->ident, "%s", p);
    }
    return validate_fmod_ident(out->ident, err, err_size);
}

static int scan_header_fmod_uses(const char *path, const FlatLinkOptions *opts, FlatFmodUse *uses,
                                 int max_uses, int *out_count, char *err, size_t err_size) {
    FILE *f;
    char line[FGIR_MAX_LINE + 8];
    int line_no = 0;
    int in_block = 0;
    int n = 0;
    int in_header = 1;
    int schema_cur = -1;

    *out_count = 0;
    f = fopen(path, "r");
    if (!f) {
        snprintf(err, err_size, "cannot open %s", path);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        char *p;
        line_no++;
        if (schema_cur >= 0 && (line[0] == ' ' || line[0] == '\t')) {
            char body[FGIR_MAX_LINE + 8];
            char fk[FGIR_OBJ_KEY_MAX + 1];
            char fs[FGIR_SCHEMA_TYPE_SPEC_MAX + 1];
            char *bp;

            if (in_block) {
                bp = trim_local(line);
                if (strncmp(bp, "-->", 3) == 0) {
                    in_block = 0;
                }
                continue;
            }
            snprintf(body, sizeof body, "%s", line);
            bp = trim_local(body);
            if (strncmp(bp, "--<", 3) == 0) {
                in_block = 1;
                continue;
            }
            if (flat_schema_body_line_ignorable(bp)) {
                continue;
            }
            if (flat_schema_parse_field_line(line, fk, sizeof fk, fs, sizeof fs) == 0) {
                continue;
            }
        }
        p = trim_local(line);
        if (in_block) {
            if (strncmp(p, "-->", 3) == 0) {
                in_block = 0;
            }
            continue;
        }
        if (strncmp(p, "--<", 3) == 0) {
            in_block = 1;
            continue;
        }
        if (line_is_comment_or_blank(p)) {
            continue;
        }
        if (in_header && starts_with_use_fmod(p)) {
            if (n >= max_uses) {
                snprintf(err, err_size, "%s:%d: too many use fmod directives", path, line_no);
                fclose(f);
                return -1;
            }
            uses[n].line_no = line_no;
            if (parse_use_fmod_line(p, &uses[n], err, err_size) != 0) {
                char msg[256];
                snprintf(msg, sizeof msg, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, msg);
                fclose(f);
                return -1;
            }
            n++;
            continue;
        }
        if (*p == '#') {
            schema_cur = -1;
            in_header = 0;
            break;
        }
        if (in_header) {
            char sname[FLAT_SCHEMA_NAME_MAX + 1];
            if (flat_schema_parse_header_line(p, sname, sizeof sname) == 0) {
                schema_cur = 1;
                continue;
            }
            if (schema_cur >= 0) {
                schema_cur = -1;
            }
            if (strncmp(p, "def ", 4) == 0) {
                in_header = 0;
                break;
            }
            if (strncmp(p, "func:", 5) == 0 || strncmp(p, "mod(", 4) == 0 || strncmp(p, "export", 6) == 0) {
                continue;
            }
        }
    }
    if (in_block) {
        snprintf(err, err_size, "%s: unclosed block comment", path);
        fclose(f);
        return -1;
    }
    fclose(f);

    {
        int i, j;
        for (i = 0; i < n; i++) {
            char canon_i[FLAT_PORT_PATH_MAX];
            char try_i[FLAT_PORT_PATH_MAX];
            char e2[256];
            if (resolve_use_path(path, uses[i].quoted, canon_i, try_i, sizeof try_i, e2, sizeof e2) != 0) {
                snprintf(err, err_size, "%s:%d: use fmod: %s", path, uses[i].line_no, e2);
                link_verbose_tried_path(opts, try_i);
                return -1;
            }
            for (j = i + 1; j < n; j++) {
                char canon_j[FLAT_PORT_PATH_MAX];
                char try_j[FLAT_PORT_PATH_MAX];
                if (resolve_use_path(path, uses[j].quoted, canon_j, try_j, sizeof try_j, e2, sizeof e2) != 0) {
                    snprintf(err, err_size, "%s:%d: use fmod: %s", path, uses[j].line_no, e2);
                    return -1;
                }
                if (strcmp(canon_i, canon_j) == 0) {
                    snprintf(err, err_size, "%s:%d: duplicate use fmod for \"%s\"", path, uses[j].line_no,
                             uses[j].quoted);
                    return -1;
                }
                if (strcmp(uses[i].ident, uses[j].ident) == 0) {
                    snprintf(err, err_size, "%s:%d: duplicate fmod import name \"%s\"", path, uses[j].line_no,
                             uses[j].ident);
                    return -1;
                }
            }
        }
    }

    *out_count = n;
    return 0;
}

static int starts_with_use_native(const char *s) {
    const char *p;
    if (!starts_with_use(s)) {
        return 0;
    }
    p = s + 3;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p == '"') {
        return 0; /* use "path.fl" — not use native … */
    }
    return strncmp(p, "native", 6) == 0 &&
           (p[6] == '\0' || flat_ascii_is_space((unsigned char)p[6]));
}

static int parse_use_line(const char *line, FlatUseLine *out, char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE];
    char *p;
    char *qstart;
    char *qend;
    char *as_tok;

    snprintf(buf, sizeof buf, "%s", line);
    p = trim_local(buf);
    if (!starts_with_use(p)) {
        return -1;
    }
    p += 3;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '"') {
        snprintf(err, err_size, "use: expected quoted path");
        return -1;
    }
    qstart = p + 1;
    qend = strchr(qstart, '"');
    if (!qend) {
        snprintf(err, err_size, "use: unterminated string");
        return -1;
    }
    *qend = '\0';
    snprintf(out->quoted, sizeof out->quoted, "%s", qstart);
    p = qend + 1;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (strncmp(p, "as", 2) != 0 || (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) {
        snprintf(err, err_size, "use: missing as #Prefix");
        return -1;
    }
    p += 2;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '#') {
        snprintf(err, err_size, "use: missing as #Prefix");
        return -1;
    }
    as_tok = p;
    while (*p && !flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p) {
        *p = '\0';
    }
    snprintf(out->prefix, sizeof out->prefix, "%s", as_tok);
    return validate_as_prefix(out->prefix, err, err_size);
}

static int scan_header_uses(const char *path, const FlatLinkOptions *opts, FlatUseLine *uses,
                            int max_uses, int *out_count, char *err, size_t err_size) {
    FILE *f;
    char line[FGIR_MAX_LINE + 8];
    int line_no = 0;
    int in_block = 0;
    int n = 0;
    int in_header = 1;
    int schema_cur = -1;
    int fb_catalog = 0;

    *out_count = 0;
    f = fopen(path, "r");
    if (!f) {
        snprintf(err, err_size, "cannot open %s", path);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        char *p;
        line_no++;
        if (schema_cur >= 0 && (line[0] == ' ' || line[0] == '\t')) {
            char body[FGIR_MAX_LINE + 8];
            char fk[FGIR_OBJ_KEY_MAX + 1];
            char fs[FGIR_SCHEMA_TYPE_SPEC_MAX + 1];
            char *bp;

            if (in_block) {
                bp = trim_local(line);
                if (strncmp(bp, "-->", 3) == 0) {
                    in_block = 0;
                }
                continue;
            }
            snprintf(body, sizeof body, "%s", line);
            bp = trim_local(body);
            if (strncmp(bp, "--<", 3) == 0) {
                in_block = 1;
                continue;
            }
            if (flat_schema_body_line_ignorable(bp)) {
                continue;
            }
            if (flat_schema_parse_field_line(line, fk, sizeof fk, fs, sizeof fs) == 0) {
                continue;
            }
        }
        if (fb_catalog && (line[0] == ' ' || line[0] == '\t')) {
            continue;
        }
        p = trim_local(line);
        if (in_block) {
            if (strncmp(p, "-->", 3) == 0) {
                in_block = 0;
            }
            continue;
        }
        if (strncmp(p, "--<", 3) == 0) {
            in_block = 1;
            continue;
        }
        if (line_is_comment_or_blank(p)) {
            continue;
        }
        if (fb_catalog && line[0] != ' ' && line[0] != '\t') {
            fb_catalog = 0;
        }
        if (in_header && strncmp(p, "@fb:", 4) == 0) {
            fb_catalog = 1;
            continue;
        }
        if (in_header && starts_with_use(p)) {
            if (starts_with_use_native(p)) {
                continue;
            }
            if (starts_with_use_fmod(p)) {
                continue;
            }
            if (n >= max_uses) {
                snprintf(err, err_size, "%s:%d: too many use directives", path, line_no);
                fclose(f);
                return -1;
            }
            uses[n].line_no = line_no;
            if (parse_use_line(p, &uses[n], err, err_size) != 0) {
                char msg[256];
                snprintf(msg, sizeof msg, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, msg);
                fclose(f);
                return -1;
            }
            n++;
            continue;
        }
        if (*p == '#') {
            schema_cur = -1;
            in_header = 0;
            break;
        }
        if (in_header) {
            char sname[FLAT_SCHEMA_NAME_MAX + 1];
            if (flat_schema_parse_header_line(p, sname, sizeof sname) == 0) {
                schema_cur = 1;
                continue;
            }
            if (schema_cur >= 0) {
                schema_cur = -1;
            }
            if (strncmp(p, "def ", 4) == 0) {
                in_header = 0;
                break;
            }
            if (strncmp(p, "func:", 5) == 0 || strncmp(p, "mod(", 4) == 0 || strncmp(p, "export", 6) == 0) {
                continue;
            }
            {
                uint32_t jb = 0;
                char jb_err[128];
                jb_err[0] = '\0';
                if (flat_parse_jump_block_max_directive(p, &jb, jb_err, sizeof jb_err) > 0) {
                    continue;
                }
                if (jb_err[0] != '\0') {
                    snprintf(err, err_size, "%s:%d: %s", path, line_no, jb_err);
                    fclose(f);
                    return -1;
                }
            }
            if (flat_schema_header_missing_colon(p, sname, sizeof sname)) {
                snprintf(err, err_size, "%s:%d: expected ':' after schema <%s>", path, line_no,
                         sname);
                fclose(f);
                return -1;
            }
            if (*p == '@') {
                continue;
            }
            snprintf(err, err_size, "%s:%d: expected use directive or block", path, line_no);
            fclose(f);
            return -1;
        }
    }
    if (in_block) {
        snprintf(err, err_size, "%s: unclosed block comment", path);
        fclose(f);
        return -1;
    }
    fclose(f);

    {
        int i, j;
        for (i = 0; i < n; i++) {
            char canon_i[FLAT_PORT_PATH_MAX];
            char try_i[FLAT_PORT_PATH_MAX];
            char e2[256];
            if (resolve_use_path(path, uses[i].quoted, canon_i, try_i, sizeof try_i, e2, sizeof e2) != 0) {
                snprintf(err, err_size, "%s:%d: use: %s", path, uses[i].line_no, e2);
                link_verbose_tried_path(opts, try_i);
                return -1;
            }
            for (j = i + 1; j < n; j++) {
                char canon_j[FLAT_PORT_PATH_MAX];
                char try_j[FLAT_PORT_PATH_MAX];
                if (resolve_use_path(path, uses[j].quoted, canon_j, try_j, sizeof try_j, e2, sizeof e2) != 0) {
                    snprintf(err, err_size, "%s:%d: use: %s", path, uses[j].line_no, e2);
                    return -1;
                }
                if (strcmp(canon_i, canon_j) == 0) {
                    snprintf(err, err_size, "%s:%d: duplicate use for \"%s\"", path, uses[j].line_no,
                             uses[j].quoted);
                    return -1;
                }
            }
        }
    }

    *out_count = n;
    return 0;
}

static int find_mod(const FlatModEntry *mods, int mod_count, const char *canonical) {
    int i;
    for (i = 0; i < mod_count; i++) {
        if (strcmp(mods[i].canonical, canonical) == 0) {
            return i;
        }
    }
    return -1;
}

static int discover_modules(const char *entry_path, const FlatLinkOptions *opts, FlatModEntry *mods,
                            int *mod_count, char *err, size_t err_size) {
    char (*queue)[FLAT_PORT_PATH_MAX] = NULL;
    FlatUseLine *uses = NULL;
    int qhead = 0;
    int qtail = 0;
    int count = 0;
    int rc = -1;

    *mod_count = 0;
    queue = (char (*)[FLAT_PORT_PATH_MAX])calloc(FLAT_LINK_MAX_MODULES, sizeof *queue);
    uses = (FlatUseLine *)calloc(FLAT_LINK_MAX_USE_PER_FILE, sizeof *uses);
    if (!queue || !uses) {
        snprintf(err, err_size, "out of memory");
        goto cleanup;
    }
    snprintf(queue[qtail++], FLAT_PORT_PATH_MAX, "%s", entry_path);

    while (qhead < qtail) {
        char path[FLAT_PORT_PATH_MAX];
        int nu = 0;
        int i;

        snprintf(path, sizeof path, "%s", queue[qhead++]);
        if (scan_header_uses(path, opts, uses, FLAT_LINK_MAX_USE_PER_FILE, &nu, err, err_size) != 0) {
            goto cleanup;
        }
        for (i = 0; i < nu; i++) {
            char canonical[FLAT_PORT_PATH_MAX];
            char try_rel[FLAT_PORT_PATH_MAX];
            char e2[256];
            int mi;

            if (resolve_use_path(path, uses[i].quoted, canonical, try_rel, sizeof try_rel, e2, sizeof e2) != 0) {
                snprintf(err, err_size, "%s:%d: use: %s", path, uses[i].line_no, e2);
                link_verbose_tried_path(opts, try_rel);
                goto cleanup;
            }
            mi = find_mod(mods, count, canonical);
            if (mi >= 0) {
                if (strcmp(mods[mi].prefix, uses[i].prefix) != 0) {
                    snprintf(err, err_size, "%s:%d: module already imported as %s", path, uses[i].line_no,
                             mods[mi].prefix);
                    goto cleanup;
                }
                continue;
            }
            if (count >= FLAT_LINK_MAX_MODULES) {
                snprintf(err, err_size, "too many imported modules");
                goto cleanup;
            }
            snprintf(mods[count].canonical, sizeof mods[count].canonical, "%s", canonical);
            snprintf(mods[count].prefix, sizeof mods[count].prefix, "%s", uses[i].prefix);
            snprintf(mods[count].source_display, sizeof mods[count].source_display, "%s", uses[i].quoted);
            count++;

            if (qtail >= FLAT_LINK_MAX_MODULES) {
                snprintf(err, err_size, "use graph too large");
                goto cleanup;
            }
            snprintf(queue[qtail++], FLAT_PORT_PATH_MAX, "%s", canonical);
        }
    }

    *mod_count = count;
    rc = 0;

cleanup:
    free(uses);
    free(queue);
    return rc;
}

static int is_handler_label(const char *lab) {
    return flat_label_is_or_handler(lab) || strncmp(lab, "#panic.", 7) == 0;
}

static int is_primary_block_label(const char *lab) {
    return lab[0] == '#' && !is_handler_label(lab);
}

static int label_in_list(const char *lab, const char labels[][FGIR_MAX_LABEL], int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (strcmp(labels[i], lab) == 0) {
            return 1;
        }
    }
    return 0;
}

static void prefix_body_from_as(const char *as_prefix, char *body, size_t body_sz) {
    if (as_prefix[0] == '#') {
        snprintf(body, body_sz, "%s", as_prefix + 1);
    } else {
        snprintf(body, body_sz, "%s", as_prefix);
    }
}

static void globalize_primary(const char *local_lab, const char *prefix_body, char *out, size_t out_sz) {
    if (local_lab[0] != '#') {
        snprintf(out, out_sz, "%s", local_lab);
        return;
    }
    snprintf(out, out_sz, "#%s%s", prefix_body, local_lab + 1);
}

static int globalize_block_label(const char *local, const char *prefix_body,
                                 const char prim[][FGIR_MAX_LABEL], int n_prim, char *out,
                                 size_t out_sz) {
    if (is_primary_block_label(local)) {
        globalize_primary(local, prefix_body, out, out_sz);
        return 0;
    }
    if (flat_or_handler_body(local) != NULL) {
        char target[FGIR_MAX_LABEL];
        const char *rest = flat_or_handler_body(local);
        const char *dot = strrchr(rest, '.');
        if (!dot || dot == rest) {
            snprintf(out, out_sz, "%s", local);
            return 0;
        }
        snprintf(target, sizeof target, "%.*s", (int)(dot - rest), rest);
        if (label_in_list(target, prim, n_prim)) {
            char gtarget[FGIR_MAX_LABEL];
            const char *suffix = dot + 1;
            globalize_primary(target, prefix_body, gtarget, sizeof gtarget);
            snprintf(out, out_sz, FLAT_OR_HANDLER_PREFIX "%s.%s", gtarget, suffix);
            return 0;
        }
    } else if (strncmp(local, "#panic.", 7) == 0) {
        char target[FGIR_MAX_LABEL];
        const char *rest = local + 7;
        const char *dot = strrchr(rest, '.');
        if (!dot || dot == rest) {
            snprintf(out, out_sz, "%s", local);
            return 0;
        }
        snprintf(target, sizeof target, "%.*s", (int)(dot - rest), rest);
        if (label_in_list(target, prim, n_prim)) {
            char gtarget[FGIR_MAX_LABEL];
            const char *suffix = dot + 1;
            globalize_primary(target, prefix_body, gtarget, sizeof gtarget);
            snprintf(out, out_sz, "#panic.%s.%s", gtarget, suffix);
            return 0;
        }
    }
    snprintf(out, out_sz, "%s", local);
    return 0;
}

static void maybe_rewrite_ref(char *ref, size_t ref_sz, const char *prefix_body,
                              const char prim[][FGIR_MAX_LABEL], int n_prim) {
    char tmp[FGIR_MAX_LABEL];
    if (ref[0] == '\0') {
        return;
    }
    if (!label_in_list(ref, prim, n_prim)) {
        return;
    }
    globalize_primary(ref, prefix_body, tmp, sizeof tmp);
    snprintf(ref, ref_sz, "%s", tmp);
}

static int find_block_out(FgirProgram *out, const char *label) {
    int i;
    for (i = 0; i < out->block_count; i++) {
        if (strcmp(out->blocks[i].label, label) == 0) {
            return i;
        }
    }
    return -1;
}

static int append_block(FgirProgram *out, const FgirBlock *src, char *err, size_t err_size) {
    if (out->block_count >= FGIR_MAX_BLOCKS) {
        snprintf(err, err_size, "link: too many blocks");
        return -1;
    }
    if (find_block_out(out, src->label) >= 0) {
        snprintf(err, err_size, "link: duplicate block \"%s\"", src->label);
        return -1;
    }
    if (flat_fgir_reserve_blocks(out, (size_t)out->block_count + 1u) != 0) {
        snprintf(err, err_size, "out of memory while growing linked FGIR blocks");
        return -1;
    }
    if (flat_fgir_block_clone(&out->blocks[out->block_count], src) != 0) {
        snprintf(err, err_size, "out of memory while copying linked FGIR block");
        return -1;
    }
    if (strcmp(src->label, "#main") == 0) {
        out->main_index = out->block_count;
    }
    out->block_count++;
    return 0;
}

static int append_dense_units(FgirProgram *out, FgirProgram *src, int *base_out,
                              char *err, size_t err_size) {
    int base, i, j;
    if (!out || !src || !base_out) return -1;
    base = out->dense_unit_count;
    if (src->dense_unit_count < 0 || base + src->dense_unit_count > FGIR_DENSE_MAX_UNITS) {
        snprintf(err, err_size, "too many dense source units after link");
        return -1;
    }
    if (flat_fgir_reserve_dense_units(out, (size_t)(base + src->dense_unit_count)) != 0) {
        snprintf(err, err_size, "out of memory while growing dense source units");
        return -1;
    }
    for (i = 0; i < src->dense_unit_count; i++) {
        FgirDenseUnit *dst = &out->dense_units[base + i];
        const FgirDenseUnit *from = &src->dense_units[i];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->source_path, sizeof(dst->source_path), "%s", from->source_path);
        for (j = 0; j < (int)from->pool.count; j++)
            if (flat_fgir_dense_table_append(&dst->pool, from->pool.items[j]) != 0) goto oom;
        for (j = 0; j < (int)from->slots.count; j++)
            if (flat_fgir_dense_table_append(&dst->slots, from->slots.items[j]) != 0) goto oom;
        for (j = 0; j < (int)from->natives.count; j++)
            if (flat_fgir_dense_table_append(&dst->natives, from->natives.items[j]) != 0) goto oom;
        for (j = 0; j < (int)from->defs.count; j++)
            if (flat_fgir_dense_table_append(&dst->defs, from->defs.items[j]) != 0) goto oom;
        out->dense_unit_count++;
    }
    *base_out = base;
    return 0;
oom:
    {
        FgirDenseUnit *dst = &out->dense_units[base + i];
        flat_fgir_dense_table_free(&dst->pool);
        flat_fgir_dense_table_free(&dst->slots);
        flat_fgir_dense_table_free(&dst->natives);
        flat_fgir_dense_table_free(&dst->defs);
        memset(dst, 0, sizeof(*dst));
    }
    snprintf(err, err_size, "out of memory while copying dense source unit catalog");
    return -1;
}

static void remap_dense_unit_indices(FgirProgram *mod, int base) {
    int i;
    if (!mod || base == 0) return;
    for (i = 0; i < mod->block_count; i++) mod->blocks[i].dense_unit_index += base;
}

static int merge_module(FgirProgram *out, const FgirProgram *mod, const char *as_prefix, char *err,
                        size_t err_size) {
    char prefix_body[FGIR_MAX_LABEL];
    char (*prim)[FGIR_MAX_LABEL] = NULL;
    int n_prim = 0;
    int i, j;
    int rc = 0;

    prefix_body_from_as(as_prefix, prefix_body, sizeof prefix_body);
    for (i = 0; i < mod->block_count; i++) {
        if (is_primary_block_label(mod->blocks[i].label)) {
            n_prim++;
        }
    }
    if (n_prim > 0) {
        prim = calloc((size_t)n_prim, sizeof(*prim));
        if (!prim) {
            snprintf(err, err_size, "out of memory");
            return -1;
        }
        n_prim = 0;
        for (i = 0; i < mod->block_count; i++) {
            if (is_primary_block_label(mod->blocks[i].label)) {
                snprintf(prim[n_prim], FGIR_MAX_LABEL, "%s", mod->blocks[i].label);
                n_prim++;
            }
        }
    }

    for (i = 0; i < mod->block_count; i++) {
        FgirBlock b;
        char glab[FGIR_MAX_LABEL];

        globalize_block_label(mod->blocks[i].label, prefix_body, prim, n_prim, glab, sizeof glab);
        memset(&b, 0, sizeof b);
        if (flat_fgir_block_clone(&b, &mod->blocks[i]) != 0) {
            snprintf(err, err_size, "out of memory while preparing imported FGIR block");
            rc = -1;
            break;
        }
        snprintf(b.label, sizeof b.label, "%s", glab);
        for (j = 0; j < b.instr_count; j++) {
            maybe_rewrite_ref(b.instr[j].call_target, sizeof b.instr[j].call_target, prefix_body,
                              prim, n_prim);
            maybe_rewrite_ref(b.instr[j].foreach_block, sizeof b.instr[j].foreach_block, prefix_body,
                              prim, n_prim);
        }
        if (append_block(out, &b, err, err_size) != 0) {
            free(b.instr);
            rc = -1;
            break;
        }
        free(b.instr);
    }
    free(prim);
    return rc;
}

static int merge_fmod_unit(FgirProgram *out, const FgirProgram *mod, char *err, size_t err_size) {
    int i;

    for (i = 0; i < mod->function_count; i++) {
        if (out->function_count >= FGIR_MAX_FUNCTIONS) {
            snprintf(err, err_size, "too many functions after fmod link");
            return -1;
        }
        if (flat_fgir_reserve_functions(out, (size_t)out->function_count + 1u) != 0) {
            snprintf(err, err_size, "out of memory while growing FGIR functions after fmod link");
            return -1;
        }
        out->functions[out->function_count++] = mod->functions[i];
    }
    for (i = 0; i < mod->block_count; i++) {
        if (append_block(out, &mod->blocks[i], err, err_size) != 0) return -1;
    }
    return 0;
}

static int merge_entry(FgirProgram *out, const FgirProgram *entry, char *err, size_t err_size) {
    int i;
    for (i = 0; i < entry->function_count; i++) {
        if (out->function_count >= FGIR_MAX_FUNCTIONS) {
            snprintf(err, err_size, "too many functions after link");
            return -1;
        }
        if (flat_fgir_reserve_functions(out, (size_t)out->function_count + 1u) != 0) {
            snprintf(err, err_size, "out of memory while growing FGIR functions after link");
            return -1;
        }
        out->functions[out->function_count++] = entry->functions[i];
    }
    for (i = 0; i < entry->block_count; i++) {
        if (append_block(out, &entry->blocks[i], err, err_size) != 0) return -1;
    }
    for (i = 0; i < entry->schema_count; i++) {
        if (out->schema_count >= FGIR_SCHEMA_MAX) {
            snprintf(err, err_size, "too many schemas after link");
            return -1;
        }
        if (flat_fgir_reserve_schemas(out, (size_t)out->schema_count + 1u) != 0) {
            snprintf(err, err_size, "out of memory while growing FGIR schemas after link");
            return -1;
        }
        out->schemas[out->schema_count] = entry->schemas[i];
        out->schema_count++;
    }
    return 0;
}

static int prepare_unit_decls(FgirProgram *mod, const char *path, int *unit_index_out, char *err,
                              size_t err_size) {
    FlatOptionalNativeDecl decls[FGIR_MAX_OPTIONAL_NATIVES];
    int decl_count = 0;
    int i;

    if (flat_native_use_scan_file(path, decls, FGIR_MAX_OPTIONAL_NATIVES, &decl_count, err,
                                  err_size) != 0) {
        return -1;
    }
    if (flat_native_use_add_unit(mod, decls, decl_count, unit_index_out, err, err_size) != 0) {
        return -1;
    }
    for (i = 0; i < mod->block_count; i++) {
        mod->blocks[i].native_unit_index = *unit_index_out;
    }
    return 0;
}

static int attach_unit_to_out(FgirProgram *out, const FgirProgram *mod, int *out_ui, char *err,
                              size_t err_size) {
    const FgirNativeUnit *u = &mod->native_units[0];
    return flat_native_use_add_unit(out, u->decls, u->decl_count, out_ui, err, err_size);
}

int flat_link_program(const char *entry_path, const FlatLinkOptions *opts, FgirProgram *out,
                      FlatLinkReport *report, char *err, size_t err_size) {
    FlatModEntry *mods = NULL;
    FlatFmodUse *fmods = NULL;
    int mod_count = 0;
    int fmod_count = 0;
    int fmod_linked = 0;
    FgirProgram *mod = NULL;
    int i;
    int rc = -1;

    if (!entry_path || !out) {
        return -1;
    }
    /* flat_link_program accepts a zero-initialized or previously used FGIR.
     * Release prior dynamic block/instruction/schema storage before rebuilding it. */
    flat_fgir_free(out);
    memset(out, 0, sizeof *out);
    out->main_index = -1;

    mods = (FlatModEntry *)calloc(FLAT_LINK_MAX_MODULES, sizeof *mods);
    fmods = (FlatFmodUse *)calloc(32u, sizeof *fmods);
    if (!mods || !fmods) {
        snprintf(err, err_size, "out of memory");
        goto cleanup;
    }
    if (discover_modules(entry_path, opts, mods, &mod_count, err, err_size) != 0) {
        goto cleanup;
    }
    if (scan_header_fmod_uses(entry_path, opts, fmods, 32, &fmod_count, err, err_size) != 0) {
        goto cleanup;
    }
    fmod_linked = fmod_count;

    /*
     * A source without imports can be parsed directly into the final output.
     * The old path allocated two additional, fully-sized FgirProgram objects
     * (one reusable module scratch and one entry program) even when neither
     * was needed. FGIR block/instruction storage is capacity-managed, and this
     * path also avoids allocating an otherwise empty scratch program.
     */
    if (mod_count == 0 && fmod_count == 0) {
        int unit_index;
        if (flat_parse_unit(entry_path, 1, out, err, err_size) != 0) goto cleanup;
        if (prepare_unit_decls(out, entry_path, &unit_index, err, err_size) != 0) goto cleanup;
    } else {
        mod = (FgirProgram *)calloc(1, sizeof(FgirProgram));
        if (!mod) {
            snprintf(err, err_size, "out of memory");
            goto cleanup;
        }

        for (i = 0; i < fmod_count; i++) {
            char canonical[FLAT_PORT_PATH_MAX];
            char try_rel[FLAT_PORT_PATH_MAX];
            char e2[256];
            int local_ui;
            int out_ui;

            flat_fgir_free(mod);
            memset(mod, 0, sizeof *mod);
            mod->main_index = -1;
            if (resolve_use_path(entry_path, fmods[i].quoted, canonical, try_rel, sizeof try_rel, e2,
                                 sizeof e2) != 0) {
                snprintf(err, err_size, "%s:%d: use fmod: %s", entry_path, fmods[i].line_no, e2);
                goto cleanup;
            }
            if (flat_parse_unit(canonical, 0, mod, err, err_size) != 0) goto cleanup;
            {
                int dense_base;
                if (append_dense_units(out, mod, &dense_base, err, err_size) != 0) goto cleanup;
                remap_dense_unit_indices(mod, dense_base);
            }
            if (!mod->mod_id_set) {
                snprintf(err, err_size, "%s: mod('id') missing in fmod unit", canonical);
                goto cleanup;
            }
            if (flat_func_prepare_fmod_unit(mod, fmods[i].ident, err, err_size) != 0) {
                char detail[512];
                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s: %s", canonical, detail);
                goto cleanup;
            }
            if (prepare_unit_decls(mod, canonical, &local_ui, err, err_size) != 0) goto cleanup;
            if (attach_unit_to_out(out, mod, &out_ui, err, err_size) != 0) goto cleanup;
            for (local_ui = 0; local_ui < mod->block_count; local_ui++) {
                mod->blocks[local_ui].native_unit_index = out_ui;
            }
            if (merge_fmod_unit(out, mod, err, err_size) != 0) goto cleanup;
        }

        for (i = 0; i < mod_count; i++) {
            int local_ui;
            int out_ui;

            flat_fgir_free(mod);
            memset(mod, 0, sizeof *mod);
            mod->main_index = -1;
            if (flat_parse_unit(mods[i].canonical, 0, mod, err, err_size) != 0) goto cleanup;
            {
                int dense_base;
                if (append_dense_units(out, mod, &dense_base, err, err_size) != 0) goto cleanup;
                remap_dense_unit_indices(mod, dense_base);
            }
            if (prepare_unit_decls(mod, mods[i].canonical, &local_ui, err, err_size) != 0) goto cleanup;
            if (attach_unit_to_out(out, mod, &out_ui, err, err_size) != 0) goto cleanup;
            for (local_ui = 0; local_ui < mod->block_count; local_ui++) {
                mod->blocks[local_ui].native_unit_index = out_ui;
            }
            if (merge_module(out, mod, mods[i].prefix, err, err_size) != 0) goto cleanup;
        }

        /* Reuse the module scratch for the entry instead of allocating a third
         * full FgirProgram while both the output and scratch are live. */
        flat_fgir_free(mod);
        memset(mod, 0, sizeof *mod);
        mod->main_index = -1;
        if (flat_parse_unit(entry_path, 1, mod, err, err_size) != 0) goto cleanup;
        {
            int dense_base;
            if (append_dense_units(out, mod, &dense_base, err, err_size) != 0) goto cleanup;
            remap_dense_unit_indices(mod, dense_base);
        }
        {
            int local_ui;
            int out_ui;

            if (prepare_unit_decls(mod, entry_path, &local_ui, err, err_size) != 0) goto cleanup;
            if (attach_unit_to_out(out, mod, &out_ui, err, err_size) != 0) goto cleanup;
            for (local_ui = 0; local_ui < mod->block_count; local_ui++) {
                mod->blocks[local_ui].native_unit_index = out_ui;
            }
        }
        if (merge_entry(out, mod, err, err_size) != 0) goto cleanup;
        out->jump_block_max_global = mod->jump_block_max_global;
        out->jump_block_max_global_set = mod->jump_block_max_global_set;
        out->runtime_limits = mod->runtime_limits;
        out->runtime_limits_mask = mod->runtime_limits_mask;
    }

    {
        int fnat_rc = flat_native_use_build_fnat_union(out);
        if (fnat_rc == -1) {
            snprintf(err, err_size, "too many optional native modules in program");
            goto cleanup;
        }
        if (fnat_rc != 0) {
            snprintf(err, err_size, "out of memory while building optional native manifest");
            goto cleanup;
        }
    }
    flat_func_reclassify_program(out);
    if (flat_native_use_validate_program(out, err, err_size) != 0) goto cleanup;
    if (flat_func_resolve_call_sites(out, err, err_size) != 0) goto cleanup;
    if (flat_func_lower_program(out, err, err_size) != 0) goto cleanup;
    if (flat_func_validate_program(out, err, err_size) != 0) goto cleanup;

    if (out->main_index < 0) {
        snprintf(err, err_size, "%s: missing #main", entry_path);
        goto cleanup;
    }

    if (report) {
        memset(report, 0, sizeof *report);
        report->units = out->native_unit_count;
        report->fmod = fmod_linked;
    }
    rc = 0;

cleanup:
    if (mod) {
        flat_fgir_free(mod);
        free(mod);
    }
    if (rc != 0) flat_fgir_free(out);
    free(fmods);
    free(mods);
    return rc;
}
