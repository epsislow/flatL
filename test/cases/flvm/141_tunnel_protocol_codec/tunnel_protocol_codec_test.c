#include "flat_tunnel_protocol.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

static int test_round_trip(void) {
    const unsigned char payload[] = {0x00,0x41,0x00,0xff,0x7e};
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE + sizeof payload];
    size_t length = 0; FlatTunnelFrame in, out;
    memset(&in,0,sizeof in); in.version=1; in.type=FLAT_TUNNEL_TCP_DATA;
    in.channel_id=0x10203040u; in.payload=payload; in.payload_length=sizeof payload;
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&length)==0);
    CHECK(length==sizeof wire && memcmp(wire,"FLT1",4)==0);
    CHECK(wire[8]==0x10 && wire[9]==0x20 && wire[10]==0x30 && wire[11]==0x40);
    CHECK(flat_tunnel_frame_decode(wire,length,&out)==0);
    CHECK(out.version==1 && out.type==in.type && out.channel_id==in.channel_id);
    CHECK(out.payload_length==sizeof payload && memcmp(out.payload,payload,sizeof payload)==0);
    return 0;
}
static int test_empty_payload(void) {
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE]; size_t length=0;
    FlatTunnelFrame in,out; memset(&in,0,sizeof in); in.version=1;
    in.type=FLAT_TUNNEL_UDP_CLOSE; in.channel_id=7;
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&length)==0);
    CHECK(length==sizeof wire && flat_tunnel_frame_decode(wire,length,&out)==0);
    CHECK(out.payload_length==0 && out.payload==NULL); return 0;
}
static int test_malformed(void) {
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE+4]; const unsigned char p[]={1,2,3,4};
    size_t n=0; FlatTunnelFrame in,out; memset(&in,0,sizeof in);
    in.version=1; in.type=FLAT_TUNNEL_UDP_DATAGRAM; in.channel_id=9;
    in.payload=p; in.payload_length=sizeof p;
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&n)==0);
    wire[0]='X'; CHECK(flat_tunnel_frame_decode(wire,n,&out)!=0);
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&n)==0);
    wire[4]=2; CHECK(flat_tunnel_frame_decode(wire,n,&out)!=0);
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&n)==0);
    wire[5]=0x7f; CHECK(flat_tunnel_frame_decode(wire,n,&out)!=0);
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&n)==0);
    wire[7]=1; CHECK(flat_tunnel_frame_decode(wire,n,&out)!=0);
    CHECK(flat_tunnel_frame_encode(&in,wire,sizeof wire,&n)==0);
    CHECK(flat_tunnel_frame_decode(wire,n-1,&out)!=0);
    CHECK(flat_tunnel_frame_decode(wire,n+1,&out)!=0);
    CHECK(flat_tunnel_frame_decode(wire,FLAT_TUNNEL_HEADER_SIZE-1,&out)!=0);
    return 0;
}
static int test_invalid_encode(void) {
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE+4], payload[4]={0}; size_t n=0;
    FlatTunnelFrame f; memset(&f,0,sizeof f); f.version=1; f.type=FLAT_TUNNEL_PING;
    f.payload=payload; f.payload_length=sizeof payload;
    CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)==0);
    f.flags=1; CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)!=0);
    f.flags=0; f.payload_length=FLAT_TUNNEL_MAX_PAYLOAD+1u;
    CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)!=0);
    f.payload_length=1; f.payload=NULL; CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)!=0);
    f.payload=payload; f.type=0; CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)!=0);
    f.type=FLAT_TUNNEL_PING; f.version=2; CHECK(flat_tunnel_frame_encode(&f,wire,sizeof wire,&n)!=0);
    f.version=1; CHECK(flat_tunnel_frame_encode(&f,wire,FLAT_TUNNEL_HEADER_SIZE,&n)!=0);
    return 0;
}
static int test_oversized_header(void) {
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE]={'F','L','T','1',1,FLAT_TUNNEL_TCP_DATA,0,0,0,0,0,1,0,0x10,0,1};
    FlatTunnelFrame out; CHECK(flat_tunnel_frame_decode(wire,sizeof wire,&out)!=0); return 0;
}
int main(void) {
    CHECK(test_round_trip()==0); CHECK(test_empty_payload()==0);
    CHECK(test_malformed()==0); CHECK(test_invalid_encode()==0);
    CHECK(test_oversized_header()==0); puts("tunnel-protocol-codec-ok"); return 0;
}
