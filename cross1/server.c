#include "raw.h"
#include <signal.h>

struct client {
    uint32_t addr;
    uint16_t port;
    unsigned count;
    struct client *next;
};
static volatile sig_atomic_t stop=0;
static void on_sig(int n) {
    (void)n;
    stop=1;
}

int main(void) {
    int fd=make_raw();
    if(fd<0)return 1;
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    puts("RAW echo server (UDP port 39010)");
    fflush(stdout);
    struct client *clients=NULL;
    while(!stop) {
        unsigned char pkt[65536];
        ssize_t n=recv(fd,pkt,sizeof pkt,0);
        if(n<0) {
            if(errno==EINTR)continue;
            perror("recv");
            break;
        }
        struct in_addr src,dst;
        uint16_t sp,dp;
        char text[1100];
        if(!parse_packet(pkt,n,&src,&dst,&sp,&dp,text,sizeof text)||dp!=SERVER_PORT)continue;
        struct client **slot=&clients;
        while(*slot&&((*slot)->addr!=src.s_addr||(*slot)->port!=sp))slot=&(*slot)->next;
        if(!strcmp(text,"/close")) {
            if(*slot) {
                struct client *gone=*slot;
                *slot=gone->next;
                free(gone);
            }
            puts("Счётчик клиента сброшен");
            continue;
        }
        if(!*slot) {
            *slot=calloc(1,sizeof **slot);
            if(!*slot)break;
            (*slot)->addr=src.s_addr;
            (*slot)->port=sp;
        }
        unsigned seq=++(*slot)->count;
        char reply[1200];
        snprintf(reply,sizeof reply,"%.*s %u",1000,text,seq);
        if(raw_send(fd,dst,src,SERVER_PORT,sp,reply)<0)perror("sendto");
        printf("%s:%u -> %s\n",inet_ntoa(src),sp,reply);
        fflush(stdout);
    }
    while(clients) {
        struct client *n=clients->next;
        free(clients);
        clients=n;
    }
    close(fd);
    return 0;
}
