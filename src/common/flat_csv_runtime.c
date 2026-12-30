#include "flat_csv_runtime.h"
#include "flat_runtime_limits.h"

#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

/* Default field cap when no collection pool is available (column probe). */
#define FLAT_CSV_SAMPLE_SZ 65536
#define FLAT_CSV_ARENA_SZ 262144
#define FLAT_CSV_RECORD_SZ 65536
#define FLAT_CSV_MAX_VIEWS 128

static int32_t csv_field_limit(const FlatCollectionPool *coll) {
    int32_t lim;

    if (!coll) {
        return FLAT_LIST_MAX_ELEMS;
    }
    lim = flat_coll_limit_list_elems(coll);
    return lim > 0 ? lim : FLAT_LIST_MAX_ELEMS;
}

typedef struct CsvFieldScratch {
    char **fields;
    size_t *lens;
    int32_t cap;
} CsvFieldScratch;

static int csv_field_scratch_reserve(CsvFieldScratch *sc, int32_t cap) {
    char **fields;
    size_t *lens;

    if (!sc || cap <= 0 ||
        (size_t)cap > SIZE_MAX / sizeof(char *) ||
        (size_t)cap > SIZE_MAX / sizeof(size_t)) {
        return -1;
    }
    if (sc->cap >= cap && sc->fields && sc->lens) {
        return 0;
    }
    fields = calloc((size_t)cap, sizeof(char *));
    lens = calloc((size_t)cap, sizeof(size_t));
    if (!fields || !lens) {
        free(fields);
        free(lens);
        return -1;
    }
    if (sc->fields && sc->lens && sc->cap > 0) {
        size_t keep = (size_t)(sc->cap < cap ? sc->cap : cap);
        memcpy(fields, sc->fields, keep * sizeof(char *));
        memcpy(lens, sc->lens, keep * sizeof(size_t));
    }
    free(sc->fields);
    free(sc->lens);
    sc->fields = fields;
    sc->lens = lens;
    sc->cap = cap;
    return 0;
}

static int csv_field_scratch_init(CsvFieldScratch *sc, int32_t field_limit,
                                  size_t record_len) {
    size_t needed = record_len < (size_t)INT32_MAX ? record_len + 1 : (size_t)INT32_MAX;
    int32_t cap;

    if (!sc || field_limit <= 0) {
        return -1;
    }
    if (needed > (size_t)field_limit) {
        needed = (size_t)field_limit;
    }
    cap = (int32_t)(needed > 0 ? needed : 1);
    return csv_field_scratch_reserve(sc, cap);
}

static void csv_field_scratch_free(CsvFieldScratch *sc) {
    if (!sc) {
        return;
    }
    free(sc->fields);
    free(sc->lens);
    memset(sc, 0, sizeof *sc);
}

typedef struct {
    unsigned char in_use;
    uint32_t id, parent_id, root_id;
    int x, y, width, height, cursor_row;
    int kind;
    char **obj_headers;
    int obj_header_count;
} FlatCsvView;

typedef struct { int x, y; char *value; } FlatCsvGridCell;

typedef struct {
    unsigned char in_use;
    FlatCsvSessionKind kind;
    uint32_t fp_id;
    uint32_t id;
    FlatCsvFormat fmt;
    long pos;
    int cursor_row;
    int cursor_col;
    int eof;
    int row_count_cached;
    int row_count;
    int cols_cached_row;
    int cols_count;
    long *line_offsets;
    int line_offset_count;
    int line_offset_cap;
    char *write_buf;
    size_t write_len;
    size_t write_cap;
    char *text_buf;
    size_t text_len;
    int text_mode;
    int writer_mode; /* 0 unset, 1 sequential, 2 grid */
    FlatCsvGridCell *grid_cells;
    int grid_count, grid_cap;
    int grid_serialized;
    char **obj_headers;
    int obj_header_count;
} FlatCsvSession;

static void csv_headers_free(char **headers, int count);

struct FlatCsvRuntime {
    FlatCsvSession sessions[FLAT_CSV_MAX_SESSIONS];
    FlatCsvView views[FLAT_CSV_MAX_VIEWS];
    uint32_t next_id;
};

static int csv_reader_cols_at_internal(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int row, int *out_cols);

static int read_allowed_mode(FlatFileMode mode) {
    return mode == FLAT_FILE_MODE_READ || mode == FLAT_FILE_MODE_RDWR;
}

static int write_allowed_mode(FlatFileMode mode) {
    return mode == FLAT_FILE_MODE_CREATE || mode == FLAT_FILE_MODE_WRITE_AT0 ||
           mode == FLAT_FILE_MODE_RDWR;
}

static FlatCsvSession *sess_by_id(FlatCsvRuntime *rt, uint32_t sid) {
    int i;
    if (!rt || sid < 1) {
        return NULL;
    }
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) {
        if (rt->sessions[i].in_use && rt->sessions[i].id == sid) {
            return &rt->sessions[i];
        }
    }
    return NULL;
}

static void sess_clear(FlatCsvSession *s) {
    if (!s) {
        return;
    }
    int i;
    for (i = 0; i < s->obj_header_count; i++) free(s->obj_headers[i]);
    free(s->obj_headers);
    free(s->line_offsets);
    free(s->write_buf);
    free(s->text_buf);
    if (s->grid_cells) { int i; for (i = 0; i < s->grid_count; i++) free(s->grid_cells[i].value); }
    free(s->grid_cells);
    memset(s, 0, sizeof *s);
}

FlatCsvRuntime *flat_csv_runtime_create(void) {
    FlatCsvRuntime *rt = calloc(1, sizeof *rt);
    if (rt) {
        rt->next_id = 1;
    }
    return rt;
}

void flat_csv_runtime_destroy(FlatCsvRuntime *rt) {
    int i;
    if (!rt) {
        return;
    }
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) sess_clear(&rt->sessions[i]);
    for (i = 0; i < FLAT_CSV_MAX_VIEWS; i++) {
        csv_headers_free(rt->views[i].obj_headers, rt->views[i].obj_header_count);
    }
    free(rt);
}

int flat_csv_fp_busy(const FlatCsvRuntime *rt, uint32_t fp_id) {
    int i;
    if (!rt) {
        return 0;
    }
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) {
        if (rt->sessions[i].in_use && rt->sessions[i].fp_id == fp_id) {
            return 1;
        }
    }
    return 0;
}

int flat_csv_session_live(const FlatCsvRuntime *rt, uint32_t id, int *out_kind) {
    int i;
    if (!rt || !out_kind) {
        return 0;
    }
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) {
        if (rt->sessions[i].in_use && rt->sessions[i].id == id) {
            *out_kind = (int)rt->sessions[i].kind;
            return 1;
        }
    }
    return 0;
}

int flat_csv_fp_session_kind(const FlatCsvRuntime *rt, uint32_t fp_id) {
    int i;
    if (!rt) {
        return 0;
    }
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) {
        if (rt->sessions[i].in_use && rt->sessions[i].fp_id == fp_id) {
            return (int)rt->sessions[i].kind;
        }
    }
    return 0;
}

static int panic_msg(char *panic, size_t panic_sz, const char *msg) {
    if (panic && panic_sz) {
        snprintf(panic, panic_sz, "%s", msg);
    }
    return -1;
}

static FILE *sess_fp(const FlatCsvSession *s, FlatFileTable *files) {
    if (!s || !files) {
        return NULL;
    }
    return flat_file_fp(files, s->fp_id);
}

static long file_data_start(FlatCsvFormat *fmt, FILE *fp) {
    unsigned char b[3];
    if (fmt->encoding == FLAT_CSV_ENC_UTF8_BOM) {
        long cur = ftell(fp);
        if (fseek(fp, 0, SEEK_SET) == 0 && fread(b, 1, 3, fp) == 3 && b[0] == 0xef &&
            b[1] == 0xbb && b[2] == 0xbf) {
            return 3;
        }
        fseek(fp, cur, SEEK_SET);
    }
    return 0;
}

static int read_sample(FILE *fp, char *buf, size_t buf_sz, size_t *out_len) {
    size_t n;
    if (!fp || !buf || !out_len) {
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        return -1;
    }
    n = fread(buf, 1, buf_sz, fp);
    if (ferror(fp)) {
        return -1;
    }
    *out_len = n;
    return 0;
}

static void apply_detect(FlatCsvFormat *fmt, const char *sample, size_t sample_len) {
    FlatCsvEncoding enc;
    FlatCsvLineEnding le;
    char delim;
    const char *body;
    size_t body_len;
    char *decoded = NULL;

    flat_csv_detect_encoding((const unsigned char *)sample, sample_len, &enc);
    if (enc == FLAT_CSV_ENC_UTF16_LE || enc == FLAT_CSV_ENC_UTF16_BE) {
        if (flat_csv_utf16_to_utf8((const unsigned char *)sample, sample_len, enc, &decoded,
                                   &body_len) != 0) {
            decoded = NULL;
            body_len = 0;
        }
        body = decoded ? decoded : sample;
        if (!decoded) {
            body_len = sample_len;
        }
    } else {
        size_t bom = flat_csv_strip_utf8_bom((const unsigned char *)sample, sample_len);
        body = sample + bom;
        body_len = sample_len - bom;
    }
    flat_csv_detect_line_ending(body, body_len, &le);
    flat_csv_detect_delimiter(body, body_len, fmt->quote, &delim);
    free(decoded);
    if (fmt->separator_auto) {
        fmt->separator = delim;
    }
    if (fmt->line_ending_auto) {
        fmt->line_ending = le;
    }
    if (fmt->encoding_auto) {
        fmt->encoding = enc;
    }
}

static int sess_load_utf8_text(FlatCsvSession *s, FILE *fp, char *panic, size_t panic_sz) {
    unsigned char *raw = NULL;
    long sz;
    size_t n;

    if (!s || !fp) {
        return panic_msg(panic, panic_sz, "csv.reader");
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        return panic_msg(panic, panic_sz, "csv.reader");
    }
    sz = ftell(fp);
    if (sz < 0) {
        return panic_msg(panic, panic_sz, "csv.reader");
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        return panic_msg(panic, panic_sz, "csv.reader");
    }
    if (sz > 0) {
        raw = malloc((size_t)sz);
        if (!raw) {
            return panic_msg(panic, panic_sz, "csv.reader");
        }
        n = fread(raw, 1, (size_t)sz, fp);
        if ((long)n != sz) {
            free(raw);
            return panic_msg(panic, panic_sz, "csv.reader");
        }
    }
    if (flat_csv_utf16_to_utf8(raw, (size_t)sz, s->fmt.encoding, &s->text_buf, &s->text_len) !=
        0) {
        free(raw);
        return panic_msg(panic, panic_sz, "csv.reader");
    }
    free(raw);
    s->text_mode = 1;
    s->row_count_cached = 0;
    free(s->line_offsets);
    s->line_offsets = NULL;
    return 0;
}

static int sess_getc(FlatCsvSession *s, FILE *fp) {
    if (s->text_mode) {
        if ((size_t)s->pos >= s->text_len) {
            return EOF;
        }
        return (unsigned char)s->text_buf[(size_t)s->pos++];
    }
    return fgetc(fp);
}

static void sess_ungetc(FlatCsvSession *s, FILE *fp, int c) {
    if (c == EOF) {
        return;
    }
    if (s->text_mode) {
        if ((size_t)s->pos > 0) {
            s->pos--;
        }
        return;
    }
    ungetc(c, fp);
}

static long sess_tell(FlatCsvSession *s, FILE *fp) {
    if (s->text_mode) {
        return s->pos;
    }
    return ftell(fp);
}

static int sess_seek_set(FlatCsvSession *s, FILE *fp, long pos) {
    if (s->text_mode) {
        if (pos < 0 || (size_t)pos > s->text_len) {
            return -1;
        }
        s->pos = pos;
        return 0;
    }
    return fseek(fp, pos, SEEK_SET);
}

static int sess_ensure_detect(FlatCsvSession *s, FILE *fp) {
    char sample[FLAT_CSV_SAMPLE_SZ];
    size_t n;
    if (!s->fmt.separator_auto && !s->fmt.line_ending_auto && !s->fmt.encoding_auto &&
        !s->fmt.quote_auto) {
        return 0;
    }
    if (read_sample(fp, sample, sizeof sample, &n) != 0) {
        return -1;
    }
    apply_detect(&s->fmt, sample, n);
    return 0;
}

static int fp_busy_other(FlatCsvRuntime *rt, uint32_t fp_id) {
    return flat_csv_fp_busy(rt, fp_id);
}

static int alloc_slot(FlatCsvRuntime *rt) {
    int i;
    for (i = 0; i < FLAT_CSV_MAX_SESSIONS; i++) {
        if (!rt->sessions[i].in_use) {
            return i;
        }
    }
    return -1;
}

uint32_t flat_csv_reader_open(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t fp_id,
                              char *panic, size_t panic_sz) {
    FlatCsvSession *s;
    int slot;
    FILE *fp;

    if (!rt || !files || !flat_file_is_live(files, fp_id)) {
        panic_msg(panic, panic_sz, "csv.fp.closed");
        return 0;
    }
    if (!read_allowed_mode(files->slots[fp_id].mode)) {
        panic_msg(panic, panic_sz, "csv.reader.mode");
        return 0;
    }
    if (fp_busy_other(rt, fp_id)) {
        panic_msg(panic, panic_sz, "csv.fp.busy");
        return 0;
    }
    slot = alloc_slot(rt);
    if (slot < 0) {
        panic_msg(panic, panic_sz, "csv.reader");
        return 0;
    }
    fp = flat_file_fp(files, fp_id);
    s = &rt->sessions[slot];
    memset(s, 0, sizeof *s);
    s->in_use = 1;
    s->kind = FLAT_CSV_SESS_READER;
    s->fp_id = fp_id;
    s->id = rt->next_id++;
    flat_csv_format_init_auto(&s->fmt);
    if (sess_ensure_detect(s, fp) != 0) {
        sess_clear(s);
        panic_msg(panic, panic_sz, "csv.reader");
        return 0;
    }
    if (s->fmt.encoding == FLAT_CSV_ENC_UTF16_LE || s->fmt.encoding == FLAT_CSV_ENC_UTF16_BE) {
        if (sess_load_utf8_text(s, fp, panic, panic_sz) != 0) {
            sess_clear(s);
            return 0;
        }
        s->pos = 0;
    } else {
        s->pos = file_data_start(&s->fmt, fp);
    }
    s->cursor_row = 0;
    s->cursor_col = 0;
    flat_file_retain(files, fp_id);
    return s->id;
}

static int writer_truncate(FILE *fp) {
    if (!fp) {
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        return -1;
    }
#ifdef _WIN32
    if (_chsize(_fileno(fp), 0) != 0) {
        return -1;
    }
#else
    if (ftruncate(fileno(fp), 0) != 0) {
        return -1;
    }
#endif
    return 0;
}

uint32_t flat_csv_writer_open(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t fp_id,
                              char *panic, size_t panic_sz) {
    FlatCsvSession *s;
    int slot;
    FILE *fp;

    if (!rt || !files || !flat_file_is_live(files, fp_id)) {
        panic_msg(panic, panic_sz, "csv.fp.closed");
        return 0;
    }
    if (files->slots[fp_id].mode == FLAT_FILE_MODE_READ ||
        files->slots[fp_id].mode == FLAT_FILE_MODE_APPEND) {
        panic_msg(panic, panic_sz, "csv.writer.mode");
        return 0;
    }
    if (!write_allowed_mode(files->slots[fp_id].mode)) {
        panic_msg(panic, panic_sz, "csv.writer.mode");
        return 0;
    }
    if (fp_busy_other(rt, fp_id)) {
        panic_msg(panic, panic_sz, "csv.fp.busy");
        return 0;
    }
    slot = alloc_slot(rt);
    if (slot < 0) {
        panic_msg(panic, panic_sz, "csv.writer");
        return 0;
    }
    fp = flat_file_fp(files, fp_id);
    if (writer_truncate(fp) != 0) {
        panic_msg(panic, panic_sz, "csv.writer");
        return 0;
    }
    s = &rt->sessions[slot];
    memset(s, 0, sizeof *s);
    s->in_use = 1;
    s->kind = FLAT_CSV_SESS_WRITER;
    s->fp_id = fp_id;
    s->id = rt->next_id++;
    flat_csv_format_init_auto(&s->fmt);
    flat_file_retain(files, fp_id);
    return s->id;
}

int flat_csv_close(FlatCsvRuntime *rt, uint32_t sess_id, FlatFileTable *files, char *panic,
                   size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, sess_id);
    if (!s) {
        return panic_msg(panic, panic_sz, "csv.close");
    }
    {
        int i;
        for (i = 0; i < FLAT_CSV_MAX_VIEWS; i++) {
            if (rt->views[i].in_use && rt->views[i].root_id == sess_id) {
                return panic_msg(panic, panic_sz, "csv.view.open");
            }
        }
    }
    if (s->kind == FLAT_CSV_SESS_WRITER) {
        if (flat_csv_writer_flush(rt, sess_id, files, panic, panic_sz) != 0) {
            return -1;
        }
    }
    if (files) {
        flat_file_release(files, s->fp_id);
    }
    sess_clear(s);
    return 0;
}

static FlatCsvView *view_by_id(FlatCsvRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !id) return NULL;
    for (i = 0; i < FLAT_CSV_MAX_VIEWS; i++)
        if (rt->views[i].in_use && rt->views[i].id == id) return &rt->views[i];
    return NULL;
}

int flat_csv_view_resolve(FlatCsvRuntime *rt, uint32_t id, uint32_t *out_root,
                          int *out_x, int *out_y, int *out_width, int *out_height,
                          int *out_kind, int *out_cursor_row) {
    FlatCsvView *v = view_by_id(rt, id);
    FlatCsvSession *root;
    if (!v) {
        root = sess_by_id(rt, id);
        if (!root) return -1;
        if (out_root) *out_root = id;
        if (out_x) *out_x = 0;
        if (out_y) *out_y = 0;
        if (out_width) *out_width = -1;
        if (out_height) *out_height = -1;
        if (out_kind) *out_kind = (int)root->kind;
        if (out_cursor_row) *out_cursor_row = root->cursor_row;
        return 0;
    }
    root = sess_by_id(rt, v->root_id);
    if (!root) return -1;
    if (out_root) *out_root = v->root_id;
    if (out_x) *out_x = v->x;
    if (out_y) *out_y = v->y;
    if (out_width) *out_width = v->width;
    if (out_height) *out_height = v->height;
    if (out_kind) *out_kind = (int)root->kind;
    if (out_cursor_row) *out_cursor_row = v->cursor_row;
    return 0;
}

int flat_csv_view_set_cursor(FlatCsvRuntime *rt, uint32_t id, int cursor_row) {
    FlatCsvView *v = view_by_id(rt, id);
    if (!v || cursor_row < 0 || cursor_row > v->height) return -1;
    v->cursor_row = cursor_row;
    return 0;
}

int flat_csv_view_create(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t parent_id,
                         int x, int y, int width, int height, uint32_t *out_id,
                         char *panic, size_t panic_sz) {
    uint32_t root_id = parent_id;
    int px = 0, py = 0, pw = -1, ph = -1, kind = 0, i, slot = -1;
    FlatCsvSession *root;
    if (!rt || !out_id || x < 0 || y < 0 || width <= 0 || height <= 0)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    if (flat_csv_view_resolve(rt, parent_id, &root_id, &px, &py, &pw, &ph, &kind, NULL) != 0)
        return panic_msg(panic, panic_sz, "csv.id.invalid");
    root = sess_by_id(rt, root_id);
    if (!root) return panic_msg(panic, panic_sz, "csv.id.invalid");
    if (pw < 0 && root->kind == FLAT_CSV_SESS_READER) {
        int rows = 0, cols = 0, old_row = 0;
        flat_csv_reader_get_row(rt, root_id, &old_row);
        if (flat_csv_reader_rows(rt, files, root_id, &rows) != 0 ||
            flat_csv_reader_set_row(rt, files, root_id, 0, panic, panic_sz) != 0 ||
            flat_csv_reader_cols(rt, files, root_id, &cols) != 0) {
            flat_csv_reader_set_row(rt, files, root_id, old_row, NULL, 0);
            return panic_msg(panic, panic_sz, "csv.view.bounds");
        }
        flat_csv_reader_set_row(rt, files, root_id, old_row, NULL, 0);
        pw = cols; ph = rows;
    }
    if (px > INT_MAX - x || py > INT_MAX - y ||
        (long long)x + width > INT_MAX || (long long)y + height > INT_MAX ||
        (pw >= 0 && ((long long)x + width > pw || (long long)y + height > ph)))
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    for (i = 0; i < FLAT_CSV_MAX_VIEWS; i++) if (!rt->views[i].in_use) { slot = i; break; }
    if (slot < 0) return panic_msg(panic, panic_sz, "csv.view.limit");
    {
        FlatCsvView *v = &rt->views[slot];
        memset(v, 0, sizeof *v);
        v->in_use = 1;
        v->id = rt->next_id++;
        v->parent_id = parent_id;
        v->root_id = root_id;
        v->x = px + x;
        v->y = py + y;
        v->width = width;
        v->height = height;
        v->kind = kind;
        *out_id = v->id;
    }
    return 0;
}

int flat_csv_view_close(FlatCsvRuntime *rt, uint32_t view_id, char *panic, size_t panic_sz) {
    FlatCsvView *v = view_by_id(rt, view_id);
    int i;
    if (!v) return panic_msg(panic, panic_sz, "csv.id.invalid");
    for (i = 0; i < FLAT_CSV_MAX_VIEWS; i++)
        if (rt->views[i].in_use && rt->views[i].parent_id == view_id)
            return panic_msg(panic, panic_sz, "csv.view.children");
    csv_headers_free(v->obj_headers, v->obj_header_count);
    memset(v, 0, sizeof *v);
    return 0;
}

static int ensure_line_index(FlatCsvSession *s, FILE *fp) {
    long start;
    long mark;
    int cap;
    int in_quotes = 0;

    if (s->row_count_cached && s->line_offsets) {
        return 0;
    }
    start = s->text_mode ? 0 : file_data_start(&s->fmt, fp);
    mark = sess_tell(s, fp);
    if (start < 0 || mark < 0 || sess_seek_set(s, fp, start) != 0) {
        return -1;
    }
    cap = 32;
    s->line_offsets = malloc((size_t)cap * sizeof(long));
    if (!s->line_offsets) {
        (void)sess_seek_set(s, fp, mark);
        return -1;
    }
    s->line_offset_count = 0;
    s->line_offset_cap = cap;
    s->line_offsets[s->line_offset_count++] = start;
    for (;;) {
        int c = sess_getc(s, fp);
        if (c == EOF) {
            break;
        }
        if (in_quotes) {
            if (c == (unsigned char)s->fmt.quote) {
                int n = sess_getc(s, fp);
                if (n == (unsigned char)s->fmt.quote) {
                    continue;
                }
                if (n != EOF) {
                    sess_ungetc(s, fp, n);
                }
                in_quotes = 0;
            }
            continue;
        }
        if (c == (unsigned char)s->fmt.quote) {
            in_quotes = 1;
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r') {
                int n = sess_getc(s, fp);
                if (n != '\n' && n != EOF) {
                    sess_ungetc(s, fp, n);
                }
            }
            if (s->line_offset_count >= s->line_offset_cap) {
                int new_cap;
                long *grown;
                if (s->line_offset_cap > INT_MAX - 32) goto fail;
                new_cap = s->line_offset_cap + 32;
                if ((size_t)new_cap > SIZE_MAX / sizeof *grown) goto fail;
                grown = realloc(s->line_offsets, (size_t)new_cap * sizeof *grown);
                if (!grown) goto fail;
                s->line_offsets = grown;
                s->line_offset_cap = new_cap;
            }
            {
                long next = sess_tell(s, fp);
                if (next < 0) goto fail;
                s->line_offsets[s->line_offset_count++] = next;
            }
            continue;
        }
    }
    {
        int physical = 0;
        s->row_count = s->line_offset_count > 0 ? s->line_offset_count : 1;
        if (!s->text_mode &&
            flat_csv_count_physical_lines_file(fp, mark, s->fmt.line_ending, s->fmt.quote,
                                               &physical) == 0 &&
            physical > s->row_count) {
            s->row_count = physical;
        }
    }
    if (sess_seek_set(s, fp, mark) != 0) goto fail;
    s->row_count_cached = 1;
    return 0;

fail:
    free(s->line_offsets);
    s->line_offsets = NULL;
    s->line_offset_count = 0;
    s->line_offset_cap = 0;
    s->row_count = 0;
    s->row_count_cached = 0;
    (void)sess_seek_set(s, fp, mark);
    return -1;
}

static void csv_headers_free(char **headers, int count) {
    int i;
    for (i = 0; i < count; i++) free(headers[i]);
    free(headers);
}

int flat_csv_obj_headers_set(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t id,
                             const char *const *headers, int count, char *panic, size_t panic_sz) {
    uint32_t root; int x, y, width, height, kind, cursor, cols = 0, i, j;
    char **copy;
    FlatCsvSession *session;
    FlatCsvView *view;
    if (!rt || !headers || count < 1 || count > FLAT_OBJ_MAX_KEYS ||
        flat_csv_view_resolve(rt, id, &root, &x, &y, &width, &height, &kind, &cursor) != 0)
        return panic_msg(panic, panic_sz, "csv.setObjHeaders");
    if (width >= 0) {
        cols = width;
    } else if (kind == FLAT_CSV_SESS_READER) {
        if (csv_reader_cols_at_internal(rt, files, root, 0, &cols) != 0)
            return panic_msg(panic, panic_sz, "csv.setObjHeaders");
    } else {
        /* A root writer has no fixed width; its object headers define it. */
        cols = count;
    }
    if (kind != FLAT_CSV_SESS_READER && kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.setObjHeaders");
    if (count != cols) return panic_msg(panic, panic_sz, "csv.objHeaders.length");
    copy = (char **)calloc((size_t)count, sizeof(char *));
    if (!copy) return panic_msg(panic, panic_sz, "csv.setObjHeaders");
    for (i = 0; i < count; i++) {
        size_t len;
        if (!headers[i] || !headers[i][0]) { csv_headers_free(copy, i); return panic_msg(panic, panic_sz, "csv.objHeaders.empty"); }
        len = strlen(headers[i]);
        if (len > FLAT_OBJ_KEY_MAX) { csv_headers_free(copy, i); return panic_msg(panic, panic_sz, "csv.objHeaders.length"); }
        for (j = 0; j < i; j++) if (strcmp(headers[i], headers[j]) == 0) {
            csv_headers_free(copy, i); return panic_msg(panic, panic_sz, "csv.objHeaders.duplicate");
        }
        copy[i] = (char *)malloc(len + 1);
        if (!copy[i]) { csv_headers_free(copy, i); return panic_msg(panic, panic_sz, "csv.setObjHeaders"); }
        memcpy(copy[i], headers[i], len + 1);
    }
    view = view_by_id(rt, id);
    if (view) {
        csv_headers_free(view->obj_headers, view->obj_header_count);
        view->obj_headers = copy; view->obj_header_count = count;
    } else {
        session = sess_by_id(rt, id);
        if (!session) { csv_headers_free(copy, count); return panic_msg(panic, panic_sz, "csv.id.invalid"); }
        csv_headers_free(session->obj_headers, session->obj_header_count);
        session->obj_headers = copy; session->obj_header_count = count;
    }
    return 0;
}

int flat_csv_obj_headers_get(FlatCsvRuntime *rt, uint32_t id, int index, char *out, size_t out_sz) {
    FlatCsvView *view = view_by_id(rt, id);
    FlatCsvSession *session = view ? NULL : sess_by_id(rt, id);
    char **headers = view ? view->obj_headers : (session ? session->obj_headers : NULL);
    int count = view ? view->obj_header_count : (session ? session->obj_header_count : 0);
    if (!out || out_sz == 0 || index < 0 || index >= count || !headers || !headers[index]) return -1;
    snprintf(out, out_sz, "%s", headers[index]);
    return 0;
}

int flat_csv_obj_headers_count(FlatCsvRuntime *rt, uint32_t id) {
    FlatCsvView *view = view_by_id(rt, id);
    FlatCsvSession *session = view ? NULL : sess_by_id(rt, id);
    return view ? view->obj_header_count : (session ? session->obj_header_count : 0);
}

int flat_csv_reader_reset(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    FILE *fp;
    if (!s || s->kind != FLAT_CSV_SESS_READER) {
        return -1;
    }
    fp = sess_fp(s, files);
    if (!fp) {
        return -1;
    }
    s->cursor_row = 0;
    s->cursor_col = 0;
    s->eof = 0;
    s->cols_cached_row = -1;
    s->row_count_cached = 0;
    free(s->line_offsets);
    s->line_offsets = NULL;
    s->line_offset_count = 0;
    if (s->text_mode) {
        s->pos = 0;
    } else {
        s->pos = file_data_start(&s->fmt, fp);
    }
    return 0;
}

int flat_csv_reader_is_eof(const FlatCsvRuntime *rt, uint32_t rid, int *out_eof) {
    FlatCsvSession *s = sess_by_id((FlatCsvRuntime *)rt, rid);
    if (!s || s->kind != FLAT_CSV_SESS_READER || !out_eof) {
        return -1;
    }
    *out_eof = s->eof;
    return 0;
}

static int sess_with_detect_and_lines(FlatCsvSession *s, FlatFileTable *files) {
    FILE *fp = sess_fp(s, files);
    if (!fp) {
        return -1;
    }
    if (sess_ensure_detect(s, fp) != 0) {
        return -1;
    }
    if (ensure_line_index(s, fp) != 0) {
        return -1;
    }
    return 0;
}

int flat_csv_reader_rows(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int *out_rows) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    if (!s || s->kind != FLAT_CSV_SESS_READER || !out_rows) {
        return -1;
    }
    if (sess_with_detect_and_lines(s, files) != 0) {
        return -1;
    }
    *out_rows = s->row_count;
    return 0;
}

int flat_csv_reader_get_row(const FlatCsvRuntime *rt, uint32_t rid, int *out_row) {
    FlatCsvSession *s = sess_by_id((FlatCsvRuntime *)rt, rid);
    if (!s || s->kind != FLAT_CSV_SESS_READER || !out_row) {
        return -1;
    }
    *out_row = s->cursor_row;
    return 0;
}

int flat_csv_reader_get_col(const FlatCsvRuntime *rt, uint32_t rid, int *out_col) {
    FlatCsvSession *s = sess_by_id((FlatCsvRuntime *)rt, rid);
    if (!s || s->kind != FLAT_CSV_SESS_READER || !out_col) {
        return -1;
    }
    *out_col = s->cursor_col;
    return 0;
}

int flat_csv_reader_set_row(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int row,
                            char *panic, size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    if (!s || s->kind != FLAT_CSV_SESS_READER) {
        return panic_msg(panic, panic_sz, "csv.setRow");
    }
    if (row < 0) {
        return panic_msg(panic, panic_sz, "csv.setRow");
    }
    if (sess_with_detect_and_lines(s, files) != 0) {
        return panic_msg(panic, panic_sz, "csv.setRow");
    }
    if (row >= s->line_offset_count) {
        return panic_msg(panic, panic_sz, "csv.setRow");
    }
    s->cursor_row = row;
    s->cursor_col = 0;
    s->pos = s->line_offsets[row];
    s->cols_cached_row = -1;
    s->eof = 0;
    return 0;
}

static int read_record_into_buf(FILE *fp, FlatCsvSession *s, char *buf, size_t buf_sz,
                                size_t *out_len, int *at_eof) {
    size_t o = 0;
    int in_quotes = 0;
    int ended_by_line_ending = 0;
    *out_len = 0;
    *at_eof = 0;
    if (sess_seek_set(s, fp, s->pos) != 0) {
        return -1;
    }
    for (;;) {
        int c = sess_getc(s, fp);
        if (c == EOF) {
            *at_eof = 1;
            /* Commit the position after a final record without a line ending.
             * Otherwise the next csv.next() seeks back to the same record. */
            s->pos = sess_tell(s, fp);
            break;
        }
        if (in_quotes) {
            if (c == (unsigned char)s->fmt.quote) {
                int n = sess_getc(s, fp);
                if (n == (unsigned char)s->fmt.quote) {
                    /* Preserve CSV syntax for flat_csv_parse_record().  The
                     * parser, not this record reader, owns unquoting and
                     * escaped-quote decoding. */
                    if (buf_sz - o < 2) {
                        return -1;
                    }
                    buf[o++] = (char)c;
                    buf[o++] = (char)n;
                    continue;
                }
                if (n != EOF) {
                    sess_ungetc(s, fp, n);
                }
                if (o >= buf_sz) {
                    return -1;
                }
                buf[o++] = (char)c;
                in_quotes = 0;
                continue;
            }
            if (o >= buf_sz) {
                return -1;
            }
            buf[o++] = (char)c;
            continue;
        }
        if (c == (unsigned char)s->fmt.quote) {
            if (o >= buf_sz) {
                return -1;
            }
            buf[o++] = (char)c;
            in_quotes = 1;
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r') {
                int n = sess_getc(s, fp);
                if (n != '\n' && n != EOF) {
                    sess_ungetc(s, fp, n);
                }
            }
            s->pos = sess_tell(s, fp);
            ended_by_line_ending = 1;
            {
                int next = sess_getc(s, fp);
                if (next == EOF) {
                    *at_eof = 1;
                } else {
                    sess_ungetc(s, fp, next);
                }
            }
            break;
        }
        if (o >= buf_sz) {
            return -1;
        }
        buf[o++] = (char)c;
    }
    if (o == 0 && *at_eof && !ended_by_line_ending) {
        s->eof = 1;
        return 1;
    }
    *out_len = o;
    return 0;
}

static int parse_line_fields(FlatCsvSession *s, const char *rec, size_t rlen, int *out_count) {
    char arena_buf[FLAT_CSV_ARENA_SZ];
    FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
    CsvFieldScratch scratch = {0};
    size_t pos = 0;
    int nfields = 0;
    int rc = -1;

    /* cols() reports the physical row width; it is not itself a LIST result. */
    if (csv_field_scratch_init(&scratch, INT32_MAX, rlen) != 0 ||
        flat_csv_parse_record(rec, rlen, &pos, s->fmt.quote, s->fmt.separator, &arena,
                              scratch.fields, scratch.lens, (int)scratch.cap, &nfields) != 0) {
        goto done;
    }
    if (nfields == 0 && rlen == 0) {
        nfields = 1;
    }
    *out_count = nfields;
    if (s->cols_cached_row != s->cursor_row) {
        s->cols_count = nfields;
        s->cols_cached_row = s->cursor_row;
    }
    rc = 0;
done:
    csv_field_scratch_free(&scratch);
    return rc;
}

int flat_csv_reader_cols(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int *out_cols) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    char rec[FLAT_CSV_RECORD_SZ];
    size_t rlen;
    int at_eof = 0;
    int nfields;
    FILE *fp;
    long save_pos;

    if (!s || s->kind != FLAT_CSV_SESS_READER || !out_cols) {
        return -1;
    }
    if (s->cols_cached_row == s->cursor_row) {
        *out_cols = s->cols_count;
        return 0;
    }
    fp = sess_fp(s, files);
    if (!fp || sess_ensure_detect(s, fp) != 0) {
        return -1;
    }
    save_pos = s->pos;
    if (read_record_into_buf(fp, s, rec, sizeof rec, &rlen, &at_eof) != 0) {
        s->pos = save_pos;
        return -1;
    }
    s->pos = save_pos;
    if (parse_line_fields(s, rec, rlen, &nfields) != 0) {
        return -1;
    }
    *out_cols = nfields;
    return 0;
}

static int list_from_fields(FlatCollectionPool *coll, FlatStringPool *pool, char **fields,
                            size_t *lens, int from, int count, uint32_t *out_id) {
    FlatValue *items;
    int i;
    int32_t lim;

    if (!coll || count < 0) {
        return -1;
    }
    lim = csv_field_limit(coll);
    if (count > lim) {
        return -1;
    }
    if (count == 0) {
        return flat_list_empty(coll, pool, out_id);
    }
    items = calloc((size_t)count, sizeof(FlatValue));
    if (!items) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        uint32_t ref;
        if (flat_pool_alloc_copy(pool, fields[from + i], lens[from + i], &ref) != 0) {
            free(items);
            return -1;
        }
        if (flat_value_set_str_ref(&items[i], ref) != 0) {
            free(items);
            return -1;
        }
    }
    i = flat_list_build(coll, pool, items, count, out_id);
    free(items);
    return i;
}

int flat_csv_reader_next(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid,
                         FlatCollectionPool *coll, FlatStringPool *pool, uint32_t *out_list_id,
                         char *panic, size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    char rec[FLAT_CSV_RECORD_SZ];
    char arena_buf[FLAT_CSV_ARENA_SZ];
    FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
    CsvFieldScratch scratch;
    size_t pos = 0;
    int nfields = 0;
    size_t rlen;
    int at_eof = 0;
    FILE *fp;
    long save_pos;
    int rc = -1;

    memset(&scratch, 0, sizeof scratch);
    if (!s || s->kind != FLAT_CSV_SESS_READER || !coll || !pool || !out_list_id) {
        return panic_msg(panic, panic_sz, "csv.next");
    }
    if (s->eof) {
        goto done;
    }
    fp = sess_fp(s, files);
    if (!fp || sess_ensure_detect(s, fp) != 0) {
        goto done;
    }
    save_pos = s->pos;
    if (read_record_into_buf(fp, s, rec, sizeof rec, &rlen, &at_eof) == 1) {
        goto done;
    }
    if (csv_field_scratch_init(&scratch, csv_field_limit(coll), rlen) != 0) {
        s->pos = save_pos;
        goto done;
    }
    if (flat_csv_parse_record(rec, rlen, &pos, s->fmt.quote, s->fmt.separator, &arena,
                              scratch.fields, scratch.lens, (int)scratch.cap, &nfields) != 0) {
        goto done;
    }
    if (nfields > scratch.cap) {
        goto done;
    }
    if (nfields == 0) {
        nfields = 1;
        scratch.fields[0] = arena_buf;
        scratch.lens[0] = 0;
        arena_buf[0] = '\0';
    }
    if (list_from_fields(coll, pool, scratch.fields, scratch.lens, 0, nfields, out_list_id) != 0) {
        goto done;
    }
    s->cursor_row++;
    s->cursor_col = 0;
    s->cols_cached_row = -1;
    if (at_eof) {
        s->eof = 1;
    }
    rc = 0;
done:
    csv_field_scratch_free(&scratch);
    return rc != 0 ? panic_msg(panic, panic_sz, "csv.next") : 0;
}

int flat_csv_reader_next_cells(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int len,
                               FlatCollectionPool *coll, FlatStringPool *pool,
                               uint32_t *out_list_id, char *panic, size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    char rec[FLAT_CSV_RECORD_SZ];
    char arena_buf[FLAT_CSV_ARENA_SZ];
    FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
    CsvFieldScratch scratch = {0};
    size_t pos = 0;
    int nfields = 0;
    size_t rlen;
    int at_eof = 0;
    FILE *fp;
    long save_pos;

    if (!s || s->kind != FLAT_CSV_SESS_READER || len < 1 || !coll || !pool || !out_list_id) {
        return panic_msg(panic, panic_sz, "csv.nextCells");
    }
    fp = sess_fp(s, files);
    if (!fp || sess_ensure_detect(s, fp) != 0) {
        return panic_msg(panic, panic_sz, "csv.nextCells");
    }
    save_pos = s->pos;
    if (read_record_into_buf(fp, s, rec, sizeof rec, &rlen, &at_eof) != 0) {
        s->pos = save_pos;
        return panic_msg(panic, panic_sz, "csv.nextCells");
    }
    s->pos = save_pos;
    if (csv_field_scratch_init(&scratch, csv_field_limit(coll), rlen) != 0 ||
        flat_csv_parse_record(rec, rlen, &pos, s->fmt.quote, s->fmt.separator, &arena,
                              scratch.fields, scratch.lens, (int)scratch.cap, &nfields) != 0 ||
        s->cursor_col < 0 || s->cursor_col > nfields || len > nfields - s->cursor_col ||
        list_from_fields(coll, pool, scratch.fields, scratch.lens, s->cursor_col, len,
                         out_list_id) != 0) {
        csv_field_scratch_free(&scratch);
        return panic_msg(panic, panic_sz, "csv.nextCells");
    }
    csv_field_scratch_free(&scratch);
    s->cursor_col += len;
    return 0;
}

static int parse_row_at(FlatCsvSession *s, FILE *fp, int row, FlatCsvArena *arena,
                        CsvFieldScratch *scratch, int32_t field_limit, int *out_count) {
    char rec[FLAT_CSV_RECORD_SZ];
    size_t rlen = 0;
    int at_eof = 0;
    long save_pos;
    int save_row;
    int save_col;
    int save_eof;
    int save_cols_row;
    int save_cols_count;
    size_t pos = 0;

    if (!s->line_offsets || row < 0 || row >= s->line_offset_count || !arena) {
        return -1;
    }
    arena->used = 0;
    save_pos = s->pos;
    save_row = s->cursor_row;
    save_col = s->cursor_col;
    save_eof = s->eof;
    save_cols_row = s->cols_cached_row;
    save_cols_count = s->cols_count;
    s->cursor_row = row;
    s->cursor_col = 0;
    s->eof = 0;
    s->cols_cached_row = -1;
    s->pos = s->line_offsets[row];
    if (read_record_into_buf(fp, s, rec, sizeof rec, &rlen, &at_eof) != 0) {
        s->pos = save_pos;
        s->cursor_row = save_row;
        s->cursor_col = save_col;
        s->eof = save_eof;
        s->cols_cached_row = save_cols_row;
        s->cols_count = save_cols_count;
        return -1;
    }
    if (!scratch || csv_field_scratch_init(scratch, field_limit, rlen) != 0 ||
        flat_csv_parse_record(rec, rlen, &pos, s->fmt.quote, s->fmt.separator, arena,
                              scratch->fields, scratch->lens, (int)scratch->cap, out_count) != 0) {
        s->pos = save_pos;
        s->cursor_row = save_row;
        s->cursor_col = save_col;
        s->eof = save_eof;
        s->cols_cached_row = save_cols_row;
        s->cols_count = save_cols_count;
        return -1;
    }
    if (*out_count == 0 && rlen == 0) {
        *out_count = 1;
        scratch->fields[0] = arena->base;
        scratch->lens[0] = 0;
        arena->base[0] = '\0';
        arena->used = 1;
    }
    s->pos = save_pos;
    s->cursor_row = save_row;
    s->cursor_col = save_col;
    s->eof = save_eof;
    s->cols_cached_row = save_cols_row;
    s->cols_count = save_cols_count;
    return 0;
}

static int csv_reader_cols_at_internal(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid,
                                       int row, int *out_cols) {
    FlatCsvSession *session = sess_by_id(rt, rid);
    FILE *fp;
    char arena_buf[FLAT_CSV_ARENA_SZ];
    FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
    CsvFieldScratch scratch = {0};
    if (!session || session->kind != FLAT_CSV_SESS_READER || !out_cols || row < 0) return -1;
    fp = sess_fp(session, files);
    if (!fp || sess_with_detect_and_lines(session, files) != 0 ||
        parse_row_at(session, fp, row, &arena, &scratch, INT32_MAX, out_cols) != 0) {
        csv_field_scratch_free(&scratch);
        return -1;
    }
    csv_field_scratch_free(&scratch);
    return 0;
}

int flat_csv_reader_cols_at(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int row,
                            int *out_cols) {
    return csv_reader_cols_at_internal(rt, files, rid, row, out_cols);
}

int flat_csv_reader_get_cells(FlatCsvRuntime *rt, FlatFileTable *files, uint32_t rid, int x0,
                               int y0, int xLen, int yLen, int as_object,
                               FlatCollectionPool *coll, FlatStringPool *pool, uint32_t *out_coll_id,
                               int *out_is_object, char *panic, size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, rid);
    FILE *fp;
    int r;
    int y;
    int32_t field_lim;

    if (!s || s->kind != FLAT_CSV_SESS_READER || !coll || !pool || !out_coll_id || !out_is_object) {
        return panic_msg(panic, panic_sz, "csv.getCells");
    }
    field_lim = csv_field_limit(coll);

    if (xLen < 1 || yLen < 1) {
        return panic_msg(panic, panic_sz, "bounds");
    }
    if (field_lim <= 0 || x0 < 0 || xLen > field_lim || xLen > FLAT_CSV_RECORD_SZ + 1 ||
        yLen > field_lim || yLen > field_lim / xLen || x0 > field_lim ||
        xLen > field_lim - x0) {
        return panic_msg(panic, panic_sz, "csv.getCells");
    }
    fp = sess_fp(s, files);
    if (!fp || sess_with_detect_and_lines(s, files) != 0) {
        return panic_msg(panic, panic_sz, "csv.getCells");
    }
    if (y0 < 0 || x0 < 0 || yLen > s->line_offset_count || y0 > s->line_offset_count - yLen) {
        return panic_msg(panic, panic_sz, "bounds");
    }

    if (!as_object) {
        FlatValue *row_vals = calloc((size_t)yLen, sizeof(FlatValue));
        uint32_t *row_ids = calloc((size_t)yLen, sizeof(uint32_t));
        CsvFieldScratch scratch;
        char **selected = calloc((size_t)xLen, sizeof(char *));
        size_t *selected_lens = calloc((size_t)xLen, sizeof(size_t));
        char arena_buf[FLAT_CSV_ARENA_SZ];
        FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
        int rc = -1;
        int retained_rows = 0;

        memset(&scratch, 0, sizeof scratch);
        if (!row_vals || !row_ids || !selected || !selected_lens) {
            goto list_cells_done;
        }
        for (y = 0; y < yLen; y++) {
            int nfields = 0;
            int c;

            if (parse_row_at(s, fp, y0 + y, &arena, &scratch, field_lim, &nfields) != 0) {
                goto list_cells_done;
            }
            for (c = 0; c < xLen; c++) {
                int source = x0 + c;
                if (source < nfields) {
                    selected[c] = scratch.fields[source];
                    selected_lens[c] = scratch.lens[source];
                } else {
                    selected[c] = (char *)"";
                    selected_lens[c] = 0;
                }
            }
            if (list_from_fields(coll, pool, selected, selected_lens, 0, xLen, &row_ids[y]) != 0) {
                goto list_cells_done;
            }
            if (flat_value_set_list(&row_vals[y], row_ids[y]) != 0) {
                goto list_cells_done;
            }
            flat_value_retain(coll, pool, &row_vals[y]);
            retained_rows++;
        }
        if (yLen == 1) {
            *out_coll_id = row_ids[0];
            /* Transfer the retained row list to the caller. */
            retained_rows = 0;
        } else {
            if (flat_list_build(coll, pool, row_vals, yLen, out_coll_id) != 0) {
                goto list_cells_done;
            }
            for (y = 0; y < retained_rows; y++) {
                flat_value_release(coll, pool, &row_vals[y]);
            }
            retained_rows = 0;
        }
        *out_is_object = 0;
        rc = 0;
list_cells_done:
        for (y = 0; y < retained_rows; y++) {
            flat_value_release(coll, pool, &row_vals[y]);
        }
        csv_field_scratch_free(&scratch);
        free(selected_lens);
        free(selected);
        free(row_ids);
        free(row_vals);
        return rc != 0 ? panic_msg(panic, panic_sz, "csv.getCells") : 0;
    }

    {
        FlatValue *cols = calloc((size_t)xLen, sizeof(FlatValue));
        char (*key_bufs)[FLAT_OBJ_KEY_MAX + 1] = calloc((size_t)xLen, FLAT_OBJ_KEY_MAX + 1);
        FlatValue *cells = calloc((size_t)yLen, sizeof(FlatValue));
        CsvFieldScratch scratch;
        char arena_buf[FLAT_CSV_ARENA_SZ];
        FlatCsvArena arena = {arena_buf, sizeof arena_buf, 0};
        int rc = -1;

        memset(&scratch, 0, sizeof scratch);
        if (!cols || !key_bufs || !cells) {
            goto obj_cells_done;
        }
        for (r = 0; r < xLen; r++) {
            uint32_t col_id;

            snprintf(key_bufs[r], FLAT_OBJ_KEY_MAX + 1, "%d", r);
            for (y = 0; y < yLen; y++) {
                int nfields = 0;
                uint32_t ref;

                if (parse_row_at(s, fp, y0 + y, &arena, &scratch, field_lim, &nfields) != 0) {
                    goto obj_cells_done;
                }
                if (x0 + r >= nfields) {
                    if (flat_value_set_str_inline(&cells[y], "", 0) != 0) {
                        goto obj_cells_done;
                    }
                    continue;
                }
                if (flat_pool_alloc_copy(pool, scratch.fields[x0 + r], scratch.lens[x0 + r],
                                         &ref) != 0) {
                    goto obj_cells_done;
                }
                if (flat_value_set_str_ref(&cells[y], ref) != 0) {
                    goto obj_cells_done;
                }
            }
            if (flat_list_build(coll, pool, cells, yLen, &col_id) != 0) {
                goto obj_cells_done;
            }
            if (flat_value_set_list(&cols[r], col_id) != 0) {
                goto obj_cells_done;
            }
            flat_value_retain(coll, pool, &cols[r]);
        }
        if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])key_bufs, cols, xLen,
                           out_coll_id) != 0) {
            goto obj_cells_done;
        }
        *out_is_object = 1;
        rc = 0;
obj_cells_done:
        if (cols) {
            for (r = 0; r < xLen; r++) {
                if (rc != 0) {
                    flat_value_release(coll, pool, &cols[r]);
                }
            }
        }
        csv_field_scratch_free(&scratch);
        free(cells);
        free(key_bufs);
        free(cols);
        return rc != 0 ? panic_msg(panic, panic_sz, "csv.getCells") : 0;
    }
}

static int format_set_common(FlatCsvSession *s, const char *val, int kind, char *panic,
                             size_t panic_sz) {
    int clear = 0;
    if (!s) {
        return panic_msg(panic, panic_sz, "csv.set");
    }
    if (kind == 0) {
        char sep;
        if (flat_csv_parse_separator_setting(val, &sep, &clear) != 0) {
            return panic_msg(panic, panic_sz, "csv.setSeparator");
        }
        if (clear) {
            s->fmt.separator_auto = 1;
        } else {
            s->fmt.separator = sep;
            s->fmt.separator_auto = 0;
        }
    } else if (kind == 1) {
        FlatCsvLineEnding le;
        if (flat_csv_parse_line_endings_setting(val, &le, &clear) != 0) {
            return panic_msg(panic, panic_sz, "csv.setLineEndings");
        }
        if (clear) {
            s->fmt.line_ending_auto = 1;
            s->row_count_cached = 0;
        } else {
            s->fmt.line_ending = le;
            s->fmt.line_ending_auto = 0;
            s->row_count_cached = 0;
        }
    } else if (kind == 2) {
        FlatCsvEncoding enc;
        if (flat_csv_parse_encoding_setting(val, &enc, &clear) != 0) {
            return panic_msg(panic, panic_sz, "csv.setEncoding");
        }
        if (clear) {
            s->fmt.encoding_auto = 1;
        } else {
            s->fmt.encoding = enc;
            s->fmt.encoding_auto = 0;
        }
    } else {
        char q;
        if (flat_csv_parse_quote_setting(val, &q, &clear) != 0) {
            return panic_msg(panic, panic_sz, "csv.setQuote");
        }
        if (clear) {
            s->fmt.quote_auto = 1;
            s->fmt.quote = '"';
        } else {
            s->fmt.quote = q;
            s->fmt.quote_auto = 0;
        }
    }
    return 0;
}

int flat_csv_format_set_separator(FlatCsvRuntime *rt, uint32_t sess_id, const char *val, char *panic,
                                  size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, sess_id);
    return format_set_common(s, val, 0, panic, panic_sz);
}

int flat_csv_format_set_line_endings(FlatCsvRuntime *rt, uint32_t sess_id, const char *val,
                                     char *panic, size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, sess_id);
    return format_set_common(s, val, 1, panic, panic_sz);
}

int flat_csv_format_set_encoding(FlatCsvRuntime *rt, uint32_t sess_id, const char *val, char *panic,
                                 size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, sess_id);
    return format_set_common(s, val, 2, panic, panic_sz);
}

int flat_csv_format_set_quote(FlatCsvRuntime *rt, uint32_t sess_id, const char *val, char *panic,
                              size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, sess_id);
    return format_set_common(s, val, 3, panic, panic_sz);
}

static int writer_append(FlatCsvSession *s, const char *data, size_t len) {
    size_t needed;
    size_t ncap;
    char *nu;
    if (!s || (len && !data) || len > SIZE_MAX - s->write_len) return -1;
    needed = s->write_len + len;
    if (needed > s->write_cap) {
        ncap = s->write_cap ? s->write_cap : 4096;
        while (ncap < needed) {
            if (ncap > SIZE_MAX / 2) {
                ncap = needed;
                break;
            }
            ncap *= 2;
        }
        if (ncap < needed) return -1;
        nu = realloc(s->write_buf, ncap);
        if (!nu) return -1;
        s->write_buf = nu;
        s->write_cap = ncap;
    }
    if (len) memcpy(s->write_buf + s->write_len, data, len);
    s->write_len = needed;
    return 0;
}

/* Duplicate a FlatL string without imposing flat_value_get_cstr()'s caller buffer size. */
static char *csv_value_dup(const FlatValue *v, const FlatStringPool *pool) {
    const uint8_t *bytes;
    size_t len;
    char *copy;
    if (!v) return NULL;
    if (v->tag == VAL_STR_INLINE) {
        bytes = (const uint8_t *)v->u.ins.bytes;
        len = v->u.ins.len;
    } else if (v->tag == VAL_STR_REF) {
        bytes = flat_pool_read(pool, v->u.ref_id, &len);
        if (!bytes) return NULL;
    } else {
        return NULL;
    }
    if (len == SIZE_MAX) return NULL;
    copy = (char *)malloc(len + 1);
    if (!copy) return NULL;
    if (len) memcpy(copy, bytes, len);
    copy[len] = '\0';
    return copy;
}

static void csv_free_fields(char **fields, int count) {
    int i;
    if (!fields) return;
    for (i = 0; i < count; i++) free(fields[i]);
}

/* Allocate enough room for the worst case (every byte quoted and doubled). */
static int csv_serialize_row_alloc(const char **fields, const size_t *lens, int count,
                                   char delim, char quote, FlatCsvLineEnding le,
                                   char **out, size_t *out_len) {
    size_t cap = 0, le_len, n;
    const char *le_bytes;
    char *buf;
    int i;
    if (!fields || !lens || !out || !out_len || count < 0) return -1;
    *out = NULL;
    *out_len = 0;
    for (i = 0; i < count; i++) {
        if (lens[i] > (SIZE_MAX - 2) / 2) return -1;
        n = lens[i] * 2 + 2;
        if (n > SIZE_MAX - cap) return -1;
        cap += n;
    }
    if (count > 1) {
        n = (size_t)(count - 1);
        if (n > SIZE_MAX - cap) return -1;
        cap += n;
    }
    le_bytes = flat_csv_le_bytes(le, &le_len);
    (void)le_bytes;
    if (le_len > SIZE_MAX - cap) return -1;
    cap += le_len;
    /* flat_csv_serialize_row() requires one spare byte beyond emitted data. */
    if (cap == SIZE_MAX) return -1;
    cap++;
    if (cap == 0) cap = 1;
    buf = (char *)malloc(cap);
    if (!buf) return -1;
    if (flat_csv_serialize_row(fields, lens, count, delim, quote, le, buf, cap, out_len) != 0) {
        free(buf);
        return -1;
    }
    *out = buf;
    return 0;
}

int flat_csv_writer_write_rows(FlatCsvRuntime *rt, uint32_t wid, const FlatValue *rows_val,
                               FlatCollectionPool *coll, FlatStringPool *pool, char *panic,
                               size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, wid);
    int nrows, r;
    if (!s || s->kind != FLAT_CSV_SESS_WRITER || rows_val->tag != VAL_LIST || s->writer_mode == 2)
        return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (flat_list_len(coll, rows_val->u.coll_id, &nrows) != 0)
        return panic_msg(panic, panic_sz, "csv.writeRows");
    s->writer_mode = 1;
    for (r = 0; r < nrows; r++) {
        FlatValue rowv;
        int ncols, c;
        const char **fields = NULL;
        size_t *lens = NULL;
        char **owned = NULL;
        char *line = NULL;
        size_t line_len = 0;
        if (flat_list_get(coll, rows_val->u.coll_id, r, &rowv) != 0 || rowv.tag != VAL_LIST ||
            flat_list_len(coll, rowv.u.coll_id, &ncols) != 0 || ncols < 0)
            return panic_msg(panic, panic_sz, "csv.writeRows");
        {
            size_t alloc_count = ncols > 0 ? (size_t)ncols : 1u;
            if (alloc_count > SIZE_MAX / sizeof *fields ||
                alloc_count > SIZE_MAX / sizeof *lens ||
                alloc_count > SIZE_MAX / sizeof *owned)
                return panic_msg(panic, panic_sz, "csv.writeRows");
            fields = malloc(alloc_count * sizeof *fields);
            lens = malloc(alloc_count * sizeof *lens);
            owned = calloc(alloc_count, sizeof *owned);
            if (!fields || !lens || !owned) goto rows_fail;
        }
        for (c = 0; c < ncols; c++) {
            FlatValue cell;
            if (flat_list_get(coll, rowv.u.coll_id, c, &cell) != 0 ||
                !(owned[c] = csv_value_dup(&cell, pool))) goto rows_fail;
            fields[c] = owned[c];
            lens[c] = strlen(owned[c]);
        }
        if (csv_serialize_row_alloc(fields, lens, ncols, s->fmt.separator, s->fmt.quote,
                                    s->fmt.line_ending, &line, &line_len) != 0 ||
            writer_append(s, line, line_len) != 0) goto rows_fail;
        free(line);
        csv_free_fields(owned, ncols);
        free(owned); free(fields); free(lens);
        s->writer_mode = 1;
        continue;
rows_fail:
        free(line);
        csv_free_fields(owned, ncols);
        free(owned); free(fields); free(lens);
        return panic_msg(panic, panic_sz, "csv.writeRows");
    }
    return 0;
}

int flat_csv_writer_write_cols(FlatCsvRuntime *rt, uint32_t wid, const FlatValue *cols_val,
                               FlatCollectionPool *coll, FlatStringPool *pool, char *panic,
                               size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, wid);
    int nkeys, nrows = -1, k;
    if (!s || s->kind != FLAT_CSV_SESS_WRITER || cols_val->tag != VAL_OBJECT || s->writer_mode == 2)
        return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (flat_obj_len(coll, cols_val->u.coll_id, &nkeys) != 0 || nkeys < 1 || nkeys > FLAT_OBJ_MAX_KEYS)
        return panic_msg(panic, panic_sz, "csv.writeCols");
    for (k = 0; k < nkeys; k++) {
        const char *key;
        FlatValue colv;
        int clen;
        if (flat_obj_entry_at(coll, cols_val->u.coll_id, k, &key, &colv) != 0 || colv.tag != VAL_LIST ||
            flat_list_len(coll, colv.u.coll_id, &clen) != 0)
            return panic_msg(panic, panic_sz, "csv.writeCols");
        if (nrows < 0) nrows = clen;
        else if (clen != nrows) return panic_msg(panic, panic_sz, "csv.writeCols.length");
    }
    s->writer_mode = 1;
    {
        const char *fields[FLAT_OBJ_MAX_KEYS];
        size_t lens[FLAT_OBJ_MAX_KEYS];
        char *line = NULL;
        size_t line_len = 0;
        for (k = 0; k < nkeys; k++) {
            const char *key;
            FlatValue colv;
            if (flat_obj_entry_at(coll, cols_val->u.coll_id, k, &key, &colv) != 0)
                return panic_msg(panic, panic_sz, "csv.writeCols");
            fields[k] = key;
            lens[k] = strlen(key);
        }
        if (csv_serialize_row_alloc(fields, lens, nkeys, s->fmt.separator, s->fmt.quote,
                                    s->fmt.line_ending, &line, &line_len) != 0 ||
            writer_append(s, line, line_len) != 0) {
            free(line);
            return panic_msg(panic, panic_sz, "csv.writeCols");
        }
        free(line);
    }
    for (int r = 0; r < nrows; r++) {
        const char *fields[FLAT_OBJ_MAX_KEYS];
        size_t lens[FLAT_OBJ_MAX_KEYS];
        char *owned[FLAT_OBJ_MAX_KEYS];
        char *line = NULL;
        size_t line_len = 0;
        memset(owned, 0, sizeof owned);
        for (k = 0; k < nkeys; k++) {
            const char *key;
            FlatValue colv, cell;
            if (flat_obj_entry_at(coll, cols_val->u.coll_id, k, &key, &colv) != 0 ||
                flat_list_get(coll, colv.u.coll_id, r, &cell) != 0 ||
                !(owned[k] = csv_value_dup(&cell, pool))) goto cols_fail;
            fields[k] = owned[k];
            lens[k] = strlen(owned[k]);
        }
        if (csv_serialize_row_alloc(fields, lens, nkeys, s->fmt.separator, s->fmt.quote,
                                    s->fmt.line_ending, &line, &line_len) != 0 ||
            writer_append(s, line, line_len) != 0) goto cols_fail;
        free(line);
        csv_free_fields(owned, nkeys);
        s->writer_mode = 1;
        continue;
cols_fail:
        free(line);
        csv_free_fields(owned, nkeys);
        return panic_msg(panic, panic_sz, "csv.writeCols");
    }
    s->writer_mode = 1;
    return 0;
}


static int csv_writer_get_headers(FlatCsvRuntime *rt, uint32_t id, int width,
                                  char keys[FLAT_OBJ_MAX_KEYS][FLAT_OBJ_KEY_MAX + 1],
                                  int *out_count, int fallback_count, char *panic,
                                  size_t panic_sz, const char *op) {
    int configured = flat_csv_obj_headers_count(rt, id);
    int count = configured ? configured : fallback_count;
    int i;
    if (count < 1 || count > FLAT_OBJ_MAX_KEYS || (width >= 0 && count != width))
        return panic_msg(panic, panic_sz, "csv.objHeaders.length");
    for (i = 0; i < count; i++) {
        if (configured) {
            if (flat_csv_obj_headers_get(rt, id, i, keys[i], FLAT_OBJ_KEY_MAX + 1) != 0)
                return panic_msg(panic, panic_sz, op);
        } else {
            snprintf(keys[i], FLAT_OBJ_KEY_MAX + 1, "col%d", i);
        }
    }
    *out_count = count;
    return 0;
}

static int csv_temp_append(char **buf, size_t *len, size_t *cap, const char *data, size_t n) {
    size_t needed;
    char *p;
    if (n > SIZE_MAX - *len) return -1;
    needed = *len + n;
    if (needed > *cap) {
        size_t next = *cap ? *cap : 4096;
        while (next < needed) {
            if (next > SIZE_MAX / 2) { next = needed; break; }
            next *= 2;
        }
        p = realloc(*buf, next);
        if (!p) return -1;
        *buf = p;
        *cap = next;
    }
    memcpy(*buf + *len, data, n);
    *len = needed;
    return 0;
}

static int csv_grid_reserve(FlatCsvSession *s, int needed) {
    int cap;
    FlatCsvGridCell *grown;
    if (!s || needed < 0) return -1;
    if (needed <= s->grid_cap) return 0;
    cap = s->grid_cap > 0 ? s->grid_cap : 32;
    while (cap < needed) {
        if (cap > INT_MAX / 2) { cap = needed; break; }
        cap *= 2;
    }
    if ((size_t)cap > SIZE_MAX / sizeof *grown) return -1;
    grown = realloc(s->grid_cells, (size_t)cap * sizeof *grown);
    if (!grown) return -1;
    s->grid_cells = grown;
    s->grid_cap = cap;
    return 0;
}

static int csv_writer_commit_rows(FlatCsvRuntime *rt, uint32_t id, FlatCsvSession *s,
                                 int is_view, int ox, int oy, int view_width, int height,
                                 int cursor, int nrows, int ncols, char **row_values,
                                 char *panic, size_t panic_sz, const char *op) {
    int r, c;
    if (!s || s->kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.id.type");
    if (s->writer_mode == 1 && is_view)
        return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (s->writer_mode == 2 && !is_view)
        return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (s->grid_serialized) return panic_msg(panic, panic_sz, "csv.writer.flush");

    if (!is_view) {
        size_t total = 0, cap = 0;
        char *staged = NULL;
        const char **fields = NULL;
        size_t *lens = NULL;
        /* row_values is a row-major array of NUL-terminated fields. */
        if (ncols < 0 || (ncols > 0 && ((size_t)ncols > SIZE_MAX / sizeof *fields ||
                                        (size_t)ncols > SIZE_MAX / sizeof *lens)))
            return panic_msg(panic, panic_sz, op);
        {
            size_t alloc_count = ncols > 0 ? (size_t)ncols : 1u;
            fields = malloc(alloc_count * sizeof *fields);
            lens = malloc(alloc_count * sizeof *lens);
            if (!fields || !lens) {
                free(fields); free(lens);
                return panic_msg(panic, panic_sz, op);
            }
        }
        for (r = 0; r < nrows; r++) {
            char *line = NULL;
            size_t line_len = 0;
            for (c = 0; c < ncols; c++) {
                fields[c] = row_values[(size_t)r * (size_t)ncols + (size_t)c];
                lens[c] = strlen(fields[c]);
            }
            if (csv_serialize_row_alloc(fields, lens, ncols, s->fmt.separator, s->fmt.quote,
                                        s->fmt.line_ending, &line, &line_len) != 0 ||
                csv_temp_append(&staged, &total, &cap, line, line_len) != 0) {
                free(line); free(staged); free(fields); free(lens);
                return panic_msg(panic, panic_sz, op);
            }
            free(line);
        }
        free(fields); free(lens);
        if (writer_append(s, staged, total) != 0) {
            free(staged);
            return panic_msg(panic, panic_sz, op);
        }
        free(staged);
        s->writer_mode = 1;
        return 0;
    }

    if (cursor < 0 || cursor > height || nrows > height - cursor || ncols != view_width || ncols < 0 ||
        (ncols > 0 && ox > INT_MAX - (ncols - 1)) ||
        (nrows > 0 && oy > INT_MAX - (cursor + nrows - 1)))
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    if (nrows > 0 && ncols > INT_MAX / nrows)
        return panic_msg(panic, panic_sz, op);
    {
        int add_count = nrows * ncols;
        FlatCsvGridCell *pending = NULL;
        int k = 0;
        if (add_count > 0) {
            pending = calloc((size_t)add_count, sizeof *pending);
            if (!pending) return panic_msg(panic, panic_sz, op);
        }
        for (r = 0; r < nrows; r++) {
            for (c = 0; c < ncols; c++) {
                int j;
                int gx = ox + c, gy = oy + cursor + r;
                for (j = 0; j < s->grid_count; j++) {
                    if (s->grid_cells[j].x == gx && s->grid_cells[j].y == gy) {
                        for (j = 0; j < k; j++) free(pending[j].value);
                        free(pending);
                        return panic_msg(panic, panic_sz, "csv.writer.conflict");
                    }
                }
                pending[k].x = gx;
                pending[k].y = gy;
                pending[k].value = strdup(row_values[(size_t)r * (size_t)ncols + (size_t)c]);
                if (!pending[k].value) {
                    for (j = 0; j < k; j++) free(pending[j].value);
                    free(pending);
                    return panic_msg(panic, panic_sz, op);
                }
                k++;
            }
        }
        if (s->grid_count > INT_MAX - add_count) {
            for (k = 0; k < add_count; k++) free(pending[k].value);
            free(pending);
            return panic_msg(panic, panic_sz, op);
        }
        if (csv_grid_reserve(s, s->grid_count + add_count) != 0) {
            for (k = 0; k < add_count; k++) free(pending[k].value);
            free(pending);
            return panic_msg(panic, panic_sz, op);
        }
        if (add_count) memcpy(s->grid_cells + s->grid_count, pending,
                              (size_t)add_count * sizeof *pending);
        s->grid_count += add_count;
        free(pending);
        s->writer_mode = 2;
        {
            FlatCsvView *view = view_by_id(rt, id);
            if (view) view->cursor_row += nrows;
        }
    }
    return 0;
}

int flat_csv_writer_write_records(FlatCsvRuntime *rt, uint32_t id, const FlatValue *records_val,
                                  FlatCollectionPool *coll, FlatStringPool *pool, char *panic,
                                  size_t panic_sz) {
    uint32_t root;
    int ox, oy, width, height, kind, cursor, nrecords, nkeys, r, c;
    FlatCsvSession *s;
    char keys[FLAT_OBJ_MAX_KEYS][FLAT_OBJ_KEY_MAX + 1];
    char **values = NULL;
    size_t total_items;
    if (!records_val || records_val->tag != VAL_LIST ||
        flat_csv_view_resolve(rt, id, &root, &ox, &oy, &width, &height, &kind, &cursor) != 0)
        return panic_msg(panic, panic_sz, "csv.writeRecords");
    if (kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.id.type");
    s = sess_by_id(rt, root);
    if (!s || s->kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.id.type");
    if (flat_list_len(coll, records_val->u.coll_id, &nrecords) != 0 || nrecords < 1)
        return panic_msg(panic, panic_sz, "csv.writer.no_records");
    {
        FlatValue first;
        if (flat_list_get(coll, records_val->u.coll_id, 0, &first) != 0 || first.tag != VAL_OBJECT ||
            flat_obj_len(coll, first.u.coll_id, &nkeys) != 0)
            return panic_msg(panic, panic_sz, "csv.writeRecords");
    }
    if (csv_writer_get_headers(rt, id, width, keys, &nkeys, nkeys, panic, panic_sz,
                               "csv.writeRecords") != 0) return -1;
    if ((size_t)nrecords > SIZE_MAX / (size_t)nkeys ||
        (size_t)nrecords * (size_t)nkeys > SIZE_MAX / sizeof(char *))
        return panic_msg(panic, panic_sz, "csv.writeRecords");
    total_items = (size_t)nrecords * (size_t)nkeys;
    values = calloc(total_items, sizeof *values);
    if (!values) return panic_msg(panic, panic_sz, "csv.writeRecords");
    for (r = 0; r < nrecords; r++) {
        FlatValue obj;
        if (flat_list_get(coll, records_val->u.coll_id, r, &obj) != 0 || obj.tag != VAL_OBJECT) goto records_fail;
        for (c = 0; c < nkeys; c++) {
            FlatValue value;
            if (flat_obj_get(coll, obj.u.coll_id, keys[c], &value) != 0) goto records_fail;
            values[(size_t)r * (size_t)nkeys + (size_t)c] = csv_value_dup(&value, pool);
            if (!values[(size_t)r * (size_t)nkeys + (size_t)c]) goto records_fail;
        }
    }
    if (csv_writer_commit_rows(rt, id, s, width >= 0, ox, oy, width, height, cursor, nrecords, nkeys, values,
                                panic, panic_sz, "csv.writeRecords") != 0) goto records_fail;
    { size_t i; for (i = 0; i < total_items; i++) free(values[i]); }
    free(values);
    return 0;
records_fail:
    { size_t i; for (i = 0; i < total_items; i++) free(values[i]); }
    free(values);
    return panic_msg(panic, panic_sz, "csv.writeRecords");
}

int flat_csv_writer_write_collection(FlatCsvRuntime *rt, uint32_t id,
                                     const FlatValue *collection_val, FlatCollectionPool *coll,
                                     FlatStringPool *pool, char *panic, size_t panic_sz) {
    uint32_t root;
    int ox, oy, width, height, kind, cursor, nkeys, nrows = -1, k, r, c;
    FlatCsvSession *s;
    char keys[FLAT_OBJ_MAX_KEYS][FLAT_OBJ_KEY_MAX + 1];
    uint32_t list_ids[FLAT_OBJ_MAX_KEYS];
    char **values = NULL;
    size_t total_items = 0;
    if (!collection_val || collection_val->tag != VAL_OBJECT ||
        flat_csv_view_resolve(rt, id, &root, &ox, &oy, &width, &height, &kind, &cursor) != 0)
        return panic_msg(panic, panic_sz, "csv.writeCollection");
    if (kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.id.type");
    s = sess_by_id(rt, root);
    if (!s || s->kind != FLAT_CSV_SESS_WRITER)
        return panic_msg(panic, panic_sz, "csv.id.type");
    if (flat_obj_len(coll, collection_val->u.coll_id, &nkeys) != 0 || nkeys < 1)
        return panic_msg(panic, panic_sz, "csv.writeCollection");
    if (csv_writer_get_headers(rt, id, width, keys, &nkeys, nkeys, panic, panic_sz,
                               "csv.writeCollection") != 0) return -1;
    for (k = 0; k < nkeys; k++) {
        FlatValue col;
        int len;
        if (flat_obj_get(coll, collection_val->u.coll_id, keys[k], &col) != 0 ||
            col.tag != VAL_LIST || flat_list_len(coll, col.u.coll_id, &len) != 0)
            return panic_msg(panic, panic_sz, "csv.writeCollection");
        if (nrows < 0) nrows = len;
        else if (len != nrows) return panic_msg(panic, panic_sz, "csv.writeCollection.length");
        list_ids[k] = col.u.coll_id;
    }
    if (nrows < 1) return panic_msg(panic, panic_sz, "csv.writer.no_records");
    if ((size_t)nrows > SIZE_MAX / (size_t)nkeys ||
        (size_t)nrows * (size_t)nkeys > SIZE_MAX / sizeof(char *))
        return panic_msg(panic, panic_sz, "csv.writeCollection");
    total_items = (size_t)nrows * (size_t)nkeys;
    values = calloc(total_items, sizeof *values);
    if (!values) return panic_msg(panic, panic_sz, "csv.writeCollection");
    for (r = 0; r < nrows; r++) {
        for (c = 0; c < nkeys; c++) {
            FlatValue value;
            if (flat_list_get(coll, list_ids[c], r, &value) != 0) goto collection_fail;
            values[(size_t)r * (size_t)nkeys + (size_t)c] = csv_value_dup(&value, pool);
            if (!values[(size_t)r * (size_t)nkeys + (size_t)c]) goto collection_fail;
        }
    }
    if (csv_writer_commit_rows(rt, id, s, width >= 0, ox, oy, width, height, cursor, nrows, nkeys, values,
                                panic, panic_sz, "csv.writeCollection") != 0) goto collection_fail;
    { size_t i; for (i = 0; i < total_items; i++) free(values[i]); }
    free(values);
    return 0;
collection_fail:
    { size_t i; for (i = 0; i < total_items; i++) free(values[i]); }
    free(values);
    return panic_msg(panic, panic_sz, "csv.writeCollection");
}


int flat_csv_writer_write_view_row(FlatCsvRuntime *rt, uint32_t view_id, int y,
                                   const FlatValue *row_val, FlatCollectionPool *coll,
                                   FlatStringPool *pool, char *panic, size_t panic_sz) {
    uint32_t root_id;
    int ox, oy, width, height, kind, cursor;
    FlatCsvSession *s;
    int ncols = 0, i, j;
    char **copies = NULL;
    int needed;
    if (!row_val || !coll || !pool || row_val->tag != VAL_LIST)
        return panic_msg(panic, panic_sz, "csv.writeRow");
    if (flat_csv_view_resolve(rt, view_id, &root_id, &ox, &oy, &width, &height,
                              &kind, &cursor) != 0)
        return panic_msg(panic, panic_sz, "csv.id.invalid");
    if (kind != FLAT_CSV_SESS_WRITER) return panic_msg(panic, panic_sz, "csv.id.type");
    if (width <= 0 || y < 0 || y >= height || ox > INT_MAX - (width - 1) || oy > INT_MAX - y)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    s = sess_by_id(rt, root_id);
    if (!s || s->kind != FLAT_CSV_SESS_WRITER) return panic_msg(panic, panic_sz, "csv.id.type");
    if (s->writer_mode == 1) return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (s->grid_serialized) return panic_msg(panic, panic_sz, "csv.writer.flush");
    if (flat_list_len(coll, row_val->u.coll_id, &ncols) != 0 || ncols > width)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    if ((size_t)width > SIZE_MAX / sizeof *copies) return panic_msg(panic, panic_sz, "csv.writeRow");
    copies = calloc((size_t)width, sizeof *copies);
    if (!copies) return panic_msg(panic, panic_sz, "csv.writeRow");
    for (i = 0; i < width; i++) {
        if (i < ncols) {
            FlatValue cell;
            if (flat_list_get(coll, row_val->u.coll_id, i, &cell) != 0 ||
                !(copies[i] = csv_value_dup(&cell, pool))) goto fail;
        } else {
            copies[i] = strdup("");
            if (!copies[i]) goto fail;
        }
        for (j = 0; j < s->grid_count; j++) {
            if (s->grid_cells[j].x == ox + i && s->grid_cells[j].y == oy + y) {
                csv_free_fields(copies, width);
                free(copies);
                return panic_msg(panic, panic_sz, "csv.writer.conflict");
            }
        }
    }
    if (width > INT_MAX - s->grid_count) goto fail;
    needed = s->grid_count + width;
    if (csv_grid_reserve(s, needed) != 0) goto fail;
    for (i = 0; i < width; i++) {
        s->grid_cells[s->grid_count].x = ox + i;
        s->grid_cells[s->grid_count].y = oy + y;
        s->grid_cells[s->grid_count].value = copies[i];
        copies[i] = NULL;
        s->grid_count++;
    }
    free(copies);
    s->writer_mode = 2;
    return 0;
fail:
    csv_free_fields(copies, width);
    free(copies);
    return panic_msg(panic, panic_sz, "csv.writeRow");
}

int flat_csv_writer_set_cell(FlatCsvRuntime *rt, uint32_t view_id, int x, int y,
                              const char *value, char *panic, size_t panic_sz) {
    uint32_t root_id; int ox, oy, w, h, kind, cursor, i;
    FlatCsvSession *s; char *copy;
    if (flat_csv_view_resolve(rt, view_id, &root_id, &ox, &oy, &w, &h, &kind, &cursor) != 0)
        return panic_msg(panic, panic_sz, "csv.id.invalid");
    if (kind != FLAT_CSV_SESS_WRITER) return panic_msg(panic, panic_sz, "csv.id.type");
    if (w < 0 || x < 0 || y < 0 || x >= w || y >= h || ox > INT_MAX - x || oy > INT_MAX - y)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    s = sess_by_id(rt, root_id);
    if (!s || s->kind != FLAT_CSV_SESS_WRITER) return panic_msg(panic, panic_sz, "csv.id.type");
    if (s->writer_mode == 1) return panic_msg(panic, panic_sz, "csv.writer.mode");
    if (s->grid_serialized) return panic_msg(panic, panic_sz, "csv.writer.flush");
    for (i = 0; i < s->grid_count; i++) {
        if (s->grid_cells[i].x == ox + x && s->grid_cells[i].y == oy + y)
            return panic_msg(panic, panic_sz, "csv.writer.conflict");
    }
    if (s->grid_count == INT_MAX) return panic_msg(panic, panic_sz, "csv.writer.set");
    copy = strdup(value ? value : "");
    if (!copy) return panic_msg(panic, panic_sz, "csv.writer.set");
    if (csv_grid_reserve(s, s->grid_count + 1) != 0) {
        free(copy);
        return panic_msg(panic, panic_sz, "csv.writer.set");
    }
    s->grid_cells[s->grid_count].x = ox + x;
    s->grid_cells[s->grid_count].y = oy + y;
    s->grid_cells[s->grid_count].value = copy;
    s->grid_count++;
    s->writer_mode = 2;
    return 0;
}

static int writer_grid_serialize(FlatCsvSession *s, char *panic, size_t panic_sz) {
    int max_x = -1, max_y = -1, i;
    size_t field_count;
    const char **fields = NULL;
    size_t *lens = NULL;
    int y;
    if (!s || s->writer_mode != 2 || s->grid_serialized) return 0;
    for (i = 0; i < s->grid_count; i++) {
        if (s->grid_cells[i].x > max_x) max_x = s->grid_cells[i].x;
        if (s->grid_cells[i].y > max_y) max_y = s->grid_cells[i].y;
    }
    if (max_x < 0 || max_y < 0) {
        s->grid_serialized = 1;
        return 0;
    }
    if (max_x == INT_MAX || max_y == INT_MAX)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    field_count = (size_t)max_x + 1;
    if (field_count > SIZE_MAX / sizeof *fields || field_count > SIZE_MAX / sizeof *lens)
        return panic_msg(panic, panic_sz, "csv.view.bounds");
    fields = malloc(field_count * sizeof *fields);
    lens = malloc(field_count * sizeof *lens);
    if (!fields || !lens) {
        free(fields); free(lens);
        return panic_msg(panic, panic_sz, "csv.writer.set");
    }
    for (y = 0; y <= max_y; y++) {
        size_t x;
        char *line = NULL;
        size_t line_len;
        for (x = 0; x < field_count; x++) {
            int j;
            fields[x] = ""; lens[x] = 0;
            for (j = 0; j < s->grid_count; j++) if (s->grid_cells[j].x == (int)x && s->grid_cells[j].y == y) {
                fields[x] = s->grid_cells[j].value; lens[x] = strlen(fields[x]); break;
            }
        }
        if (csv_serialize_row_alloc(fields, lens, (int)field_count, s->fmt.separator, s->fmt.quote,
                                    s->fmt.line_ending, &line, &line_len) != 0 ||
            writer_append(s, line, line_len) != 0) {
            free(line); free(fields); free(lens);
            return panic_msg(panic, panic_sz, "csv.writer.set");
        }
        free(line);
    }
    free(fields); free(lens);
    s->grid_serialized = 1;
    return 0;
}

static FlatCsvEncoding writer_output_encoding(const FlatCsvSession *s) {
    if (!s) {
        return FLAT_CSV_ENC_UTF8;
    }
    if (s->fmt.encoding_auto) {
        return FLAT_CSV_ENC_UTF8;
    }
    return s->fmt.encoding;
}

static int writer_fwrite_all(FILE *fp, const void *data, size_t len) {
    const unsigned char *p = data;
    size_t left = len;
    while (left > 0) {
        size_t n = fwrite(p, 1, left, fp);
        if (n == 0) {
            return -1;
        }
        p += n;
        left -= n;
    }
    return 0;
}

int flat_csv_writer_flush(FlatCsvRuntime *rt, uint32_t wid, FlatFileTable *files, char *panic,
                          size_t panic_sz) {
    FlatCsvSession *s = sess_by_id(rt, wid);
    FILE *fp;
    FlatCsvEncoding enc;
    if (!s || s->kind != FLAT_CSV_SESS_WRITER) {
        return panic_msg(panic, panic_sz, "csv.flush");
    }
    fp = sess_fp(s, files);
    if (!fp) {
        return panic_msg(panic, panic_sz, "csv.fp.closed");
    }
    if (writer_grid_serialize(s, panic, panic_sz) != 0) return -1;
    if (fseek(fp, 0, SEEK_SET) != 0) {
        return panic_msg(panic, panic_sz, "csv.flush");
    }
    enc = writer_output_encoding(s);
    if (enc == FLAT_CSV_ENC_UTF16_LE || enc == FLAT_CSV_ENC_UTF16_BE) {
        unsigned char *out = NULL;
        size_t out_len = 0;
        if (flat_csv_utf8_to_utf16(s->write_buf, s->write_len, enc, &out, &out_len) != 0) {
            free(out);
            return panic_msg(panic, panic_sz, "csv.flush");
        }
        if (writer_fwrite_all(fp, out, out_len) != 0) {
            free(out);
            return panic_msg(panic, panic_sz, "csv.flush");
        }
        free(out);
    } else {
        if (enc == FLAT_CSV_ENC_UTF8_BOM) {
            static const unsigned char bom[3] = {0xef, 0xbb, 0xbf};
            if (writer_fwrite_all(fp, bom, sizeof bom) != 0) {
                return panic_msg(panic, panic_sz, "csv.flush");
            }
        }
        if (s->write_len > 0 && writer_fwrite_all(fp, s->write_buf, s->write_len) != 0) {
            return panic_msg(panic, panic_sz, "csv.flush");
        }
    }
    fflush(fp);
    return 0;
}