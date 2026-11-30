#include "flat_tunnel_resolver.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#if defined(_WIN32)
#include <windows.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

typedef struct ResultState {
    unsigned calls;
    FlatTunnelResolveResult result;
} ResultState;

static void on_result(void *context, const FlatTunnelResolveResult *result) {
    ResultState *state = (ResultState *)context;
    state->calls++;
    state->result = *result;
}

int main(void) {
    static const char *hosts[] = {"localhost"};
    static const FlatTunnelPortRange ports[] = {{8080,8080}};
    FlatTunnelDestinationPolicyConfig pcfg;
    FlatTunnelDestinationPolicy *policy;
    FlatTunnelResolverConfig rcfg;
    FlatTunnelResolver *resolver;
    ResultState state;
    char error[128];
    uint64_t id = 0;
    unsigned i;
    memset(&pcfg,0,sizeof pcfg);
    pcfg.allowed_hosts = hosts; pcfg.allowed_host_count = 1;
    pcfg.allowed_ports = ports; pcfg.allowed_port_count = 1;
    pcfg.allow_loopback_addresses = 1;
    policy = flat_tunnel_destination_policy_create(&pcfg,error,sizeof error);
    CHECK(policy != NULL);
    memset(&rcfg,0,sizeof rcfg);
    rcfg.worker_count = 1; rcfg.max_pending = 4; rcfg.max_addresses = 8; rcfg.policy = policy;
    resolver = flat_tunnel_resolver_create(&rcfg,error,sizeof error);
    CHECK(resolver != NULL);
    CHECK(flat_tunnel_resolver_submit(resolver,"not-allowed.example",8080,3000,&id) == -1);
    CHECK(flat_tunnel_resolver_submit(resolver,"localhost",80,3000,&id) == -1);
    CHECK(flat_tunnel_resolver_submit(resolver,"localhost",8080,3000,&id) == 0);
    CHECK(id != 0 && flat_tunnel_resolver_pending(resolver) == 1);
    memset(&state,0,sizeof state);
    for (i=0;i<500 && !state.calls;i++) {
        (void)flat_tunnel_resolver_poll(resolver,4,on_result,&state);
        if (!state.calls) {
#if defined(_WIN32)
            Sleep(2);
#else
            struct timespec ts = {0, 2000000};
            nanosleep(&ts,NULL);
#endif
        }
    }
    CHECK(state.calls == 1);
    CHECK(state.result.request_id == id);
    CHECK(state.result.status == FLAT_TUNNEL_RESOLVE_OK);
    CHECK(state.result.address_count >= 1);
    for (i=0;i<state.result.address_count;i++)
        CHECK(flat_tunnel_destination_policy_check_address(policy,&state.result.addresses[i]));
    CHECK(flat_tunnel_resolver_pending(resolver) == 0);
    CHECK(flat_tunnel_resolver_submit(resolver,"localhost",8080,1,&id) == 0);
    CHECK(flat_tunnel_resolver_cancel(resolver,id) == 0);
    for (i=0;i<500 && flat_tunnel_resolver_pending(resolver);i++) {
        (void)flat_tunnel_resolver_poll(resolver,4,on_result,&state);
#if defined(_WIN32)
        Sleep(2);
#else
        { struct timespec ts = {0, 2000000}; nanosleep(&ts,NULL); }
#endif
    }
    CHECK(flat_tunnel_resolver_pending(resolver) == 0);
    CHECK(state.calls == 1); /* cancellation never delivers a completion */
    flat_tunnel_resolver_destroy(resolver);
    flat_tunnel_destination_policy_destroy(policy);
    puts("tunnel-resolver-validated");
    return 0;
}
