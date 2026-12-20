#include "flat_dbsl_runtime.h"
#include <limits.h>
#include "flat_number.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__EMSCRIPTEN__)
#include <sys/stat.h>
#endif


#if defined(__EMSCRIPTEN__)
#define FLAT_DBSL_NAMED_MEMORY_MAX 64
#define FLAT_DBSL_NAMED_MEMORY_NAME_MAX 128
typedef struct FlatDbslNamedMemoryBlob {
 char name[FLAT_DBSL_NAMED_MEMORY_NAME_MAX];
 unsigned char *bytes;
 size_t size;
} FlatDbslNamedMemoryBlob;
static FlatDbslNamedMemoryBlob flat_dbsl_named_memory_staged[FLAT_DBSL_NAMED_MEMORY_MAX];
static size_t flat_dbsl_named_memory_staged_count;
static FlatDbslNamedMemoryBlob flat_dbsl_named_memory_snapshots[FLAT_DBSL_NAMED_MEMORY_MAX];
static size_t flat_dbsl_named_memory_snapshot_total;

static void flat_dbsl_named_memory_blob_clear(FlatDbslNamedMemoryBlob *blob) {
 if (!blob) return;
 sqlite3_free(blob->bytes); memset(blob, 0, sizeof(*blob));
}
static int flat_dbsl_named_memory_valid_name(const char *name) {
 size_t i, n;
 if (!name || !(n = strlen(name)) || n > 120) return 0;
 for (i = 0; i < n; i++) {
  unsigned char c = (unsigned char)name[i];
  if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
 }
 return 1;
}
static int flat_dbsl_named_memory_blob_put(FlatDbslNamedMemoryBlob *items, size_t *count,
                                           const char *name, const void *bytes, size_t size) {
 size_t i; unsigned char *copy;
 if (!flat_dbsl_named_memory_valid_name(name) || !bytes || !size) return -1;
 copy = (unsigned char *)sqlite3_malloc64((sqlite3_uint64)size);
 if (!copy) return -2;
 memcpy(copy, bytes, size);
 for (i = 0; i < *count; i++) if (strcmp(items[i].name, name) == 0) break;
 if (i == *count) {
  if (*count >= FLAT_DBSL_NAMED_MEMORY_MAX) { sqlite3_free(copy); return -3; }
  (*count)++;
 }
 flat_dbsl_named_memory_blob_clear(&items[i]);
 strcpy(items[i].name, name); items[i].bytes = copy; items[i].size = size;
 return 0;
}
static FlatDbslNamedMemoryBlob *flat_dbsl_named_memory_find(FlatDbslNamedMemoryBlob *items, size_t count, const char *name) {
 size_t i; for (i = 0; i < count; i++) if (items[i].bytes && strcmp(items[i].name, name) == 0) return &items[i];
 return NULL;
}
static void flat_dbsl_named_memory_blob_remove(FlatDbslNamedMemoryBlob *items, size_t *count, size_t index) {
 size_t i; flat_dbsl_named_memory_blob_clear(&items[index]);
 for (i = index + 1; i < *count; i++) items[i - 1] = items[i];
 if (*count) { (*count)--; memset(&items[*count], 0, sizeof(items[*count])); }
}
static void flat_dbsl_named_memory_capture(const char *name, sqlite3 *db) {
 sqlite3_int64 size = 0; unsigned char *bytes;
 if (!name || !name[0] || !db) return;
 bytes = sqlite3_serialize(db, "main", &size, 0);
 if (bytes && size > 0) {
  (void)flat_dbsl_named_memory_blob_put(flat_dbsl_named_memory_snapshots,
      &flat_dbsl_named_memory_snapshot_total, name, bytes, (size_t)size);
  sqlite3_free(bytes);
 }
}
#endif

int flat_dbsl_named_memory_stage(const char *name, const void *bytes, size_t size) {
#if defined(__EMSCRIPTEN__)
 return flat_dbsl_named_memory_blob_put(flat_dbsl_named_memory_staged,
     &flat_dbsl_named_memory_staged_count, name, bytes, size);
#else
 (void)name; (void)bytes; (void)size; return -1;
#endif
}
int flat_dbsl_named_memory_snapshot_count(void) {
#if defined(__EMSCRIPTEN__)
 return (int)flat_dbsl_named_memory_snapshot_total;
#else
 return 0;
#endif
}
int flat_dbsl_named_memory_snapshot_name(int index, char *out, size_t out_sz) {
#if defined(__EMSCRIPTEN__)
 if (index < 0 || (size_t)index >= flat_dbsl_named_memory_snapshot_total || !out || !out_sz) return -1;
 if (strlen(flat_dbsl_named_memory_snapshots[index].name) >= out_sz) return -2;
 strcpy(out, flat_dbsl_named_memory_snapshots[index].name); return 0;
#else
 (void)index; (void)out; (void)out_sz; return -1;
#endif
}
size_t flat_dbsl_named_memory_snapshot_size(int index) {
#if defined(__EMSCRIPTEN__)
 if (index < 0 || (size_t)index >= flat_dbsl_named_memory_snapshot_total) return 0;
 return flat_dbsl_named_memory_snapshots[index].size;
#else
 (void)index; return 0;
#endif
}
int flat_dbsl_named_memory_snapshot_copy(int index, void *out, size_t out_sz) {
#if defined(__EMSCRIPTEN__)
 FlatDbslNamedMemoryBlob *blob;
 if (index < 0 || (size_t)index >= flat_dbsl_named_memory_snapshot_total || !out) return -1;
 blob = &flat_dbsl_named_memory_snapshots[index];
 if (out_sz < blob->size) return -2;
 memcpy(out, blob->bytes, blob->size); return 0;
#else
 (void)index; (void)out; (void)out_sz; return -1;
#endif
}
void flat_dbsl_named_memory_snapshot_clear(void) {
#if defined(__EMSCRIPTEN__)
 size_t i;
 for (i = 0; i < flat_dbsl_named_memory_staged_count; i++) flat_dbsl_named_memory_blob_clear(&flat_dbsl_named_memory_staged[i]);
 for (i = 0; i < flat_dbsl_named_memory_snapshot_total; i++) flat_dbsl_named_memory_blob_clear(&flat_dbsl_named_memory_snapshots[i]);
 flat_dbsl_named_memory_staged_count = 0; flat_dbsl_named_memory_snapshot_total = 0;
#endif
}

static char flat_dbsl_path_prefix[1024];
#if defined(__EMSCRIPTEN__)
#define FLAT_DBSL_MAX_PROJECT_PATHS 2048
static char *flat_dbsl_project_paths[FLAT_DBSL_MAX_PROJECT_PATHS];
static unsigned short flat_dbsl_project_file_open[FLAT_DBSL_MAX_PROJECT_PATHS];
static size_t flat_dbsl_project_path_count;
static char *flat_dbsl_open_paths[FLAT_DBSL_MAX_CONNECTIONS];

static int flat_dbsl_normalize_project_path(const char *path, char *out, size_t out_sz) {
 size_t n = 0;
 const char *p = path;
 if (!path || !out || out_sz < 2) return -1;
 if (strncmp(p, "/fleditor/", 10) == 0) p += 10;
 else if (strcmp(p, "/fleditor") == 0) p += 9;
 else if (p[0] == '/') return -1;
 while (*p) {
  const char *start;
  size_t part;
  while (*p == '/') p++;
  if (!*p) break;
  start = p;
  while (*p && *p != '/') p++;
  part = (size_t)(p - start);
  if (part == 1 && start[0] == '.') continue;
  if (part == 2 && start[0] == '.' && start[1] == '.') return -1;
  if (part == 0 || part >= FLAT_DBSL_PROJECT_PATH_NAME_MAX || n + part + (n ? 1 : 0) >= out_sz) return -1;
  if (n) out[n++] = '/';
  memcpy(out + n, start, part);
  n += part;
 }
 out[n] = 0;
 return n ? 0 : -1;
}

static int flat_dbsl_project_path_index(const char *path) {
 char normalized[4096];
 size_t i;
 if (flat_dbsl_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return -1;
 for (i = 0; i < flat_dbsl_project_path_count; i++)
  if (strcmp(flat_dbsl_project_paths[i], normalized) == 0) return (int)i;
 return -1;
}

static int flat_dbsl_project_file_exists(const char *relative) {
 char absolute[4096];
 struct stat st;
 int n = snprintf(absolute, sizeof(absolute), "%s%s", flat_dbsl_path_prefix, relative);
 return n > 0 && (size_t)n < sizeof(absolute) && stat(absolute, &st) == 0 && S_ISREG(st.st_mode);
}
#endif
int flat_dbsl_set_path_prefix(const char *prefix) {
 size_t n = prefix ? strlen(prefix) : 0;
 if (n >= sizeof(flat_dbsl_path_prefix)) return -1;
 if (n && prefix[n - 1] != '/') return -1;
 if (n) memcpy(flat_dbsl_path_prefix, prefix, n);
 flat_dbsl_path_prefix[n] = 0;
 return 0;
}
int flat_dbsl_clear_project_paths(void) {
#if defined(__EMSCRIPTEN__)
 size_t i;
 for (i = 0; i < flat_dbsl_project_path_count; i++) free(flat_dbsl_project_paths[i]);
 memset(flat_dbsl_project_paths, 0, sizeof(flat_dbsl_project_paths));
 memset(flat_dbsl_project_file_open, 0, sizeof(flat_dbsl_project_file_open));
 flat_dbsl_project_path_count = 0;
#endif
 return 0;
}

int flat_dbsl_register_project_path(const char *path) {
#if defined(__EMSCRIPTEN__)
 char normalized[4096];
 char *copy;
 if (flat_dbsl_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return -1;
 if (flat_dbsl_project_path_index(normalized) >= 0) return 0;
 if (flat_dbsl_project_path_count >= FLAT_DBSL_MAX_PROJECT_PATHS) return -2;
 copy = (char *)malloc(strlen(normalized) + 1);
 if (!copy) return -3;
 strcpy(copy, normalized);
 flat_dbsl_project_paths[flat_dbsl_project_path_count++] = copy;
#else
 (void)path;
#endif
 return 0;
}

int flat_dbsl_unregister_project_path(const char *path) {
#if defined(__EMSCRIPTEN__)
 char normalized[4096];
 int index;
 size_t i;
 if (flat_dbsl_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return -1;
 if (flat_dbsl_project_path_is_open(normalized)) return -2;
 index = flat_dbsl_project_path_index(normalized);
 if (index < 0) return 0;
 if (flat_dbsl_project_file_open[index]) return -3;
 free(flat_dbsl_project_paths[index]);
 for (i = (size_t)index + 1; i < flat_dbsl_project_path_count; i++) {
  flat_dbsl_project_paths[i - 1] = flat_dbsl_project_paths[i];
  flat_dbsl_project_file_open[i - 1] = flat_dbsl_project_file_open[i];
 }
 flat_dbsl_project_paths[--flat_dbsl_project_path_count] = NULL;
 flat_dbsl_project_file_open[flat_dbsl_project_path_count] = 0;
#else
 (void)path;
#endif
 return 0;
}

int flat_dbsl_resolve_project_path(const char *path, char *out, size_t out_sz) {
#if defined(__EMSCRIPTEN__)
 char normalized[4096];
 int n;
 if (!out || !out_sz) return -1;
 if (flat_dbsl_normalize_project_path(path, normalized, sizeof(normalized)) != 0 ||
     flat_dbsl_project_path_index(normalized) < 0) return 0;
 n = snprintf(out, out_sz, "%s%s", flat_dbsl_path_prefix, normalized);
 if (n < 0 || (size_t)n >= out_sz) return -1;
 return 1;
#else
 (void)path; (void)out; (void)out_sz;
 return 0;
#endif
}

int flat_dbsl_project_path_is_open(const char *path) {
#if defined(__EMSCRIPTEN__)
 char normalized[4096];
 int i;
 if (flat_dbsl_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return 0;
 for (i = 0; i < FLAT_DBSL_MAX_CONNECTIONS; i++)
  if (flat_dbsl_open_paths[i] && strcmp(flat_dbsl_open_paths[i], normalized) == 0) return 1;
#else
 (void)path;
#endif
 return 0;
}

int flat_dbsl_project_path_is_file_open(const char *path) {
#if defined(__EMSCRIPTEN__)
 int index = flat_dbsl_project_path_index(path);
 return index >= 0 && flat_dbsl_project_file_open[index] != 0;
#else
 (void)path;
 return 0;
#endif
}

int flat_dbsl_project_path_file_open(const char *path) {
#if defined(__EMSCRIPTEN__)
 int index = flat_dbsl_project_path_index(path);
 if (index < 0) return -1;
 if (flat_dbsl_project_path_is_open(path)) return -2;
 if (flat_dbsl_project_file_open[index]) return -3;
 flat_dbsl_project_file_open[index] = 1;
 return 0;
#else
 (void)path;
 return -1;
#endif
}

void flat_dbsl_project_path_file_close(const char *path) {
#if defined(__EMSCRIPTEN__)
 int index = flat_dbsl_project_path_index(path);
 if (index >= 0) flat_dbsl_project_file_open[index] = 0;
#else
 (void)path;
#endif
}

int flat_dbsl_project_fs_merge_dir(const char *path,
                                   char names[][FLAT_DBSL_PROJECT_PATH_NAME_MAX],
                                   int max, int *out_n) {
#if defined(__EMSCRIPTEN__)
 char directory[4096];
 size_t i;
 int count;
 if (!names || !out_n || max <= 0 || *out_n < 0 || *out_n > max) return -1;
 count = *out_n;
 if (path && (!path[0] || strcmp(path, ".") == 0 || strcmp(path, "/fleditor") == 0 || strcmp(path, "/fleditor/") == 0)) directory[0] = 0;
 else if (flat_dbsl_normalize_project_path(path, directory, sizeof(directory)) != 0) return -1;
 for (i = 0; i < flat_dbsl_project_path_count; i++) {
  const char *relative = flat_dbsl_project_paths[i];
  const char *tail;
  char name[FLAT_DBSL_PROJECT_PATH_NAME_MAX];
  size_t len, j;
  int duplicate = 0;
  if (!flat_dbsl_project_file_exists(relative)) continue;
  if (directory[0]) {
   size_t dlen = strlen(directory);
   if (strncmp(relative, directory, dlen) != 0 || relative[dlen] != '/') continue;
   tail = relative + dlen + 1;
  } else tail = relative;
  if (!*tail) continue;
  len = strcspn(tail, "/");
  if (!len || len >= sizeof(name)) continue;
  memcpy(name, tail, len); name[len] = 0;
  for (j = 0; j < (size_t)count; j++) if (strcmp(names[j], name) == 0) { duplicate = 1; break; }
  if (duplicate) continue;
  if (count >= max) return -2;
  strcpy(names[count++], name);
 }
 *out_n = count;
 return 0;
#else
 (void)path; (void)names; (void)max;
 return out_n ? 0 : -1;
#endif
}

int flat_dbsl_project_dir_has_children(const char *path) {
#if defined(__EMSCRIPTEN__)
 char directory[4096];
 size_t i;
 if (path && (!path[0] || strcmp(path, ".") == 0 || strcmp(path, "/fleditor") == 0 || strcmp(path, "/fleditor/") == 0)) directory[0] = 0;
 else if (flat_dbsl_normalize_project_path(path, directory, sizeof(directory)) != 0) return 0;
 for (i = 0; i < flat_dbsl_project_path_count; i++) {
  const char *relative = flat_dbsl_project_paths[i];
  if (!flat_dbsl_project_file_exists(relative)) continue;
  if (!directory[0]) return 1;
  if (strncmp(relative, directory, strlen(directory)) == 0 && relative[strlen(directory)] == '/') return 1;
 }
 return 0;
#else
 (void)path;
 return 0;
#endif
}
#if defined(__EMSCRIPTEN__)
static int flat_dbsl_resolve_path(const char *path, char *out, size_t out_sz) {
 size_t prefix_len, path_len, i;
 if (!path || !out || !out_sz) return -1;
 prefix_len = strlen(flat_dbsl_path_prefix);
 if (!prefix_len || path[0] == '/' || path[0] == ':') {
  path_len = strlen(path); if (path_len >= out_sz) return -1;
  memcpy(out, path, path_len + 1); return 0;
 }
 path_len = strlen(path);
 if (prefix_len + path_len >= out_sz) return -1;
 /* Project DB paths must remain beneath the private workspace. */
 for (i = 0; i < path_len; i++) {
  if ((i == 0 || path[i - 1] == '/') && path[i] == '.' && path[i + 1] == '.' &&
      (path[i + 2] == '/' || path[i + 2] == 0)) return -1;
 }
 memcpy(out, flat_dbsl_path_prefix, prefix_len);
 memcpy(out + prefix_len, path, path_len + 1);
 return 0;
}
#endif
void flat_dbsl_runtime_init(FlatDbslRuntime *rt) { if (rt) { memset(rt, 0, sizeof(*rt)); rt->next_id = 1; } }
void flat_dbsl_runtime_destroy(FlatDbslRuntime *rt) {
 int i; if (!rt) return;
 for (i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if (rt->statements[i].stmt) {
  sqlite3_finalize(rt->statements[i].stmt); rt->statements[i].stmt=NULL;
  rt->statements[i].id=0; rt->statements[i].db_id=0;
 }
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (rt->entries[i].db) {
#if defined(__EMSCRIPTEN__)
  if (rt->entries[i].memory_name[0]) flat_dbsl_named_memory_capture(rt->entries[i].memory_name, rt->entries[i].db);
#endif
  sqlite3_close_v2(rt->entries[i].db); rt->entries[i].db=NULL; rt->entries[i].id=0; rt->entries[i].memory_name[0]=0;
#if defined(__EMSCRIPTEN__)
  free(flat_dbsl_open_paths[i]); flat_dbsl_open_paths[i]=NULL;
#endif
 }
#if defined(__EMSCRIPTEN__)
 /* file table teardown follows DBSL teardown in VM destruction. */
 memset(flat_dbsl_project_file_open, 0, sizeof(flat_dbsl_project_file_open));
#endif
}
int flat_dbsl_open(FlatDbslRuntime *rt, const char *path, uint32_t *out_id, char *err, unsigned long err_sz) {
 int i, rc; sqlite3 *db=NULL; uint32_t id;
 if (rt) { rt->last_error_valid = 0; rt->last_error_message[0] = 0; rt->last_error_code = SQLITE_OK; rt->last_error_extended_code = SQLITE_OK; }
#if defined(__EMSCRIPTEN__)
 char resolved_path[4096];
 char normalized_project_path[4096];
 char *open_project_path = NULL;
 int registered_here = 0;
 int is_named_memory = 0;
 char memory_name[128];
 char memory_uri[512];
 const char *open_path = path;
#endif
 if (!rt || !path || !out_id || !path[0]) return -1;
#if defined(__EMSCRIPTEN__)
 if (strncmp(path, ":mem:", 5) == 0) {
  size_t n = strlen(path), j;
  if (n < 7 || path[n - 1] != ':' || n - 6 > 120 || n - 6 >= sizeof(memory_name)) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.memory-name.invalid");
   return -1;
  }
  for (j = 5; j < n - 1; j++) {
   unsigned char c = (unsigned char)path[j];
   if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
    if (err && err_sz) snprintf(err, err_sz, "dbsl.memory-name.invalid");
    return -1;
   }
  }
  memcpy(memory_name, path + 5, n - 6);
  memory_name[n - 6] = 0;
  is_named_memory = 1;
  /* SQLite shared-cache URI gives the same name one in-memory identity
     while ensuring it never maps to a MEMFS/project file. */
  { size_t k; int used = snprintf(memory_uri, sizeof(memory_uri), "file:flatl_mem_");
    for (k = 0; memory_name[k] && used > 0 && (size_t)used < sizeof(memory_uri) - 32; k++)
      used += snprintf(memory_uri + used, sizeof(memory_uri) - (size_t)used, "%02x", (unsigned char)memory_name[k]);
    if (used <= 0 || (size_t)used >= sizeof(memory_uri) - 32) { if (err && err_sz) snprintf(err, err_sz, "dbsl.memory-name.invalid"); return -1; }
    snprintf(memory_uri + used, sizeof(memory_uri) - (size_t)used, "?mode=memory&cache=shared");
  }
  open_path = memory_uri;
 } else {
  if (flat_dbsl_resolve_path(path, resolved_path, sizeof(resolved_path)) != 0) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.path.invalid");
   return -1;
  }
  open_path = resolved_path;
 }
 if (!is_named_memory && path[0] != '/' && path[0] != ':') {
  if (flat_dbsl_normalize_project_path(path, normalized_project_path, sizeof(normalized_project_path)) != 0) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.project-path.invalid");
   return -1;
  }
  if (flat_dbsl_project_path_index(normalized_project_path) >= 0 &&
      flat_dbsl_project_path_is_file_open(normalized_project_path)) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.path.busy");
   return -1;
  }
  if (flat_dbsl_project_path_index(normalized_project_path) < 0) {
   if (flat_dbsl_register_project_path(normalized_project_path) != 0) {
    if (err && err_sz) snprintf(err, err_sz, "dbsl.project-path.limit");
    return -1;
   }
   registered_here = 1;
  }
  open_project_path = (char *)malloc(strlen(normalized_project_path) + 1);
  if (!open_project_path) {
   if (registered_here) (void)flat_dbsl_unregister_project_path(normalized_project_path);
   if (err && err_sz) snprintf(err, err_sz, "dbsl.project-path.memory");
   return -1;
  }
  strcpy(open_project_path, normalized_project_path);
 }
 /* New project databases may be created in a directory made by fs.mkdir(). */
 {
  char parent[4096];
  size_t j, n = strlen(open_path);
  if (n < sizeof(parent)) {
   memcpy(parent, open_path, n + 1);
   for (j = n; j > 0; j--) if (parent[j - 1] == '/') { parent[j - 1] = 0; break; }
   if (j > 0) {
    char *q;
    for (q = parent + 1; *q; q++) if (*q == '/') { *q = 0; (void)mkdir(parent, 0755); *q = '/'; }
    (void)mkdir(parent, 0755);
   }
  }
 }
#else
 const char *open_path = path;
#endif
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (!rt->entries[i].db) break;
 if (i==FLAT_DBSL_MAX_CONNECTIONS) {
#if defined(__EMSCRIPTEN__)
  free(open_project_path);
  if (registered_here) (void)flat_dbsl_unregister_project_path(normalized_project_path);
#endif
  if (err && err_sz) snprintf(err, err_sz, "dbsl.connections.limit");
  return -1;
 }
#if defined(__EMSCRIPTEN__)
 rc=sqlite3_open_v2(open_path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|(is_named_memory?SQLITE_OPEN_URI:0),NULL);
#else
 rc=sqlite3_open_v2(open_path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,NULL);
#endif
 if (rc!=SQLITE_OK) {
  const char *sqlite_message = db ? sqlite3_errmsg(db) : sqlite3_errstr(rc);
  if (rt) {
   rt->last_error_valid = 1;
   rt->last_error_code = db ? sqlite3_errcode(db) : rc;
   rt->last_error_extended_code = db ? sqlite3_extended_errcode(db) : rc;
   snprintf(rt->last_error_message, sizeof(rt->last_error_message), "%s",
            sqlite_message && sqlite_message[0] ? sqlite_message : sqlite3_errstr(rc));
  }
  if(err&&err_sz) snprintf(err,err_sz,"%s",sqlite_message ? sqlite_message : sqlite3_errstr(rc));
  if(db) sqlite3_close_v2(db);
#if defined(__EMSCRIPTEN__)
  free(open_project_path);
  if (registered_here) (void)flat_dbsl_unregister_project_path(normalized_project_path);
#endif
  return -1;
 }
#if defined(__EMSCRIPTEN__)
 if (is_named_memory) {
  FlatDbslNamedMemoryBlob *staged = flat_dbsl_named_memory_find(flat_dbsl_named_memory_staged,
      flat_dbsl_named_memory_staged_count, memory_name);
  FlatDbslNamedMemoryBlob *snapshot = NULL;
  int from_staged = staged != NULL;
  if (!staged) snapshot = flat_dbsl_named_memory_find(flat_dbsl_named_memory_snapshots,
      flat_dbsl_named_memory_snapshot_total, memory_name);
  if (!staged) staged = snapshot;
  if (staged) {
   unsigned char *owned = staged->bytes;
   sqlite3_int64 bytes_n = (sqlite3_int64)staged->size;
   int drc = sqlite3_deserialize(db, "main", owned, bytes_n, bytes_n,
       SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE);
   if (drc != SQLITE_OK) {
    /* Ownership transfers only on successful deserialize. */
    if (err && err_sz) snprintf(err, err_sz, "dbsl.memory-restore.failed: %s", sqlite3_errmsg(db));
    sqlite3_free(owned); staged->bytes = NULL; staged->size = 0;
    sqlite3_close_v2(db);
    return -1;
   }
   staged->bytes = NULL; staged->size = 0;
   if (from_staged) {
    size_t si = (size_t)(staged - flat_dbsl_named_memory_staged);
    flat_dbsl_named_memory_blob_remove(flat_dbsl_named_memory_staged, &flat_dbsl_named_memory_staged_count, si);
   } else {
    size_t si = (size_t)(staged - flat_dbsl_named_memory_snapshots);
    flat_dbsl_named_memory_blob_remove(flat_dbsl_named_memory_snapshots, &flat_dbsl_named_memory_snapshot_total, si);
   }
  }
 }
#endif
 id=rt->next_id++; if (!id) id=rt->next_id++;
#if defined(__EMSCRIPTEN__)
 flat_dbsl_open_paths[i] = open_project_path;
#endif
 rt->entries[i].id=id; rt->entries[i].db=db;
#if defined(__EMSCRIPTEN__)
 if (is_named_memory) strcpy(rt->entries[i].memory_name, memory_name);
 else rt->entries[i].memory_name[0] = 0;
#endif
 *out_id=id; return 0;
}

int flat_dbsl_close(FlatDbslRuntime *rt, uint32_t id, char *err, unsigned long err_sz) {
 int i,rc; if(!rt||!id) return -1;
 rt->last_error_valid = 0; rt->last_error_message[0] = 0;
 rt->last_error_code = SQLITE_OK; rt->last_error_extended_code = SQLITE_OK;
 for(i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if(rt->entries[i].id==id && rt->entries[i].db) break;
 if(i==FLAT_DBSL_MAX_CONNECTIONS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.invalid-handle"); return -1; }
#if defined(__EMSCRIPTEN__)
 if (rt->entries[i].memory_name[0]) flat_dbsl_named_memory_capture(rt->entries[i].memory_name, rt->entries[i].db);
#endif
 rc=sqlite3_close(rt->entries[i].db); if(rc!=SQLITE_OK) {
  sqlite3 *db = rt->entries[i].db;
  rt->last_error_valid = 1;
  rt->last_error_code = db ? sqlite3_errcode(db) : rc;
  rt->last_error_extended_code = db ? sqlite3_extended_errcode(db) : rc;
  snprintf(rt->last_error_message, sizeof(rt->last_error_message), "%s",
           db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
  if(err&&err_sz) snprintf(err,err_sz,"%s",rt->last_error_message);
  return -1;
 }
 rt->entries[i].db=NULL; rt->entries[i].id=0; rt->entries[i].memory_name[0]=0;
#if defined(__EMSCRIPTEN__)
 free(flat_dbsl_open_paths[i]); flat_dbsl_open_paths[i]=NULL;
#endif
 return 0;
}

static FlatDbslEntry *flat_dbsl_find_db(FlatDbslRuntime *rt, uint32_t id) {
 int i; if (!rt || !id) return NULL;
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++)
  if (rt->entries[i].id==id && rt->entries[i].db) return &rt->entries[i];
 return NULL;
}
int flat_dbsl_exec(FlatDbslRuntime *rt, uint32_t id, const char *sql, char *err, unsigned long err_sz) {
 FlatDbslEntry *entry=flat_dbsl_find_db(rt,id); char *msg=NULL; int rc;
 if (!entry || !sql || !sql[0]) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.exec.args"); return -1; }
 rc=sqlite3_exec(entry->db,sql,NULL,NULL,&msg);
 if (rc!=SQLITE_OK) { if(err&&err_sz) snprintf(err,err_sz,"%s",msg?msg:sqlite3_errmsg(entry->db)); sqlite3_free(msg); return -1; }
 sqlite3_free(msg); return 0;
}
int flat_dbsl_prepare(FlatDbslRuntime *rt, uint32_t db_id, const char *sql,
                      uint32_t *out_id, char *err, unsigned long err_sz) {
 FlatDbslEntry *entry=flat_dbsl_find_db(rt,db_id); sqlite3_stmt *stmt=NULL; const char *tail=NULL;
 uint32_t id; int i,rc;
 if (!entry || !sql || !sql[0] || !out_id) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.prepare.args"); return -1; }
 for(i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if(!rt->statements[i].stmt) break;
 if(i==FLAT_DBSL_MAX_STATEMENTS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.statements.limit"); return -1; }
 rc=sqlite3_prepare_v2(entry->db,sql,-1,&stmt,&tail);
 if(rc!=SQLITE_OK || !stmt) { if(err&&err_sz) snprintf(err,err_sz,"%s",sqlite3_errmsg(entry->db)); if(stmt) sqlite3_finalize(stmt); return -1; }
 while(tail && (*tail==' '||*tail=='\t'||*tail=='\r'||*tail=='\n'||*tail==';')) tail++;
 if(tail && *tail) { sqlite3_finalize(stmt); if(err&&err_sz) snprintf(err,err_sz,"dbsl.prepare.multiple-statements"); return -1; }
 id=rt->next_statement_id++; if(!id) id=rt->next_statement_id++;
 rt->statements[i].id=id; rt->statements[i].db_id=db_id; rt->statements[i].stmt=stmt; *out_id=id; return 0;
}

static FlatDbslStatementEntry *flat_dbsl_find_stmt(FlatDbslRuntime *rt, uint32_t id) {
 int i; if(!rt||!id)return NULL;
 for(i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if(rt->statements[i].id==id&&rt->statements[i].stmt)return &rt->statements[i];
 return NULL;
}
int flat_dbsl_bind(FlatDbslRuntime *rt,uint32_t stmt_id,int index,const FlatValue *value,const FlatStringPool *pool,char *err,unsigned long err_sz) {
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id); int rc=SQLITE_MISMATCH;
 if(!e||!value||index<1||index>sqlite3_bind_parameter_count(e->stmt)){if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.args");return -1;}
 switch(value->tag){
  case VAL_NULL: rc=sqlite3_bind_null(e->stmt,index);break;
  case VAL_BOOL: rc=sqlite3_bind_int(e->stmt,index,value->u.boolean?1:0);break;
  case VAL_NUMBER: {
   FlatNumStor st=flat_number_stor(value);
   if(st>=FLAT_NUM_STOR_U8&&st<=FLAT_NUM_STOR_U64) {
    uint64_t u=value->u.number.payload.u64;
    if(u>(uint64_t)INT64_MAX) { if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.range"); return -1; }
    rc=sqlite3_bind_int64(e->stmt,index,(sqlite3_int64)u);
   }
   else if(st>=FLAT_NUM_STOR_S8&&st<=FLAT_NUM_STOR_S64) rc=sqlite3_bind_int64(e->stmt,index,(sqlite3_int64)value->u.number.payload.i64);
   else rc=sqlite3_bind_double(e->stmt,index,flat_number_as_f64(value));
   break;
  }
  case VAL_STR_INLINE: rc=sqlite3_bind_text(e->stmt,index,value->u.ins.bytes,(int)value->u.ins.len,SQLITE_TRANSIENT);break;
  case VAL_STR_REF: {size_t n=0;const uint8_t *p=flat_pool_read(pool,value->u.ref_id,&n);if(!p||n>(size_t)INT_MAX){if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.string");return -1;}rc=sqlite3_bind_text(e->stmt,index,(const char*)p,(int)n,SQLITE_TRANSIENT);break;}
  default: if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.type");return -1;
 }
 if(rc!=SQLITE_OK){if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errstr(rc));return -1;}return 0;
}
int flat_dbsl_step(FlatDbslRuntime *rt,uint32_t stmt_id,int *has_row,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);int rc;if(!e||!has_row){if(err&&err_sz)snprintf(err,err_sz,"dbsl.step.handle");return -1;}
 rc=sqlite3_step(e->stmt);if(rc==SQLITE_ROW){*has_row=1;return 0;}if(rc==SQLITE_DONE){*has_row=0;return 0;}if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errmsg(sqlite3_db_handle(e->stmt)));return -1;
}
static int flat_dbsl_stmt_column(sqlite3_stmt *stmt, int index, FlatValue *out, FlatStringPool *pool,
                                 char *err, unsigned long err_sz) {
 int type; const void *data; int n; uint32_t ref;
 if (!stmt || !out || index < 0 || index >= sqlite3_column_count(stmt)) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.column.index");
  return -1;
 }
 type = sqlite3_column_type(stmt, index);
 switch(type){
  case SQLITE_NULL:return flat_value_set_null(out);
  case SQLITE_INTEGER:return flat_number_set_for_slot_kind(out,FLAT_SLOT_TYPE_S64,0,(int64_t)sqlite3_column_int64(stmt,index),0.0);
  case SQLITE_FLOAT:return flat_value_set_number(out,sqlite3_column_double(stmt,index));
  case SQLITE_TEXT: data = sqlite3_column_text(stmt, index); n = sqlite3_column_bytes(stmt, index); break;
  case SQLITE_BLOB: data = sqlite3_column_blob(stmt, index); n = sqlite3_column_bytes(stmt, index); break;
  default: if (err && err_sz) snprintf(err, err_sz, "dbsl.column.type"); return -1;
 }
 if (type == SQLITE_TEXT || type == SQLITE_BLOB) {
  int db_rc = sqlite3_errcode(sqlite3_db_handle(stmt));
  if (db_rc != SQLITE_OK && db_rc != SQLITE_ROW && db_rc != SQLITE_DONE) {
   if (err && err_sz) snprintf(err, err_sz, "%s", sqlite3_errmsg(sqlite3_db_handle(stmt)));
   return -1;
  }
 }
 if (n < 0 || (!data && n)) { if (err && err_sz) snprintf(err, err_sz, "dbsl.column.data"); return -1; }
 if ((size_t)n <= FLAT_INLINE_STR_MAX)
  return flat_value_set_str_inline(out, data ? (const char *)data : "", (size_t)n);
 if (flat_pool_alloc_copy(pool, data, (size_t)n, &ref) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.column.pool");
  return -1;
 }
 if (flat_value_set_str_ref(out, ref) != 0) { flat_pool_release(pool, ref); return -1; }
 return 0;
}
static int flat_dbsl_stmt_column_name_raw(sqlite3_stmt *stmt, int index, FlatValue *out,
                                          FlatStringPool *pool, char *err, unsigned long err_sz) {
 const char *name;
 if (!stmt || !out || index < 0 || index >= sqlite3_column_count(stmt)) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.column.name.index");
  return -1;
 }
 name = sqlite3_column_name(stmt, index);
 if (!name) name = "";
 if (strlen(name) <= FLAT_INLINE_STR_MAX) return flat_value_set_str_inline(out, name, strlen(name));
 {
  uint32_t ref;
  size_t n = strlen(name);
  if (flat_pool_alloc_copy(pool, name, n, &ref) != 0) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.column.name.pool");
   return -1;
  }
  if (flat_value_set_str_ref(out, ref) != 0) { flat_pool_release(pool, ref); return -1; }
 }
 return 0;
}
static void flat_dbsl_rowobj_key(sqlite3_stmt *stmt, int index, char key[FLAT_OBJ_KEY_MAX + 1]) {
 const char *name = sqlite3_column_name(stmt, index);
 if (name && name[0]) {
  size_t n = strlen(name);
  if (n > (size_t)FLAT_OBJ_KEY_MAX) n = (size_t)FLAT_OBJ_KEY_MAX;
  memcpy(key, name, n);
  key[n] = 0;
  return;
 }
 snprintf(key, (size_t)(FLAT_OBJ_KEY_MAX + 1), "$%d", index);
}
static int flat_dbsl_stmt_step_row(sqlite3_stmt *stmt, int *has_row, char *err, unsigned long err_sz) {
 int rc;
 if (!stmt || !has_row) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.step.handle");
  return -1;
 }
 rc = sqlite3_step(stmt);
 if (rc == SQLITE_ROW) { *has_row = 1; return 0; }
 if (rc == SQLITE_DONE) { *has_row = 0; return 0; }
 if (err && err_sz) snprintf(err, err_sz, "%s", sqlite3_errmsg(sqlite3_db_handle(stmt)));
 return -1;
}
int flat_dbsl_column(FlatDbslRuntime *rt,uint32_t stmt_id,int index,FlatValue *out,FlatStringPool *pool,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);
 if (!e) { if (err && err_sz) snprintf(err, err_sz, "dbsl.column.index"); return -1; }
 return flat_dbsl_stmt_column(e->stmt, index, out, pool, err, err_sz);
}
int flat_dbsl_column_count(FlatDbslRuntime *rt, uint32_t stmt_id, int *out_count, char *err,
                           unsigned long err_sz) {
 FlatDbslStatementEntry *e = flat_dbsl_find_stmt(rt, stmt_id);
 if (!e || !out_count) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.columnCount.handle");
  return -1;
 }
 *out_count = sqlite3_column_count(e->stmt);
 return 0;
}
int flat_dbsl_column_name(FlatDbslRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                          FlatStringPool *pool, char *err, unsigned long err_sz) {
 FlatDbslStatementEntry *e = flat_dbsl_find_stmt(rt, stmt_id);
 if (!e) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.column.name.index");
  return -1;
 }
 return flat_dbsl_stmt_column_name_raw(e->stmt, index, out, pool, err, err_sz);
}
int flat_dbsl_column_names(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                           FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
 FlatDbslStatementEntry *e = flat_dbsl_find_stmt(rt, stmt_id);
 int n, i;
 FlatValue items[FLAT_LIST_MAX_ELEMS];
 uint32_t list_id;
 if (!e || !coll || !pool || !out) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.columnNames.handle");
  return -1;
 }
 n = sqlite3_column_count(e->stmt);
 if (n > FLAT_LIST_MAX_ELEMS) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.columnNames.limit");
  return -1;
 }
 for (i = 0; i < n; i++) {
  if (flat_dbsl_stmt_column_name_raw(e->stmt, i, &items[i], pool, err, err_sz) != 0) return -1;
 }
 if (flat_list_build(coll, pool, items, n, &list_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.columnNames.build");
  return -1;
 }
 if (flat_value_set_list(out, list_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.columnNames.build");
  return -1;
 }
 return 0;
}
int flat_dbsl_row(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                 FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
 FlatDbslStatementEntry *e = flat_dbsl_find_stmt(rt, stmt_id);
 int has_row, n, i, rc;
 FlatValue items[FLAT_LIST_MAX_ELEMS];
 uint32_t list_id;
 if (!e || !coll || !pool || !out) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.row.handle");
  return -1;
 }
 rc = flat_dbsl_stmt_step_row(e->stmt, &has_row, err, err_sz);
 if (rc) return -1;
 if (!has_row) return flat_value_set_null(out);
 n = sqlite3_column_count(e->stmt);
 if (n > FLAT_LIST_MAX_ELEMS) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.row.limit");
  return -1;
 }
 for (i = 0; i < n; i++) {
  if (flat_dbsl_stmt_column(e->stmt, i, &items[i], pool, err, err_sz) != 0) return -1;
 }
 if (flat_list_build(coll, pool, items, n, &list_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.row.build");
  return -1;
 }
 if (flat_value_set_list(out, list_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.row.build");
  return -1;
 }
 return 0;
}
int flat_dbsl_row_obj(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                    FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
 FlatDbslStatementEntry *e = flat_dbsl_find_stmt(rt, stmt_id);
 int has_row, n, i, rc;
 uint32_t obj_id;
 char key[FLAT_OBJ_KEY_MAX + 1];
 FlatValue cell;
 if (!e || !coll || !pool || !out) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.rowObj.handle");
  return -1;
 }
 rc = flat_dbsl_stmt_step_row(e->stmt, &has_row, err, err_sz);
 if (rc) return -1;
 if (!has_row) return flat_value_set_null(out);
 n = sqlite3_column_count(e->stmt);
 if (flat_obj_empty(coll, pool, &obj_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.rowObj.build");
  return -1;
 }
 for (i = 0; i < n; i++) {
  flat_dbsl_rowobj_key(e->stmt, i, key);
  if (flat_dbsl_stmt_column(e->stmt, i, &cell, pool, err, err_sz) != 0) return -1;
  if (flat_obj_set_copy(coll, pool, obj_id, key, &cell, &obj_id) != 0) {
   if (err && err_sz) snprintf(err, err_sz, "dbsl.rowObj.build");
   return -1;
  }
 }
 if (flat_value_set_object(out, obj_id) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.rowObj.build");
  return -1;
 }
 return 0;
}
int flat_dbsl_affected_rows(FlatDbslRuntime *rt, uint32_t db_id, sqlite3_int64 *out_rows,
                            char *err, unsigned long err_sz) {
 FlatDbslEntry *e = flat_dbsl_find_db(rt, db_id);
 if (!e || !out_rows) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.affectedRows.handle");
  return -1;
 }
 *out_rows = sqlite3_changes64(e->db);
 return 0;
}
int flat_dbsl_last_insert_rowid(FlatDbslRuntime *rt, uint32_t db_id, sqlite3_int64 *out_rowid,
                                char *err, unsigned long err_sz) {
 FlatDbslEntry *e = flat_dbsl_find_db(rt, db_id);
 if (!e || !out_rowid) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.lastInsertId.handle");
  return -1;
 }
 *out_rowid = sqlite3_last_insert_rowid(e->db);
 return 0;
}
int flat_dbsl_finalize(FlatDbslRuntime *rt,uint32_t stmt_id,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);int rc;if(!e){if(err&&err_sz)snprintf(err,err_sz,"dbsl.invalid-statement");return -1;}
 rc=sqlite3_finalize(e->stmt);e->stmt=NULL;e->id=0;e->db_id=0;if(rc!=SQLITE_OK){if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errstr(rc));return -1;}return 0;
}
