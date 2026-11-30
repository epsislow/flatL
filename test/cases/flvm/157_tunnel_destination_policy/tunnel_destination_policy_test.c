#include "flat_tunnel_destination_policy.h"
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

static int address(FlatTunnelDestinationPolicy *p, const char *ip, uint16_t port) {
    FlatTcpAddress a;
    return flat_tcp_address_parse(ip,port,&a)==0 &&
        flat_tunnel_destination_policy_check_address(p,&a);
}

int main(void) {
    static const char *hosts[] = {"api.example.com", "db.internal.example"};
    static const FlatTunnelPortRange ports[] = {{443,443},{8443,8444}};
    FlatTunnelDestinationPolicyConfig cfg;
    FlatTunnelDestinationPolicy *p;
    char error[128];
    memset(&cfg,0,sizeof cfg);
    cfg.allowed_hosts=hosts; cfg.allowed_host_count=2;
    cfg.allowed_ports=ports; cfg.allowed_port_count=2;
    cfg.allow_ip_literals=1;
    p=flat_tunnel_destination_policy_create(&cfg,error,sizeof error);
    CHECK(p!=NULL);
    CHECK(flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"API.Example.Com.",16,443));
    CHECK(flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"db.internal.example",19,8443));
    CHECK(flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"8.8.8.8",7,443));
    CHECK(!flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"sub.api.example.com",19,443));
    CHECK(!flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"api.example.com",15,80));
    CHECK(!flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"127.0.0.1",9,443));
    CHECK(!flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"169.254.169.254",15,443));
    CHECK(address(p,"8.8.8.8",443));
    CHECK(address(p,"2606:4700:4700::1111",443));
    CHECK(!address(p,"10.1.2.3",443));
    CHECK(!address(p,"172.16.0.1",443));
    CHECK(!address(p,"192.168.1.1",443));
    CHECK(!address(p,"100.64.0.1",443));
    CHECK(!address(p,"127.0.0.1",443));
    CHECK(!address(p,"169.254.169.254",443));
    CHECK(!address(p,"0.0.0.0",443));
    CHECK(!address(p,"224.0.0.1",443));
    CHECK(!address(p,"192.0.2.1",443));
    CHECK(!address(p,"198.51.100.1",443));
    CHECK(!address(p,"203.0.113.1",443));
    CHECK(!address(p,"::",443));
    CHECK(!address(p,"::1",443));
    CHECK(!address(p,"fe80::1",443));
    CHECK(!address(p,"fc00::1",443));
    CHECK(!address(p,"ff02::1",443));
    CHECK(!address(p,"2001:db8::1",443));
    CHECK(!address(p,"2001::1",443));
    CHECK(!address(p,"2002::1",443));
    CHECK(!address(p,"64:ff9b::808:808",443));
    CHECK(!address(p,"64:ff9b:1::1",443));
    CHECK(!address(p,"::ffff:127.0.0.1",443));
    CHECK(!address(p,"192.88.99.1",443));
    CHECK(!address(p,"8.8.8.8",80));
    flat_tunnel_destination_policy_destroy(p);

    cfg.allow_ip_literals=0;
    p=flat_tunnel_destination_policy_create(&cfg,error,sizeof error);
    CHECK(p!=NULL);
    CHECK(!flat_tunnel_destination_policy_check_host(p,(const unsigned char*)"8.8.8.8",7,443));
    flat_tunnel_destination_policy_destroy(p);
    cfg.allow_ip_literals=1;

    cfg.allow_private_addresses=1;
    p=flat_tunnel_destination_policy_create(&cfg,error,sizeof error);
    CHECK(p!=NULL);
    CHECK(address(p,"10.1.2.3",443));
    CHECK(address(p,"172.16.0.1",443));
    CHECK(address(p,"192.168.1.1",443));
    CHECK(address(p,"fc00::1",443));
    CHECK(!address(p,"127.0.0.1",443));
    CHECK(!address(p,"169.254.1.1",443));
    flat_tunnel_destination_policy_destroy(p);

    cfg.allow_loopback_addresses=1; cfg.allow_link_local_addresses=1;
    p=flat_tunnel_destination_policy_create(&cfg,error,sizeof error);
    CHECK(p!=NULL);
    CHECK(address(p,"127.0.0.1",443));
    CHECK(address(p,"::1",443));
    CHECK(address(p,"169.254.1.1",443));
    CHECK(address(p,"fe80::1",443));
    flat_tunnel_destination_policy_destroy(p);

    cfg.allowed_ports=ports; cfg.allowed_port_count=1;
    {
        FlatTunnelPortRange invalid={0,10}; cfg.allowed_ports=&invalid;
        CHECK(flat_tunnel_destination_policy_create(&cfg,error,sizeof error)==NULL);
    }
    puts("tunnel-destination-policy-validated");
    return 0;
}
