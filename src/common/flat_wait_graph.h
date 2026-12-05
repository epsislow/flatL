#ifndef FLAT_WAIT_GRAPH_H
#define FLAT_WAIT_GRAPH_H

#include <stdint.h>

typedef struct FlatWaitGraph FlatWaitGraph;

typedef enum FlatWaitVertexKind {
    FLAT_WAIT_VERTEX_TASK = 1,
    FLAT_WAIT_VERTEX_BARRIER_GENERATION = 2,
    FLAT_WAIT_VERTEX_MQ_CAPACITY = 3,
    FLAT_WAIT_VERTEX_MQ_MESSAGES = 4
} FlatWaitVertexKind;

FlatWaitGraph *flat_wait_graph_create(void);
void flat_wait_graph_destroy(FlatWaitGraph *graph);
int flat_wait_graph_add_vertex(FlatWaitGraph *graph, FlatWaitVertexKind kind,
                               uint64_t id);
int flat_wait_graph_add_edge(FlatWaitGraph *graph,
                             FlatWaitVertexKind from_kind, uint64_t from_id,
                             FlatWaitVertexKind to_kind, uint64_t to_id);
/* Returns 1 when a path exists from `to` to `from` (so adding from->to
 * would close a cycle), 0 when it would not, and -1 on invalid input/OOM. */
int flat_wait_graph_would_cycle(const FlatWaitGraph *graph,
                                FlatWaitVertexKind from_kind, uint64_t from_id,
                                FlatWaitVertexKind to_kind, uint64_t to_id);

#endif
