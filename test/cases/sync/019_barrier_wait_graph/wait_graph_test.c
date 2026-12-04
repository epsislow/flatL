#include "flat_wait_graph.h"
#include <stdio.h>

#define T FLAT_WAIT_VERTEX_TASK
#define G FLAT_WAIT_VERTEX_BARRIER_GENERATION
#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "wait-graph case %d failed\n", (n)); return 1; } } while (0)

static FlatWaitGraph *graph(void) { return flat_wait_graph_create(); }
static int edge(FlatWaitGraph *g, FlatWaitVertexKind a, unsigned long long ai,
                FlatWaitVertexKind b, unsigned long long bi) {
    return flat_wait_graph_add_edge(g, a, (uint64_t)ai, b, (uint64_t)bi);
}
int main(void) {
    FlatWaitGraph *g;
    int rc;
    /* 1: direct task cycle. */
    g = graph(); CHECK(g != NULL, 1);
    CHECK(edge(g,T,1,T,2)==0 && edge(g,T,2,T,1)==0, 1);
    rc=flat_wait_graph_would_cycle(g,T,1,T,2); CHECK(rc==1,1); flat_wait_graph_destroy(g);
    /* 2: indirect task cycle. */
    g=graph(); CHECK(g!=NULL,2);
    CHECK(flat_wait_graph_add_vertex(g,T,1)==0,2);
    CHECK(edge(g,T,2,T,3)==0 && edge(g,T,3,T,4)==0,2);
    rc=flat_wait_graph_would_cycle(g,T,1,T,2); CHECK(rc==0,2);
    CHECK(edge(g,T,4,T,1)==0,2);
    rc=flat_wait_graph_would_cycle(g,T,1,T,2); CHECK(rc==1,2); flat_wait_graph_destroy(g);
    /* 3: acyclic fan-out / multi-owner dependency. */
    g=graph(); CHECK(g!=NULL,3);
    CHECK(flat_wait_graph_add_vertex(g,T,1)==0,3);
    CHECK(edge(g,T,2,T,3)==0 && edge(g,T,2,T,4)==0,3);
    rc=flat_wait_graph_would_cycle(g,T,1,T,2); CHECK(rc==0,3); flat_wait_graph_destroy(g);
    /* 4: a barrier generation is a distinct typed vertex from task ID 9. */
    g=graph(); CHECK(g!=NULL,4);
    CHECK(edge(g,T,1,G,9)==0 && edge(g,G,9,T,2)==0,4);
    rc=flat_wait_graph_would_cycle(g,T,1,T,2); CHECK(rc==0,4); flat_wait_graph_destroy(g);
    /* 5: normal barrier wait has no peer-to-peer cycle. */
    g=graph(); CHECK(g!=NULL,5);
    CHECK(edge(g,T,1,G,100)==0 && edge(g,T,2,G,100)==0 &&
          edge(g,G,100,T,3)==0,5);
    rc=flat_wait_graph_would_cycle(g,T,2,T,1); CHECK(rc==0,5); flat_wait_graph_destroy(g);
    /* 6: a real external cycle through an arrived participant is visible. */
    g=graph(); CHECK(g!=NULL,6);
    CHECK(edge(g,T,1,G,100)==0 && edge(g,G,100,T,3)==0 &&
          edge(g,T,3,T,1)==0,6);
    rc=flat_wait_graph_would_cycle(g,T,3,T,1); CHECK(rc==1,6); flat_wait_graph_destroy(g);
    /* 7: generations are isolated; a stale prior-generation path is absent. */
    g=graph(); CHECK(g!=NULL,7);
    CHECK(edge(g,T,1,G,100)==0 && edge(g,G,100,T,2)==0,7);
    CHECK(flat_wait_graph_add_vertex(g,T,4)==0,7);
    CHECK(edge(g,T,3,G,101)==0 && edge(g,G,101,T,5)==0,7);
    rc=flat_wait_graph_would_cycle(g,T,4,T,3); CHECK(rc==0,7); flat_wait_graph_destroy(g);
    puts("barrier-wait-graph-ok cases=7 typed_vertices=task+generation");
    return 0;
}
