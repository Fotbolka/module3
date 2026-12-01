#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop=0;
static void on_sig(int s) {
    (void)s;
    stop=1;
}

static double elapsed(struct timespec a,struct timespec b) {
    return (double)(b.tv_sec-a.tv_sec)+1e-9*(b.tv_nsec-a.tv_nsec);
}

static void mac(char *dst,const unsigned char *p) {
    sprintf(dst,"%02x:%02x:%02x:%02x:%02x:%02x",p[0],p[1],p[2],p[3],p[4],p[5]);
}

int main(int argc,char **argv) {
    if(argc<3||argc>4||(strcmp(argv[1],"chat")&&strcmp(argv[1],"dns"))) {
        fprintf(stderr,"Использование: sudo %s chat|dns interface [output.txt]\n",argv[0]);
        return 2;
    }
    unsigned index=if_nametoindex(argv[2]);
    if(!index) {
        perror("if_nametoindex");
        return 1;
    }
    int fd=socket(AF_PACKET,SOCK_RAW,htons(ETH_P_ALL));
    if(fd<0) {
        perror("socket (нужен root или CAP_NET_RAW)");
        return 1;
    }
    struct sockaddr_ll addr= {
        .sll_family=AF_PACKET,.sll_protocol=htons(ETH_P_ALL),.sll_ifindex=(int)index
    };
    if(bind(fd,(struct sockaddr*)&addr,sizeof addr)<0) {
        perror("bind");
        close(fd);
        return 1;
    }
    FILE *out=stdout;
    if(argc==4) {
        out=fopen(argv[3],"w");
        if(!out) {
            perror("fopen");
            close(fd);
            return 1;
        }
    }
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC,&start);
    fprintf(stderr,"Захват UDP на %s: фильтр %s; Ctrl+C для завершения\n",argv[2],argv[1]);
    unsigned long packets=0;
    while(!stop) {
        unsigned char frame[65536];
        ssize_t len=recv(fd,frame,sizeof frame,0);
        if(len<0) {
            if(errno==EINTR)continue;
            perror("recv");
            break;
        }
        if(len<(ssize_t)(sizeof(struct ethhdr)+sizeof(struct iphdr)))continue;
        struct ethhdr *eth=(void*)frame;
        size_t offset=sizeof *eth;
        uint16_t ether=ntohs(eth->h_proto);
        if(ether==ETH_P_8021Q||ether==ETH_P_8021AD) {
            if(len<(ssize_t)(offset+4))continue;
            uint16_t next;
            memcpy(&next,frame+offset+2,2);
            ether=ntohs(next);
            offset+=4;
        }
        if(ether!=ETH_P_IP||len<(ssize_t)(offset+20))continue;
        struct iphdr *ip=(void*)(frame+offset);
        size_t ihl=ip->ihl*4u;
        if(ip->version!=4||ihl<20||ip->protocol!=IPPROTO_UDP||len<(ssize_t)(offset+ihl+8))continue;
        if(ntohs(ip->frag_off)&0x1fff)continue;
        struct udphdr *udp=(void*)(frame+offset+ihl);
        unsigned src=ntohs(udp->source),dst=ntohs(udp->dest);
        if(!strcmp(argv[1],"chat")) {
            if(src!=39006&&dst!=39006)continue;
        }
        else if(src!=53&&dst!=53)continue;
        char smac[32],dmac[32],sip[INET_ADDRSTRLEN],dip[INET_ADDRSTRLEN];
        mac(smac,eth->h_source);
        mac(dmac,eth->h_dest);
        struct in_addr src_ip= {
            .s_addr=ip->saddr
        }
        ,dst_ip= {
            .s_addr=ip->daddr
        };
        inet_ntop(AF_INET,&src_ip,sip,sizeof sip);
        inet_ntop(AF_INET,&dst_ip,dip,sizeof dip);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC,&now);
        fprintf(out,"%.6f s | MAC %s -> %s | IP %s:%u -> %s:%u | UDP %u bytes\n",elapsed(start,now),smac,dmac,sip,src,dip,dst,ntohs(udp->len));
        fflush(out);
        packets++;
    }
    fprintf(stderr,"Захвачено: %lu UDP сегментов\n",packets);
    if(out!=stdout)fclose(out);
    close(fd);
    return 0;
}
