#ifndef RAW_H
#define RAW_H
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define SERVER_PORT 39010
static int raw_send(int fd,struct in_addr src,struct in_addr dst,uint16_t sp,uint16_t dp,const char *msg) {
    size_t count=strlen(msg);
    if(count>1000)return -1;
    unsigned char pkt[sizeof(struct iphdr)+sizeof(struct udphdr)+1001]= {
        0
    };
    struct iphdr *ip=(void*)pkt;
    struct udphdr *udp=(void*)(pkt+sizeof *ip);
    ip->version=4;
    ip->ihl=5;
    ip->tos=0;
    ip->tot_len=htons((uint16_t)(sizeof *ip+sizeof *udp+count));
    ip->id=0;
    ip->frag_off=0;
    ip->ttl=64;
    ip->protocol=IPPROTO_UDP;
    ip->saddr=src.s_addr;
    ip->daddr=dst.s_addr;
    udp->source=htons(sp);
    udp->dest=htons(dp);
    udp->len=htons((uint16_t)(sizeof *udp+count));
    udp->check=0;
    memcpy(pkt+sizeof *ip+sizeof *udp,msg,count);
    struct sockaddr_in addr= {
        .sin_family=AF_INET,.sin_addr=dst
    };
    return sendto(fd,pkt,sizeof *ip+sizeof *udp+count,0,(void*)&addr,sizeof addr)<0?-1:0;
}

static int parse_packet(const unsigned char *buf,ssize_t len,struct in_addr *src,struct in_addr *dst,uint16_t *sp,uint16_t *dp,char *text,size_t cap) {
    if(len<28)return 0;
    const struct iphdr *ip=(const void*)buf;
    size_t ihl=(size_t)ip->ihl*4;
    if(ip->version!=4||ihl<20||ip->protocol!=IPPROTO_UDP||len<(ssize_t)(ihl+8)||(ntohs(ip->frag_off)&0x1fff))return 0;
    const struct udphdr *udp=(const void*)(buf+ihl);
    size_t bytes=(size_t)len-ihl-8;
    if(bytes>=cap)bytes=cap-1;
    memcpy(text,buf+ihl+8,bytes);
    text[bytes]=0;
    src->s_addr=ip->saddr;
    dst->s_addr=ip->daddr;
    *sp=ntohs(udp->source);
    *dp=ntohs(udp->dest);
    return 1;
}

static int make_raw(void) {
    int fd=socket(AF_INET,SOCK_RAW,IPPROTO_UDP);
    if(fd<0) {
        perror("raw socket (sudo required)");
        return -1;
    }
    int yes=1;
    if(setsockopt(fd,IPPROTO_IP,IP_HDRINCL,&yes,sizeof yes)) {
        perror("IP_HDRINCL");
        close(fd);
        return -1;
    }
    return fd;
}

#endif
