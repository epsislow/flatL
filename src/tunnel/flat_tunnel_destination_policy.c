#include "flat_tunnel_destination_policy.h"
#include "flat_tunnel_messages.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <arpa/inet.h>

struct FlatTunnelDestinationPolicy {
    char **hosts;
    size_t host_count;
    FlatTunnelPortRange *ports;
    size_t port_count;
    int allow_private;
    int allow_loopback;
    int allow_link_local;
    int allow_ip_literals;
};

static void policy_error(char *out, size_t cap, const char *message) {
    if (out && cap) snprintf(out, cap, "%s", message);
}

static char *canonical_host(const unsigned char *host, size_t length) {
    char *copy;
    size_t i;
    if (!host || !length || length > FLAT_TUNNEL_HOST_MAX) return NULL;
    copy = (char *)malloc(length + 1);
    if (!copy) return NULL;
    for (i = 0; i < length; ++i) {
        unsigned char c = host[i];
        if (c == 0 || c <= 0x20 || c >= 0x7f) { free(copy); return NULL; }
        copy[i] = (char)tolower(c);
    }
    copy[length] = '\0';
    if (length > 1 && copy[length - 1] == '.') copy[--length] = '\0';
    if (!length) { free(copy); return NULL; }
    return copy;
}

static int port_allowed(const FlatTunnelDestinationPolicy *p, uint16_t port) {
    size_t i;
    for (i = 0; i < p->port_count; ++i)
        if (port >= p->ports[i].first && port <= p->ports[i].last) return 1;
    return 0;
}

static int v4_in(const unsigned char *a, unsigned x, unsigned y, unsigned z, unsigned w) {
    return a[0] == x && a[1] == y && a[2] == z && a[3] == w;
}

static int check_v4(const FlatTunnelDestinationPolicy *p, const unsigned char *a) {
    /* Always reject unspecified, multicast, limited broadcast and reserved. */
    if (a[0] == 0 || a[0] >= 224 || v4_in(a,255,255,255,255)) return 0;
    /* Documentation, benchmarking and protocol-assignment ranges are not
     * globally routable destinations either. */
    if ((a[0] == 192 && a[1] == 0 && a[2] == 2) ||
        (a[0] == 198 && a[1] == 51 && a[2] == 100) ||
        (a[0] == 203 && a[1] == 0 && a[2] == 113) ||
        (a[0] == 192 && a[1] == 88 && a[2] == 99) ||
        (a[0] == 198 && a[1] == 18) ||
        (a[0] == 198 && a[1] == 19) ||
        (a[0] == 192 && a[1] == 0 && a[2] == 0)) return 0;
    if (a[0] == 127) return p->allow_loopback;
    if (a[0] == 169 && a[1] == 254) return p->allow_link_local;
    if ((a[0] == 10) || (a[0] == 172 && a[1] >= 16 && a[1] <= 31) ||
        (a[0] == 192 && a[1] == 168) ||
        (a[0] == 100 && a[1] >= 64 && a[1] <= 127))
        return p->allow_private;
    return 1;
}

static int check_v6(const FlatTunnelDestinationPolicy *p, const unsigned char *a) {
    static const unsigned char zero[16] = {0};
    static const unsigned char loopback[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
    size_t i;
    int all_zero = 1;
    for (i = 0; i < 16; ++i) if (a[i]) { all_zero = 0; break; }
    if (all_zero) return 0;
    if (memcmp(a, loopback, 16) == 0) return p->allow_loopback;
    if (a[0] == 0xff) return 0; /* multicast */
    if ((a[0] & 0xfe) == 0xfc) return p->allow_private; /* ULA */
    if (a[0] == 0xfe && (a[1] & 0xc0) == 0x80) return p->allow_link_local;
    /* IPv4-mapped IPv6: apply the IPv4 policy to the embedded address. */
    if (!memcmp(a, zero, 10) && a[10] == 0xff && a[11] == 0xff)
        return check_v4(p, a + 12);
    /* Only global-unicast 2000::/3 is accepted. Exclude protocol-assignment,
     * documentation, 6to4 and NAT64 translation prefixes, which can obscure
     * the effective destination address. */
    if ((a[0] & 0xe0) != 0x20) return 0;
    if (a[0] == 0x20 && a[1] == 0x01 && a[2] == 0x0d && a[3] == 0xb8) return 0;
    if (a[0] == 0x20 && a[1] == 0x01 && a[2] == 0x00 && (a[3] & 0x80) == 0) return 0;
    if (a[0] == 0x20 && a[1] == 0x02) return 0;
    if (a[0] == 0x00 && a[1] == 0x64 && a[2] == 0xff && a[3] == 0x9b &&
        a[4] == 0 && a[5] == 0 && a[6] == 0 && a[7] == 0 &&
        a[8] == 0 && a[9] == 0 && a[10] == 0 && a[11] == 0) return 0;
    if (a[0] == 0x00 && a[1] == 0x64 && a[2] == 0xff && a[3] == 0x9b &&
        a[4] == 0 && a[5] == 1) return 0;
    return 1;
}

FlatTunnelDestinationPolicy *flat_tunnel_destination_policy_create(
    const FlatTunnelDestinationPolicyConfig *config,
    char *error, size_t error_capacity) {
    FlatTunnelDestinationPolicy *p;
    size_t i;
    if (!config || (config->allowed_host_count && !config->allowed_hosts) ||
        (config->allowed_port_count && !config->allowed_ports) ||
        config->allowed_host_count > 4096 || config->allowed_port_count > 4096) {
        policy_error(error,error_capacity,"invalid destination policy configuration"); return NULL;
    }
    p = (FlatTunnelDestinationPolicy *)calloc(1,sizeof *p);
    if (!p) { policy_error(error,error_capacity,"out of memory"); return NULL; }
    p->allow_private = !!config->allow_private_addresses;
    p->allow_loopback = !!config->allow_loopback_addresses;
    p->allow_link_local = !!config->allow_link_local_addresses;
    p->allow_ip_literals = !!config->allow_ip_literals;
    if (config->allowed_host_count) {
        p->hosts = (char **)calloc(config->allowed_host_count,sizeof *p->hosts);
        if (!p->hosts) goto oom;
        for (i=0;i<config->allowed_host_count;i++) {
            const char *h=config->allowed_hosts[i];
            if (!h || !*h) goto invalid;
            p->hosts[i]=canonical_host((const unsigned char *)h,strlen(h));
            if (!p->hosts[i]) goto invalid;
            p->host_count++;
        }
    }
    if (config->allowed_port_count) {
        p->ports=(FlatTunnelPortRange *)malloc(config->allowed_port_count*sizeof *p->ports);
        if (!p->ports) goto oom;
        for(i=0;i<config->allowed_port_count;i++) {
            if (!config->allowed_ports[i].first ||
                config->allowed_ports[i].first>config->allowed_ports[i].last) goto invalid;
            p->ports[i]=config->allowed_ports[i]; p->port_count++;
        }
    }
    if (error && error_capacity) error[0]='\0';
    return p;
invalid:
    policy_error(error,error_capacity,"invalid host or port rule");
    flat_tunnel_destination_policy_destroy(p); return NULL;
oom:
    policy_error(error,error_capacity,"out of memory");
    flat_tunnel_destination_policy_destroy(p); return NULL;
}

void flat_tunnel_destination_policy_destroy(FlatTunnelDestinationPolicy *p) {
    size_t i;
    if (!p) return;
    for(i=0;i<p->host_count;i++) free(p->hosts[i]);
    free(p->hosts); free(p->ports); memset(p,0,sizeof *p); free(p);
}

int flat_tunnel_destination_policy_check_address(
    const FlatTunnelDestinationPolicy *p, const FlatTcpAddress *address) {
    if (!p || !address || !port_allowed(p,address->port)) return 0;
    if (address->family==4) return check_v4(p,address->address);
    if (address->family==6) return check_v6(p,address->address);
    return 0;
}

int flat_tunnel_destination_policy_check_host(
    const FlatTunnelDestinationPolicy *p,
    const unsigned char *host, size_t host_length, uint16_t port) {
    char *name;
    FlatTcpAddress address;
    size_t i;
    int is_ip = 0;
    if (!p || !port_allowed(p,port)) return 0;
    name=canonical_host(host,host_length);
    if (!name) return 0;
    /* Accept bracketed IPv6 literals in the same form used by URL hosts. */
    if (name[0]=='[') {
        size_t n=strlen(name);
        if (n<4 || name[n-1]!=']') { free(name); return 0; }
        memmove(name,name+1,n-2); name[n-2]='\0';
    }
    if (flat_tcp_address_parse(name,port,&address)==0) is_ip=1;
    if (is_ip) {
        int ok=p->allow_ip_literals && flat_tunnel_destination_policy_check_address(p,&address);
        free(name); return ok;
    }
    for(i=0;i<p->host_count;i++) if (strcmp(name,p->hosts[i])==0) { free(name); return 1; }
    free(name); return 0;
}
