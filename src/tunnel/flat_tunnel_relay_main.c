#include "flat_tunnel_ws_relay.h"
#include "flat_tunnel_tcp_bridge.h"
#include "flat_tunnel_destination_policy.h"
#include "flat_tunnel_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#endif

#define RELAY_CONFIG_HOSTS 64u
#define RELAY_CONFIG_PORTS 64u
#define RELAY_LINE_MAX 1024u
#define RELAY_MAX_TENANTS 32u
#define RELAY_TENANT_RULES 32u
#define RELAY_PEER_MAP_SIZE 4096u
#define RELAY_TENANT_MAX_PEERS 16u

typedef struct RelayTenantRule { char host[256]; uint16_t first_port, last_port; } RelayTenantRule;
typedef struct RelayTenantConfig {
    char id[64];
    char token[FLAT_TUNNEL_AUTH_TOKEN_MAX + 1u];
    char hosts[RELAY_TENANT_RULES][256];
    const char *host_ptrs[RELAY_TENANT_RULES];
    size_t host_count;
    FlatTunnelPortRange ports[RELAY_TENANT_RULES];
    size_t port_count;
    RelayTenantRule rules[RELAY_TENANT_RULES];
    size_t rule_count;
} RelayTenantConfig;

typedef struct RelayServiceConfig {
    char listen_host[256];
    uint16_t listen_port;
    uint16_t admin_port; /* loopback-only; zero disables HTTP administration */
    char auth_token[FLAT_TUNNEL_AUTH_TOKEN_MAX + 1u];
    RelayTenantConfig tenants[RELAY_MAX_TENANTS];
    size_t tenant_count;
    char hosts[RELAY_CONFIG_HOSTS][256];
    const char *host_ptrs[RELAY_CONFIG_HOSTS];
    size_t host_count;
    FlatTunnelPortRange ports[RELAY_CONFIG_PORTS];
    size_t port_count;
    int allow_private, allow_loopback, allow_link_local, allow_ip_literals;
    int enable_tcp_listen, enable_udp, enable_udp_dns;
    size_t max_peers, max_frame_bytes, peer_queue_bytes, peer_queue_frames, total_queue_bytes;
    size_t tcp_max_channels, tcp_channel_buffer, tcp_total_buffer, tcp_window, tcp_session_window;
    size_t max_listeners, max_accepted_sockets;
    size_t udp_max_sockets, udp_max_sockets_per_peer, udp_max_datagram_bytes;
    unsigned dns_workers;
} RelayServiceConfig;

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_stats = 0;
#ifdef SIGHUP
static volatile sig_atomic_t g_reload = 0;
#endif
static void on_signal(int sig) {
#ifdef SIGHUP
    if (sig == SIGHUP) { g_reload = 1; return; }
#endif
#ifdef SIGUSR1
    if (sig == SIGUSR1) { g_stats = 1; return; }
#endif
    g_stop = 1;
}

static char *trim(char *s) {
    char *e;
    while (*s && isspace((unsigned char)*s)) ++s;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) --e;
    *e = '\0';
    return s;
}
static int parse_u64(const char *s, unsigned long long max, unsigned long long *out) {
    char *end = NULL; unsigned long long v;
    if (!s || !*s || *s == '-') return -1;
    errno = 0; v = strtoull(s, &end, 10);
    if (errno || !end || *end || v > max) return -1;
    *out = v; return 0;
}
static int parse_bool(const char *s, int *out) {
    if (!strcmp(s,"true") || !strcmp(s,"1") || !strcmp(s,"yes")) { *out=1; return 0; }
    if (!strcmp(s,"false") || !strcmp(s,"0") || !strcmp(s,"no")) { *out=0; return 0; }
    return -1;
}
static int config_load(const char *path, RelayServiceConfig *c, char *err, size_t cap) {
    FILE *f; char line[RELAY_LINE_MAX]; unsigned line_no=0; int have_host=0, have_port=0, have_admin_port=0, have_token=0;
#ifndef _WIN32
    struct stat st;
    if (stat(path,&st)!=0) { snprintf(err,cap,"cannot stat config: %s",strerror(errno)); return -1; }
    if ((st.st_mode & 077u) != 0) { snprintf(err,cap,"config contains secrets; permissions must be 0600 or stricter"); return -1; }
#endif
    f=fopen(path,"r"); if(!f){snprintf(err,cap,"cannot open config: %s",strerror(errno));return -1;}
    memset(c,0,sizeof *c);
    c->listen_port=8765; c->max_peers=64; c->max_frame_bytes=1024u*1024u;
    c->peer_queue_bytes=2u*1024u*1024u; c->peer_queue_frames=128; c->total_queue_bytes=16u*1024u*1024u;
    c->tcp_max_channels=256; c->tcp_channel_buffer=256u*1024u; c->tcp_total_buffer=16u*1024u*1024u;
    c->tcp_window=64u*1024u; c->tcp_session_window=4u*1024u*1024u;
    c->max_listeners=16; c->max_accepted_sockets=256;
    c->udp_max_sockets=128; c->udp_max_sockets_per_peer=16; c->udp_max_datagram_bytes=65507;
    c->allow_ip_literals=1;
    while(fgets(line,sizeof line,f)) {
        char *p,*eq,*key,*value; unsigned long long n; int *b=NULL; ++line_no;
        if (!strchr(line,'\n') && !feof(f)) { snprintf(err,cap,"line %u exceeds %u bytes",line_no,RELAY_LINE_MAX-1); fclose(f); return -1; }
        p=trim(line); if(!*p || *p=='#' || *p==';') continue;
        eq=strchr(p,'='); if(!eq){snprintf(err,cap,"line %u: expected key=value",line_no);fclose(f);return -1;}
        *eq='\0'; key=trim(p); value=trim(eq+1);
        if (!*key || !*value) { snprintf(err,cap,"line %u: empty key/value",line_no);fclose(f);return -1; }
        if (!strcmp(key,"listen_host")) { if(strlen(value)>=sizeof c->listen_host || have_host++){goto invalid;} strcpy(c->listen_host,value); continue; }
        else if (!strcmp(key,"listen_port")) { if(have_port++ || parse_u64(value,65535,&n))goto invalid; c->listen_port=(uint16_t)n; continue; }
        else if (!strcmp(key,"admin_port")) { if(have_admin_port++ || parse_u64(value,65535,&n) || n==0)goto invalid; c->admin_port=(uint16_t)n; continue; }
        else if (!strcmp(key,"auth_token")) { if(have_token++ || strlen(value)<16 || strlen(value)>FLAT_TUNNEL_AUTH_TOKEN_MAX)goto invalid; strcpy(c->auth_token,value); continue; }
        else if (!strcmp(key,"tenant")) {
            char item[RELAY_LINE_MAX], *parts[4], *q, *sep; size_t k, ti; unsigned a,bv; char tail;
            if (strlen(value)>=sizeof item) goto invalid;
            strcpy(item,value); q=item;
            for(k=0;k<4;k++){parts[k]=q;sep=strchr(q,'|');if(k<3){if(!sep)goto invalid;*sep='\0';q=sep+1;}else if(sep)goto invalid;}
            for(k=0;k<4;k++)parts[k]=trim(parts[k]);
            if(!*parts[0] || strlen(parts[0])>=sizeof c->tenants[0].id || strspn(parts[0],"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")!=strlen(parts[0]) || strlen(parts[1])<16 || strlen(parts[1])>FLAT_TUNNEL_AUTH_TOKEN_MAX || !*parts[2] || strlen(parts[2])>=sizeof c->tenants[0].hosts[0] || sscanf(parts[3],"%u-%u%c",&a,&bv,&tail)!=2 || !a || a>bv || bv>65535)goto invalid;
            for(ti=0;ti<c->tenant_count;ti++)if(!strcmp(c->tenants[ti].id,parts[0]))break;
            if(ti==c->tenant_count){size_t u;if(c->tenant_count>=RELAY_MAX_TENANTS)goto invalid;for(u=0;u<c->tenant_count;u++)if(!strcmp(c->tenants[u].token,parts[1]))goto invalid;strcpy(c->tenants[ti].id,parts[0]);strcpy(c->tenants[ti].token,parts[1]);c->tenant_count++;}
            else if(strcmp(c->tenants[ti].token,parts[1])!=0)goto invalid;
            { RelayTenantConfig *t=&c->tenants[ti]; size_t z; for(z=0;z<t->host_count;z++)if(!strcmp(t->hosts[z],parts[2]))break;
              if(z==t->host_count){if(t->host_count>=RELAY_TENANT_RULES || c->host_count>=RELAY_CONFIG_HOSTS)goto invalid;strcpy(t->hosts[z],parts[2]);t->host_ptrs[z]=t->hosts[z];t->host_count++;strcpy(c->hosts[c->host_count],parts[2]);c->host_ptrs[c->host_count]=c->hosts[c->host_count];c->host_count++;}
              if(t->port_count>=RELAY_TENANT_RULES || c->port_count>=RELAY_CONFIG_PORTS)goto invalid;
              t->ports[t->port_count].first=(uint16_t)a;t->ports[t->port_count].last=(uint16_t)bv;t->port_count++;
              c->ports[c->port_count].first=(uint16_t)a;c->ports[c->port_count].last=(uint16_t)bv;c->port_count++;
              if(t->rule_count>=RELAY_TENANT_RULES)goto invalid;
              strcpy(t->rules[t->rule_count].host,parts[2]);
              t->rules[t->rule_count].first_port=(uint16_t)a;
              t->rules[t->rule_count].last_port=(uint16_t)bv;
              t->rule_count++; }
            continue;
        }
        else if (!strcmp(key,"allow_host")) { if(c->host_count>=RELAY_CONFIG_HOSTS || strlen(value)>=sizeof c->hosts[0])goto invalid; strcpy(c->hosts[c->host_count],value); c->host_ptrs[c->host_count]=c->hosts[c->host_count]; c->host_count++; continue; }
        else if (!strcmp(key,"allow_port")) { unsigned a,bv; char tail; if(c->port_count>=RELAY_CONFIG_PORTS || sscanf(value,"%u-%u%c",&a,&bv,&tail)!=2 || !a || a>bv || bv>65535)goto invalid; c->ports[c->port_count].first=(uint16_t)a; c->ports[c->port_count].last=(uint16_t)bv; c->port_count++; continue; }
        else if (!strcmp(key,"allow_private_addresses")) b=&c->allow_private;
        else if (!strcmp(key,"allow_loopback_addresses")) b=&c->allow_loopback;
        else if (!strcmp(key,"allow_link_local_addresses")) b=&c->allow_link_local;
        else if (!strcmp(key,"allow_ip_literals")) b=&c->allow_ip_literals;
        else if (!strcmp(key,"enable_tcp_listen")) b=&c->enable_tcp_listen;
        else if (!strcmp(key,"enable_udp")) b=&c->enable_udp;
        else if (!strcmp(key,"enable_udp_dns")) b=&c->enable_udp_dns;
        if (b) { if(parse_bool(value,b))goto invalid; continue; }
#define NUM(KEY,FIELD,MAX,MIN) if(!strcmp(key,KEY)){if(parse_u64(value,MAX,&n)||((MIN)>0 && n<(MIN)))goto invalid;c->FIELD=(size_t)n;continue;}
#define NUM0(KEY,FIELD,MAX) if(!strcmp(key,KEY)){if(parse_u64(value,MAX,&n))goto invalid;c->FIELD=(size_t)n;continue;}
        NUM("max_peers",max_peers,4096,1)
        NUM("max_frame_bytes",max_frame_bytes,FLAT_TUNNEL_HEADER_SIZE+FLAT_TUNNEL_MAX_PAYLOAD,FLAT_TUNNEL_HEADER_SIZE)
        NUM("peer_queue_bytes",peer_queue_bytes,1024u*1024u*1024u,1024)
        NUM("peer_queue_frames",peer_queue_frames,65536,4)
        NUM("total_queue_bytes",total_queue_bytes,1024u*1024u*1024u,1024)
        NUM("tcp_max_channels",tcp_max_channels,4096,1)
        NUM("tcp_channel_buffer",tcp_channel_buffer,16u*1024u*1024u,1024)
        NUM("tcp_total_buffer",tcp_total_buffer,256u*1024u*1024u,1024)
        NUM0("tcp_window_bytes",tcp_window,16u*1024u*1024u)
        NUM0("tcp_session_window_bytes",tcp_session_window,256u*1024u*1024u)
        NUM("max_listeners",max_listeners,1024,1)
        NUM("max_accepted_sockets",max_accepted_sockets,4096,1)
        NUM("udp_max_sockets",udp_max_sockets,4096,1)
        NUM("udp_max_sockets_per_peer",udp_max_sockets_per_peer,256,1)
        NUM("udp_max_datagram_bytes",udp_max_datagram_bytes,65507,1)
        NUM0("dns_workers",dns_workers,4)
#undef NUM0
#undef NUM
        snprintf(err,cap,"line %u: unknown setting '%s'",line_no,key); fclose(f); return -1;
invalid:
        snprintf(err,cap,"line %u: invalid or duplicate setting '%s'",line_no,key); fclose(f); return -1;
    }
    if(ferror(f)){snprintf(err,cap,"error reading config");fclose(f);return -1;} fclose(f);
    if(!have_host || !have_port || (!have_token && !c->tenant_count) || (have_token && c->tenant_count) || !c->host_count || !c->port_count) { snprintf(err,cap,"require listen_host/listen_port and either auth_token with allow_host/allow_port, or tenant entries; do not mix auth_token and tenant"); return -1; }
    if(c->enable_udp_dns && !c->enable_udp){snprintf(err,cap,"enable_udp_dns requires enable_udp");return -1;}
    if(c->enable_udp_dns && !c->dns_workers)c->dns_workers=2;
    if(!c->enable_udp_dns && c->dns_workers){snprintf(err,cap,"dns_workers requires enable_udp_dns");return -1;}
    if(c->tcp_total_buffer<c->tcp_channel_buffer){snprintf(err,cap,"tcp_total_buffer must be >= tcp_channel_buffer");return -1;}
    if(c->tcp_window>c->tcp_channel_buffer){snprintf(err,cap,"tcp_window_bytes must be <= tcp_channel_buffer");return -1;}
    if(c->tcp_session_window && !c->tcp_window){snprintf(err,cap,"session window requires channel window");return -1;}
    if(c->tcp_session_window && c->tcp_session_window<c->tcp_window){snprintf(err,cap,"session window must be >= channel window");return -1;}
    if(c->tcp_session_window>c->tcp_total_buffer){snprintf(err,cap,"tcp_session_window_bytes must be <= tcp_total_buffer");return -1;}
    if(c->max_accepted_sockets>c->tcp_max_channels){snprintf(err,cap,"max_accepted_sockets must be <= tcp_max_channels");return -1;}
    if(c->udp_max_sockets_per_peer>c->udp_max_sockets){snprintf(err,cap,"UDP per-peer socket limit exceeds total");return -1;}
    if(c->max_frame_bytes>c->peer_queue_bytes || c->max_frame_bytes>c->total_queue_bytes){snprintf(err,cap,"max_frame_bytes must fit in both outbound queue byte limits");return -1;}
    { size_t reserve=c->peer_queue_bytes/8u; if(reserve>65536u)reserve=65536u; if(c->total_queue_bytes<=reserve){snprintf(err,cap,"total_queue_bytes must exceed the reserved control capacity");return -1;} }
    err[0]='\0'; return 0;
}

typedef struct RelayPeerIdentity { uint64_t peer_id; size_t tenant_index; unsigned used; } RelayPeerIdentity;
typedef struct RelayRuntime { RelayServiceConfig cfg; FlatTunnelDestinationPolicy *policy; FlatTunnelDestinationPolicy *tenant_policy[RELAY_MAX_TENANTS]; FlatTunnelWsRelay *relay; RelayPeerIdentity peers[RELAY_PEER_MAP_SIZE]; } RelayRuntime;

static void audit_event(const char *event, uint64_t peer, const char *identity) {
    fprintf(stderr, "audit event=%s peer=%llu identity=%s\n", event,
            (unsigned long long)peer, identity && *identity ? identity : "unknown");
}

static void destroy_policies(FlatTunnelDestinationPolicy *policy,
                             FlatTunnelDestinationPolicy **tenant_policy,
                             size_t tenant_count) {
    size_t i;
    for (i = 0; i < tenant_count; ++i) {
        flat_tunnel_destination_policy_destroy(tenant_policy[i]);
        tenant_policy[i] = NULL;
    }
    flat_tunnel_destination_policy_destroy(policy);
}

static int build_policies(const RelayServiceConfig *cfg,
                          FlatTunnelDestinationPolicy **policy_out,
                          FlatTunnelDestinationPolicy **tenant_out,
                          char *error, size_t error_capacity) {
    FlatTunnelDestinationPolicyConfig pc;
    size_t i;
    memset(&pc, 0, sizeof pc);
    memset(tenant_out, 0, sizeof(FlatTunnelDestinationPolicy *) * RELAY_MAX_TENANTS);
    *policy_out = NULL;
    pc.allowed_hosts = cfg->host_ptrs;
    pc.allowed_host_count = cfg->host_count;
    pc.allowed_ports = cfg->ports;
    pc.allowed_port_count = cfg->port_count;
    pc.allow_private_addresses = cfg->allow_private;
    pc.allow_loopback_addresses = cfg->allow_loopback;
    pc.allow_link_local_addresses = cfg->allow_link_local;
    pc.allow_ip_literals = cfg->allow_ip_literals;
    *policy_out = flat_tunnel_destination_policy_create(&pc, error, error_capacity);
    if (!*policy_out) return -1;
    for (i = 0; i < cfg->tenant_count; ++i) {
        FlatTunnelDestinationPolicyConfig tc = pc;
        tc.allowed_hosts = cfg->tenants[i].host_ptrs;
        tc.allowed_host_count = cfg->tenants[i].host_count;
        tc.allowed_ports = cfg->tenants[i].ports;
        tc.allowed_port_count = cfg->tenants[i].port_count;
        tenant_out[i] = flat_tunnel_destination_policy_create(&tc, error, error_capacity);
        if (!tenant_out[i]) {
            destroy_policies(*policy_out, tenant_out, cfg->tenant_count);
            *policy_out = NULL;
            return -1;
        }
    }
    return 0;
}

/* The listener and transport capacities are constructed once at startup.
 * Reload intentionally changes only authentication and destination policy. */
static int reload_transport_compatible(const RelayServiceConfig *a,
                                       const RelayServiceConfig *b) {
    return !strcmp(a->listen_host, b->listen_host) && a->listen_port == b->listen_port &&
        a->max_peers == b->max_peers && a->max_frame_bytes == b->max_frame_bytes &&
        a->peer_queue_bytes == b->peer_queue_bytes && a->peer_queue_frames == b->peer_queue_frames &&
        a->total_queue_bytes == b->total_queue_bytes && a->tcp_max_channels == b->tcp_max_channels &&
        a->tcp_channel_buffer == b->tcp_channel_buffer && a->tcp_total_buffer == b->tcp_total_buffer &&
        a->tcp_window == b->tcp_window && a->tcp_session_window == b->tcp_session_window &&
        a->max_listeners == b->max_listeners && a->max_accepted_sockets == b->max_accepted_sockets &&
        a->udp_max_sockets == b->udp_max_sockets &&
        a->udp_max_sockets_per_peer == b->udp_max_sockets_per_peer &&
        a->udp_max_datagram_bytes == b->udp_max_datagram_bytes &&
        a->dns_workers == b->dns_workers && a->enable_tcp_listen == b->enable_tcp_listen &&
        a->enable_udp == b->enable_udp && a->enable_udp_dns == b->enable_udp_dns &&
        a->admin_port == b->admin_port;
}

static int reload_security_config(RelayRuntime *runtime, const char *path,
                                  char *error, size_t error_capacity) {
    RelayServiceConfig next;
    FlatTunnelDestinationPolicy *new_policy = NULL;
    FlatTunnelDestinationPolicy *new_tenant_policy[RELAY_MAX_TENANTS];
    FlatTunnelDestinationPolicy *old_policy;
    FlatTunnelDestinationPolicy *old_tenant_policy[RELAY_MAX_TENANTS];
    size_t old_tenant_count, i;
    uint64_t peers[RELAY_PEER_MAP_SIZE];
    size_t peer_count = 0;
    if (config_load(path, &next, error, error_capacity) != 0) return -1;
    if (!reload_transport_compatible(&runtime->cfg, &next)) {
        snprintf(error, error_capacity,
                 "reload may change tokens, tenant rules and destination policy only; transport settings require restart");
        return -1;
    }
    if (build_policies(&next, &new_policy, new_tenant_policy, error, error_capacity) != 0)
        return -1;

    /* Close all established peers before swapping identities/policies. This
     * makes token removal and destination-rule revocation immediate and avoids
     * carrying an old authorization snapshot into the new policy generation. */
    for (i = 0; i < RELAY_PEER_MAP_SIZE; ++i)
        if (runtime->peers[i].used) peers[peer_count++] = runtime->peers[i].peer_id;
    for (i = 0; i < peer_count; ++i)
        (void)flat_tunnel_ws_relay_close_peer(runtime->relay, peers[i]);

    old_policy = runtime->policy;
    old_tenant_count = runtime->cfg.tenant_count;
    memcpy(old_tenant_policy, runtime->tenant_policy, sizeof old_tenant_policy);
    runtime->cfg = next;
    runtime->policy = new_policy;
    memcpy(runtime->tenant_policy, new_tenant_policy, sizeof new_tenant_policy);
    destroy_policies(old_policy, old_tenant_policy, old_tenant_count);
    fprintf(stderr, "audit event=security_config_reloaded closed_peers=%zu tenants=%zu\n",
            peer_count, runtime->cfg.tenant_count);
    return 0;
}
static int verify_auth_peer(void *ctx,uint64_t peer,const unsigned char *token,size_t len){
    RelayRuntime*r=(RelayRuntime*)ctx;size_t i,j,active=0;RelayPeerIdentity *slot=NULL;
    for(j=0;j<RELAY_PEER_MAP_SIZE;j++){
        if(r->peers[j].used&&r->peers[j].peer_id==peer)return 0;
        if(!r->peers[j].used&&!slot)slot=&r->peers[j];
    }
    if(!slot)return 0;
    if(r->cfg.tenant_count){
        for(i=0;i<r->cfg.tenant_count;i++){
            size_t n=strlen(r->cfg.tenants[i].token);active=0;
            if(!flat_tunnel_constant_time_equal(token,len,(const unsigned char*)r->cfg.tenants[i].token,n))continue;
            for(j=0;j<RELAY_PEER_MAP_SIZE;j++)if(r->peers[j].used&&r->peers[j].tenant_index==i)active++;
            if(active>=RELAY_TENANT_MAX_PEERS)return 0;
            slot->peer_id=peer;slot->tenant_index=i;slot->used=1;audit_event("auth_accepted",peer,r->cfg.tenants[i].id);return 1;
        }
        audit_event("auth_rejected",peer,"tenant");
        return 0;
    }
    {size_t n=strlen(r->cfg.auth_token);if(flat_tunnel_constant_time_equal(token,len,(const unsigned char*)r->cfg.auth_token,n)){
        for(j=0;j<RELAY_PEER_MAP_SIZE;j++)if(r->peers[j].used)active++;
        if(active>=r->cfg.max_peers)return 0;
        slot->peer_id=peer;slot->tenant_index=SIZE_MAX;slot->used=1;audit_event("auth_accepted",peer,"legacy");return 1;
    }}
    audit_event("auth_rejected",peer,"legacy");
    return 0;
}
static RelayPeerIdentity *peer_identity(RelayRuntime*r,uint64_t peer){size_t i;for(i=0;i<RELAY_PEER_MAP_SIZE;i++)if(r->peers[i].used&&r->peers[i].peer_id==peer)return &r->peers[i];return NULL;}
static void peer_closed(void*ctx,uint64_t peer){RelayRuntime*r=(RelayRuntime*)ctx;RelayPeerIdentity*s=peer_identity(r,peer);if(s){audit_event("peer_closed",peer,s->tenant_index<r->cfg.tenant_count?r->cfg.tenants[s->tenant_index].id:"legacy");memset(s,0,sizeof *s);}}
static int bridge_send(void *ctx,uint64_t peer,const FlatTunnelMessage *message){RelayRuntime*r=(RelayRuntime*)ctx;return r&&r->relay?flat_tunnel_ws_relay_tcp_bridge_send(r->relay,peer,message):-1;}
static int relay_host_equal(const unsigned char *host,size_t host_len,const char *rule){size_t n=strlen(rule),i;if(host_len&&host[host_len-1]=='.')host_len--;if(n&&rule[n-1]=='.')n--;if(host_len!=n)return 0;for(i=0;i<n;i++){unsigned char a=host[i],b=(unsigned char)rule[i];if(a>='A'&&a<='Z')a=(unsigned char)(a+('a'-'A'));if(b>='A'&&b<='Z')b=(unsigned char)(b+('a'-'A'));if(a!=b)return 0;}return 1;}
static int auth_host(RelayRuntime*r,uint64_t peer,const unsigned char*h,uint16_t hn,uint16_t port){RelayPeerIdentity*s=peer_identity(r,peer);size_t i;int allowed=0;const char*identity="unbound";if(!s)goto denied;if(s->tenant_index==SIZE_MAX){identity="legacy";allowed=flat_tunnel_destination_policy_check_host(r->policy,h,hn,port);if(allowed)return 0;goto denied;}if(s->tenant_index>=r->cfg.tenant_count)goto denied;identity=r->cfg.tenants[s->tenant_index].id;{RelayTenantConfig*t=&r->cfg.tenants[s->tenant_index];for(i=0;i<t->rule_count;i++)if(port>=t->rules[i].first_port&&port<=t->rules[i].last_port&&relay_host_equal(h,hn,t->rules[i].host)){allowed=flat_tunnel_destination_policy_check_host(r->tenant_policy[s->tenant_index],h,hn,port);if(allowed)return 0;break;}}denied:audit_event("destination_denied",peer,identity);return -1;}
static int authorize_open(void*ctx,uint64_t peer,const unsigned char*h,uint16_t hn,uint16_t port){return auth_host((RelayRuntime*)ctx,peer,h,hn,port);}
static int authorize_listen(void*ctx,uint64_t peer,const unsigned char*h,uint16_t hn,uint16_t port){RelayRuntime*r=(RelayRuntime*)ctx;return r->cfg.enable_tcp_listen?auth_host(r,peer,h,hn,port):-1;}
static int authorize_udp(void*ctx,uint64_t peer,const unsigned char*h,uint16_t hn,uint16_t port){RelayRuntime*r=(RelayRuntime*)ctx;return r->cfg.enable_udp?auth_host(r,peer,h,hn,port):-1;}
#ifndef _WIN32
static int admin_listener_start(uint16_t port, uint16_t *bound_port) {
    int fd, flags, one = 1;
    struct sockaddr_in addr;
    socklen_t len = (socklen_t)sizeof addr;
    if (!port) { if (bound_port) *bound_port = 0; return -1; }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, 16) != 0) {
        close(fd); return -1;
    }
    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) { close(fd); return -1; }
    if (bound_port && getsockname(fd, (struct sockaddr *)&addr, &len) == 0)
        *bound_port = ntohs(addr.sin_port);
    return fd;
}

static void admin_write_response(int fd, const char *status, const char *type,
                                 const char *body, size_t body_len) {
    char header[256]; int n;
#ifdef MSG_NOSIGNAL
    const int send_flags = MSG_NOSIGNAL;
#else
    const int send_flags = 0;
#endif
    n = snprintf(header, sizeof header,
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n",
        status, type, body_len);
    if (n > 0 && (size_t)n < sizeof header) {
        { size_t off = 0; ssize_t sent;
          while (off < (size_t)n) { sent = send(fd, header + off, (size_t)n - off, send_flags); if (sent <= 0) break; off += (size_t)sent; }
          off = 0;
          while (off < body_len) { sent = send(fd, body + off, body_len - off, send_flags); if (sent <= 0) break; off += (size_t)sent; }
        }
    }
}

static void admin_handle_one(int listener, RelayRuntime *r) {
    int fd; struct sockaddr_in remote; socklen_t remote_len = (socklen_t)sizeof remote;
    char request[1024], body[8192]; ssize_t got; size_t used = 0; int n;
    struct timeval io_timeout; FlatTunnelWsRelayStats st;
    fd = accept(listener, (struct sockaddr *)&remote, &remote_len);
    if (fd < 0) return;
    /* The listener is bound to 127.0.0.1. Also reject any non-loopback peer
     * defensively in case the socket setup is changed in a future revision. */
    if (remote.sin_family != AF_INET || ntohl(remote.sin_addr.s_addr) != INADDR_LOOPBACK) {
        close(fd); return;
    }
    io_timeout.tv_sec = 0; io_timeout.tv_usec = 200000;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io_timeout, sizeof io_timeout);
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io_timeout, sizeof io_timeout);
    while (used < sizeof request - 1u) {
        got = recv(fd, request + used, sizeof request - 1u - used, 0);
        if (got > 0) { used += (size_t)got; request[used] = '\0';
            if (strstr(request, "\r\n\r\n")) break;
        } else break;
    }
    if (!used) { close(fd); return; }
    request[used] = '\0';
    if (!strncmp(request, "GET /health ", 12)) {
        static const char health[] = "{\"status\":\"ok\"}\n";
        admin_write_response(fd, "200 OK", "application/json", health, sizeof health - 1u);
    } else if (!strncmp(request, "GET /ready ", 11)) {
        static const char ready[] = "{\"status\":\"ready\"}\n";
        admin_write_response(fd, "200 OK", "application/json", ready, sizeof ready - 1u);
    } else if (!strncmp(request, "GET /metrics ", 13)) {
        size_t i, tenant_peers;
        flat_tunnel_ws_relay_get_stats(r->relay, &st);
        n = snprintf(body, sizeof body,
            "# HELP flat_tunnel_up Relay process readiness.\n# TYPE flat_tunnel_up gauge\nflat_tunnel_up 1\n"
            "# HELP flat_tunnel_peers_active Authenticated active peers.\n# TYPE flat_tunnel_peers_active gauge\nflat_tunnel_peers_active %zu\n"
            "flat_tunnel_pending_upgrades %zu\nflat_tunnel_rejected_connections_total %zu\n"
            "flat_tunnel_tcp_channels %zu\nflat_tunnel_tcp_buffered_bytes %zu\n"
            "flat_tunnel_udp_sockets %zu\nflat_tunnel_udp_pending_bytes %zu\n"
            "flat_tunnel_queued_bytes %zu\nflat_tunnel_queued_frames %zu\n"
            "flat_tunnel_queued_control_bytes %zu\nflat_tunnel_queued_control_frames %zu\n"
            "flat_tunnel_backpressure_events_total %llu\n",
            st.active_peers, st.pending_upgrades, st.rejected_connections,
            st.tcp_channels, st.tcp_buffered_bytes, st.udp_sockets, st.udp_pending_bytes,
            st.queued_bytes, st.queued_frames, st.queued_control_bytes,
            st.queued_control_frames, (unsigned long long)st.backpressure_events);
        if (n < 0 || (size_t)n >= sizeof body) n = 0;
        for (i = 0; n > 0 && i < r->cfg.tenant_count; ++i) {
            size_t j; tenant_peers = 0;
            for (j = 0; j < RELAY_PEER_MAP_SIZE; ++j)
                if (r->peers[j].used && r->peers[j].tenant_index == i) tenant_peers++;
            if ((size_t)n < sizeof body)
                n += snprintf(body + n, sizeof body - (size_t)n,
                    "flat_tunnel_tenant_peers_active{tenant=\"%s\"} %zu\n",
                    r->cfg.tenants[i].id, tenant_peers);
        }
        if (n < 0 || (size_t)n >= sizeof body) n = 0;
        admin_write_response(fd, "200 OK", "text/plain; version=0.0.4; charset=utf-8", body, (size_t)n);
    } else {
        static const char not_found[] = "not found\n";
        admin_write_response(fd, "404 Not Found", "text/plain", not_found, sizeof not_found - 1u);
    }
    close(fd);
}
#else
static int admin_listener_start(uint16_t port, uint16_t *bound_port) { (void)port; if(bound_port)*bound_port=0; return -1; }
static void admin_handle_one(int listener, RelayRuntime *r) { (void)listener; (void)r; }
#endif

static void print_stats(RelayRuntime*r){FlatTunnelWsRelayStats s;flat_tunnel_ws_relay_get_stats(r->relay,&s);fprintf(stderr,"status=ready peers=%zu pending=%zu rejected=%zu tcp_channels=%zu tcp_buffered=%zu udp_sockets=%zu udp_pending=%zu queued_bytes=%zu queued_frames=%zu backpressure=%llu\n",s.active_peers,s.pending_upgrades,s.rejected_connections,s.tcp_channels,s.tcp_buffered_bytes,s.udp_sockets,s.udp_pending_bytes,s.queued_bytes,s.queued_frames,(unsigned long long)s.backpressure_events);}
static void usage(const char*argv0){printf("FlatL Remote Tunnel Relay\nUsage: %s --config FILE [--check-config]\n       %s --version\n       %s --help\n",argv0,argv0,argv0);}
int main(int argc,char**argv){
    RelayServiceConfig cfg; RelayRuntime runtime; FlatTunnelTcpBridgeConfig bc; FlatTunnelTcpBridgeCallbacks bcb; FlatTunnelWsRelayConfig rc; FlatTunnelWsRelayCallbacks rcb; FlatTunnelTcpBridge*bridge=NULL; char error[256]; const char*config_path=NULL; int check=0,i,exit_code=1,admin_fd=-1; uint16_t bound=0,admin_bound=0;
    memset(&runtime,0,sizeof runtime);
    for(i=1;i<argc;i++){if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){usage(argv[0]);return 0;}else if(!strcmp(argv[i],"--version")){puts("flat-tunnel-relay 1.0 (FLT1)");return 0;}else if(!strcmp(argv[i],"--check-config")){check=1;}else if(!strcmp(argv[i],"--config")&&i+1<argc){config_path=argv[++i];}else{usage(argv[0]);return 2;}}
    if(!config_path){usage(argv[0]);return 2;}
    if(config_load(config_path,&cfg,error,sizeof error)!=0){fprintf(stderr,"config error: %s\n",error);return 2;}
    if(check){printf("configuration valid: listen=%s:%u admin_port=%u peers=%zu tcp_listen=%s udp=%s dns_workers=%u allow_hosts=%zu allow_port_ranges=%zu\n",cfg.listen_host,cfg.listen_port,cfg.admin_port,cfg.max_peers,cfg.enable_tcp_listen?"enabled":"disabled",cfg.enable_udp?"enabled":"disabled",cfg.dns_workers,cfg.host_count,cfg.port_count);if(cfg.tenant_count)printf("tenants=%zu per_tenant_peer_limit=%u\n",cfg.tenant_count,RELAY_TENANT_MAX_PEERS);return 0;}
    runtime.cfg=cfg;
    if(build_policies(&cfg,&runtime.policy,runtime.tenant_policy,error,sizeof error)!=0){fprintf(stderr,"policy error: %s\n",error);goto done;}
    memset(&bc,0,sizeof bc);bc.open.resolver_workers=2;bc.open.max_pending=128;bc.open.max_channels=cfg.tcp_max_channels;bc.open.timeout_ms=10000;
    bc.forward.max_channels=cfg.tcp_max_channels;bc.forward.per_channel_buffer_bytes=cfg.tcp_channel_buffer;bc.forward.total_buffer_bytes=cfg.tcp_total_buffer;bc.forward.io_budget_bytes=65536;bc.forward.window_bytes=cfg.tcp_window;bc.forward.session_window_bytes=cfg.tcp_session_window;
    if(cfg.enable_tcp_listen){bc.listener.max_listeners=cfg.max_listeners;bc.listener.max_peers=cfg.max_peers;bc.listener.max_accepted_sockets=cfg.max_accepted_sockets;bc.listener.max_accepts_per_poll=8;bc.listener.default_backlog=32;}
    if(cfg.enable_udp){bc.udp.max_sockets=cfg.udp_max_sockets;bc.udp.max_sockets_per_peer=cfg.udp_max_sockets_per_peer;bc.udp.max_datagrams_per_poll=16;bc.udp.max_datagram_bytes=cfg.udp_max_datagram_bytes;bc.udp.dns_workers=cfg.dns_workers;bc.udp.dns_max_pending=cfg.dns_workers?128:0;bc.udp.dns_timeout_ms=cfg.dns_workers?5000:0;}
    memset(&bcb,0,sizeof bcb);bcb.send_message=bridge_send;
    if (bc.open.max_pending > bc.open.max_channels) bc.open.max_pending = bc.open.max_channels;
    bridge=flat_tunnel_tcp_bridge_create(runtime.policy,&bc,&bcb,&runtime);if(!bridge){fprintf(stderr,"unable to create TCP/UDP bridge\n");goto done;}
    memset(&rc,0,sizeof rc);memset(&rcb,0,sizeof rcb);rcb.verify_auth_peer=verify_auth_peer;rcb.on_peer_close=peer_closed;rcb.authorize_tcp_open=authorize_open;rcb.authorize_tcp_listen=authorize_listen;rcb.authorize_udp_bind=authorize_udp;rc.callbacks=rcb;rc.callback_context=&runtime;rc.backlog=64;rc.max_peers=cfg.max_peers;rc.max_pending_upgrades=cfg.max_peers/2+1;rc.max_frame_bytes=cfg.max_frame_bytes;rc.max_peer_queue_bytes=cfg.peer_queue_bytes;rc.max_peer_queue_frames=cfg.peer_queue_frames;rc.max_total_queue_bytes=cfg.total_queue_bytes;
    if(flat_tunnel_ws_relay_start(cfg.listen_host,cfg.listen_port,&rc,&runtime.relay,&bound,error,sizeof error)!=0){fprintf(stderr,"relay start failed: %s\n",error);goto done;}
    if(flat_tunnel_ws_relay_attach_tcp_bridge(runtime.relay,bridge)!=0){fprintf(stderr,"unable to attach bridge\n");goto done;}
    if (cfg.admin_port) { admin_fd=admin_listener_start(cfg.admin_port,&admin_bound); if(admin_fd<0){fprintf(stderr,"admin listener start failed on 127.0.0.1:%u\n",cfg.admin_port);goto done;} }
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);
#ifdef SIGHUP
    signal(SIGHUP,on_signal);
#endif
#ifdef SIGUSR1
    signal(SIGUSR1,on_signal);
#endif
    fprintf(stderr,"flat-tunnel-relay listening on %s:%u (TLS must be terminated by a trusted reverse proxy; token authentication enabled)\n",cfg.listen_host,bound);
    if (admin_fd >= 0) fprintf(stderr,"admin HTTP listening on 127.0.0.1:%u (/health /ready /metrics)\n",admin_bound);
    while(!g_stop){int pr=flat_tunnel_ws_relay_poll(runtime.relay,100,error,sizeof error);if(pr<0){fprintf(stderr,"relay poll failed: %s\n",error);goto done;}
#ifdef SIGHUP
        if(g_reload){g_reload=0;if(reload_security_config(&runtime,config_path,error,sizeof error)!=0)fprintf(stderr,"security config reload rejected: %s\n",error);else fprintf(stderr,"security config reload complete\n");}
#endif
        if(g_stats){g_stats=0;print_stats(&runtime);}
        if(admin_fd>=0)admin_handle_one(admin_fd,&runtime);}
    fprintf(stderr,"stopping: closing listeners, peers and channels\n");exit_code=0;
done:
#ifndef _WIN32
    if(admin_fd>=0)close(admin_fd);
#endif
    if(runtime.relay){flat_tunnel_ws_relay_detach_tcp_bridge(runtime.relay);flat_tunnel_ws_relay_destroy(runtime.relay);runtime.relay=NULL;}
    flat_tunnel_tcp_bridge_destroy(bridge);destroy_policies(runtime.policy,runtime.tenant_policy,runtime.cfg.tenant_count);
    return exit_code;
}
