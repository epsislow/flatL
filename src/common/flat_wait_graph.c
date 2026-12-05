#include "flat_wait_graph.h"

#include <stdlib.h>
#include <string.h>

#define FLAT_WAIT_NONE ((size_t)-1)

typedef struct FlatWaitVertex {
    FlatWaitVertexKind kind;
    uint64_t id;
    size_t *edges;
    size_t edge_count;
    size_t edge_capacity;
} FlatWaitVertex;

struct FlatWaitGraph {
    FlatWaitVertex *vertices;
    size_t count;
    size_t capacity;
};

static size_t find_vertex(const FlatWaitGraph *g, FlatWaitVertexKind kind, uint64_t id) {
    size_t i;
    if (!g || !id) return FLAT_WAIT_NONE;
    for (i = 0; i < g->count; ++i)
        if (g->vertices[i].kind == kind && g->vertices[i].id == id) return i;
    return FLAT_WAIT_NONE;
}

FlatWaitGraph *flat_wait_graph_create(void) {
    return (FlatWaitGraph *)calloc(1, sizeof(FlatWaitGraph));
}

void flat_wait_graph_destroy(FlatWaitGraph *g) {
    size_t i;
    if (!g) return;
    for (i = 0; i < g->count; ++i) free(g->vertices[i].edges);
    free(g->vertices);
    free(g);
}

int flat_wait_graph_add_vertex(FlatWaitGraph *g, FlatWaitVertexKind kind, uint64_t id) {
    FlatWaitVertex *p;
    size_t cap;
    if (!g || !id || (kind != FLAT_WAIT_VERTEX_TASK &&
                      kind != FLAT_WAIT_VERTEX_BARRIER_GENERATION &&
                      kind != FLAT_WAIT_VERTEX_MQ_CAPACITY &&
                      kind != FLAT_WAIT_VERTEX_MQ_MESSAGES)) return -1;
    if (find_vertex(g, kind, id) != FLAT_WAIT_NONE) return 0;
    if (g->count == g->capacity) {
        cap = g->capacity ? g->capacity * 2 : 8;
        if (cap < g->capacity || cap > (size_t)-1 / sizeof(*p)) return -1;
        p = (FlatWaitVertex *)realloc(g->vertices, cap * sizeof(*p));
        if (!p) return -1;
        g->vertices = p;
        g->capacity = cap;
    }
    memset(&g->vertices[g->count], 0, sizeof(g->vertices[g->count]));
    g->vertices[g->count].kind = kind;
    g->vertices[g->count].id = id;
    g->count++;
    return 0;
}

int flat_wait_graph_add_edge(FlatWaitGraph *g,
                             FlatWaitVertexKind fk, uint64_t fi,
                             FlatWaitVertexKind tk, uint64_t ti) {
    size_t from, to;
    FlatWaitVertex *v;
    size_t *edges;
    size_t i, cap;
    if (flat_wait_graph_add_vertex(g, fk, fi) != 0 ||
        flat_wait_graph_add_vertex(g, tk, ti) != 0) return -1;
    from = find_vertex(g, fk, fi);
    to = find_vertex(g, tk, ti);
    v = &g->vertices[from];
    for (i = 0; i < v->edge_count; ++i) if (v->edges[i] == to) return 0;
    if (v->edge_count == v->edge_capacity) {
        cap = v->edge_capacity ? v->edge_capacity * 2 : 4;
        if (cap < v->edge_capacity || cap > (size_t)-1 / sizeof(*v->edges)) return -1;
        edges = (size_t *)realloc(v->edges, cap * sizeof(*v->edges));
        if (!edges) return -1;
        v->edges = edges;
        v->edge_capacity = cap;
    }
    v->edges[v->edge_count++] = to;
    return 0;
}

int flat_wait_graph_would_cycle(const FlatWaitGraph *g,
                                FlatWaitVertexKind fk, uint64_t fi,
                                FlatWaitVertexKind tk, uint64_t ti) {
    size_t from, to, *stack, *visited, sp = 0, vp = 0, i;
    int found = 0;
    if (!g || !fi || !ti) return -1;
    from = find_vertex(g, fk, fi);
    to = find_vertex(g, tk, ti);
    if (from == FLAT_WAIT_NONE || to == FLAT_WAIT_NONE) return -1;
    if (from == to) return 1;
    if (g->count > (size_t)-1 / sizeof(*stack)) return -1;
    stack = (size_t *)malloc(g->count * sizeof(*stack));
    visited = (size_t *)malloc(g->count * sizeof(*visited));
    if (!stack || !visited) { free(stack); free(visited); return -1; }
    stack[sp++] = to;
    visited[vp++] = to;
    while (sp && !found) {
        size_t current = stack[--sp];
        const FlatWaitVertex *v = &g->vertices[current];
        for (i = 0; i < v->edge_count; ++i) {
            size_t next = v->edges[i], j;
            int seen = 0;
            if (next == from) { found = 1; break; }
            for (j = 0; j < vp; ++j) if (visited[j] == next) { seen = 1; break; }
            if (seen) continue;
            if (vp >= g->count || sp >= g->count) { found = -1; break; }
            visited[vp++] = next;
            stack[sp++] = next;
        }
    }
    free(stack);
    free(visited);
    return found;
}
