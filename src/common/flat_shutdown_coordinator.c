#include "flat_shutdown_coordinator.h"
#include <stdlib.h>
#include <string.h>
typedef struct Participant { char *name; unsigned phase; FlatShutdownParticipantOps ops; void *ctx; int state; struct Participant *next; } Participant;
struct FlatShutdownCoordinator { Participant *head; int begun; size_t errors; };
FlatShutdownCoordinator *flat_shutdown_coordinator_create(void) { return calloc(1,sizeof(FlatShutdownCoordinator)); }
void flat_shutdown_coordinator_destroy(FlatShutdownCoordinator *c) { Participant *p,*n; if(!c)return; for(p=c->head;p;p=n){n=p->next;free(p->name);free(p);}free(c); }
int flat_shutdown_coordinator_register(FlatShutdownCoordinator *c,const char *name,unsigned phase,const FlatShutdownParticipantOps *ops,void *ctx) {
 Participant *p,**tail; if(!c||!name||!*name||!ops||!ops->request_stop||!ops->poll||c->begun)return -1;
 for (p = c->head; p; p = p->next) {
  if (!strcmp(p->name, name)) return -1;
 }
 p = calloc(1, sizeof(*p));
 if (!p) return -1;
 p->name = malloc(strlen(name) + 1);
 if (!p->name) { free(p); return -1; }
 strcpy(p->name, name); p->phase = phase; p->ops = *ops; p->ctx = ctx;
 tail = &c->head;
 while (*tail) tail = &(*tail)->next;
 *tail = p;
 return 0;
}
int flat_shutdown_coordinator_begin(FlatShutdownCoordinator *c) { Participant *p;unsigned ph,max=0;if(!c)return -1;if(c->begun)return 0;c->begun=1;for(p=c->head;p;p=p->next)if(p->phase>max)max=p->phase;for(ph=0;ph<=max;ph++)for(p=c->head;p;p=p->next)if(p->phase==ph&&!p->state){if(p->ops.request_stop(p->ctx)==0)p->state=1;else{p->state=3;c->errors++;}}return 0; }
int flat_shutdown_coordinator_poll(FlatShutdownCoordinator *c) { Participant *p;int pending=0;if(!c)return -1;if(!c->begun)return 1;for(p=c->head;p;p=p->next)if(p->state==1){int rc=p->ops.poll(p->ctx);if(rc==0)p->state=2;else if(rc<0){p->state=3;c->errors++;}else pending=1;}return pending; }
int flat_shutdown_coordinator_complete(const FlatShutdownCoordinator *c) { const Participant *p;if(!c||!c->begun)return 0;for(p=c->head;p;p=p->next)if(p->state==0||p->state==1)return 0;return 1; }
size_t flat_shutdown_coordinator_error_count(const FlatShutdownCoordinator *c) { return c?c->errors:0; }
