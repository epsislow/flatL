#include "flat_shutdown_coordinator.h"
#include <assert.h>
typedef struct Probe { int requested; int polls; int pending; } Probe;
static int request(void *p) { ((Probe *)p)->requested++; return 0; }
static int poll(void *p) { Probe *x=p; x->polls++; if(x->pending){x->pending=0;return 1;} return 0; }
int main(void) {
 FlatShutdownCoordinator *c=flat_shutdown_coordinator_create(); Probe a={0,0,1},b={0,0,0};
 FlatShutdownParticipantOps ops={request,poll};
 assert(c); assert(flat_shutdown_coordinator_register(c,"transport",20,&ops,&a)==0);
 assert(flat_shutdown_coordinator_register(c,"consumers",10,&ops,&b)==0);
 assert(flat_shutdown_coordinator_register(c,"consumers",10,&ops,&b)!=0);
 assert(flat_shutdown_coordinator_begin(c)==0); assert(a.requested==1&&b.requested==1);
 assert(flat_shutdown_coordinator_register(c,"late",30,&ops,&b)!=0);
 assert(!flat_shutdown_coordinator_complete(c)); assert(flat_shutdown_coordinator_poll(c)==1);
 assert(flat_shutdown_coordinator_poll(c)==0); assert(flat_shutdown_coordinator_complete(c));
 assert(flat_shutdown_coordinator_error_count(c)==0); flat_shutdown_coordinator_destroy(c); return 0;
}
