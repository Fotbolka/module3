#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CLIENTS 128
struct packet {
    struct packet *next;
    size_t size,offset;
    unsigned char bytes[];
};
struct client {
    int fd;
    unsigned char in[INBUF];
    size_t used;
    struct packet *head,*tail;
};
static struct client clients[CLIENTS];
static volatile sig_atomic_t quit=0;
static void sig(int x) {
    (void)x;
    quit=1;
}

static void nonblock(int fd) {
    int flags=fcntl(fd,F_GETFL,0);
    if(flags>=0)fcntl(fd,F_SETFL,flags|O_NONBLOCK);
}

static void close_client(int idx) {
    struct client *c=&clients[idx];
    if(c->fd<0)return;
    printf("Клиент %d отключился\n",idx);
    close(c->fd);
    c->fd=-1;
    struct packet *p=c->head;
    while(p) {
        struct packet *next=p->next;
        free(p);
        p=next;
    }
    c->head=c->tail=NULL;
    c->used=0;
}

static void fanout(int sender,const unsigned char *data,size_t n) {
    for(int i=0;i<CLIENTS;i++) {
        struct client *c=&clients[i];
        if(i==sender||c->fd<0)continue;
        struct packet *p=malloc(sizeof *p+n);
        if(!p) {
            perror("malloc");
            continue;
        }
        p->next=NULL;
        p->offset=0;
        p->size=n;
        memcpy(p->bytes,data,n);
        if(c->tail)c->tail->next=p;
        else c->head=p;
        c->tail=p;
    }
}

static int read_client(int i) {
    struct client *c=&clients[i];
    for(;;) {
        if(c->used==INBUF)return -1;
        ssize_t r=recv(c->fd,c->in+c->used,INBUF-c->used,0);
        if(r==0)return -1;
        if(r<0) {
            if(errno==EINTR)continue;
            if(errno==EAGAIN||errno==EWOULDBLOCK)break;
            return -1;
        }
        c->used+=(size_t)r;
        size_t pos=0;
        while(c->used-pos>=4) {
            uint32_t h;
            memcpy(&h,c->in+pos,4);
            size_t len=ntohl(h);
            if(len<1||len>MAX_FRAME)return -1;
            if(c->used-pos<4+len)break;
            fanout(i,c->in+pos,4+len);
            pos+=4+len;
        }
        if(pos) {
            memmove(c->in,c->in+pos,c->used-pos);
            c->used-=pos;
        }
    }
    return 0;
}

static int flush_client(int i) {
    struct client *c=&clients[i];
    while(c->head) {
        struct packet *p=c->head;
        ssize_t n=send(c->fd,p->bytes+p->offset,p->size-p->offset,MSG_NOSIGNAL);
        if(n<0) {
            if(errno==EINTR)continue;
            if(errno==EAGAIN||errno==EWOULDBLOCK)return 0;
            return -1;
        }
        if(n==0)return -1;
        p->offset+=(size_t)n;
        if(p->offset==p->size) {
            c->head=p->next;
            if(!c->head)c->tail=NULL;
            free(p);
        }
    }
    return 0;
}

int main(int argc,char **argv) {
    int port=argc>1?atoi(argv[1]):39007;
    if(port<1||port>65535) {
        fprintf(stderr,"Недопустимый порт\n");
        return 2;
    }
    for(int i=0;i<CLIENTS;i++)clients[i].fd=-1;
    int server=socket(AF_INET,SOCK_STREAM,0);
    if(server<0) {
        perror("socket");
        return 1;
    }
    int yes=1;
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    struct sockaddr_in a= {
        .sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr.s_addr=htonl(INADDR_ANY)
    };
    if(bind(server,(void*)&a,sizeof a)||listen(server,32)) {
        perror("bind/listen");
        close(server);
        return 1;
    }
    nonblock(server);
    struct sigaction sa= {
        .sa_handler=sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    printf("TCP сервер на порту %d\n",port);
    fflush(stdout);
    while(!quit) {
        struct pollfd p[CLIENTS+1];
        p[0]=(struct pollfd) {
            .fd=server,.events=POLLIN
        };
        for(int i=0;i<CLIENTS;i++)p[i+1]=(struct pollfd) {
            .fd=clients[i].fd,.events=POLLIN|(clients[i].head?POLLOUT:0)
        };
        int n=poll(p,CLIENTS+1,300);
        if(n<0) {
            if(errno==EINTR)continue;
            perror("poll");
            break;
        }
        if(p[0].revents&POLLIN) {
            for(;;) {
                int fd=accept(server,NULL,NULL);
                if(fd<0) {
                    if(errno==EAGAIN||errno==EWOULDBLOCK)break;
                    if(errno==EINTR)continue;
                    perror("accept");
                    break;
                }
                int slot=-1;
                for(int i=0;i<CLIENTS;i++)if(clients[i].fd<0) {
                    slot=i;
                    break;
                }
                if(slot<0) {
                    close(fd);
                    continue;
                }
                nonblock(fd);
                clients[slot].fd=fd;
                clients[slot].used=0;
                printf("Клиент %d подключился\n",slot);
            }
        }
        for(int i=0;i<CLIENTS;i++) {
            if(clients[i].fd<0)continue;
            short e=p[i+1].revents;
            if(e&(POLLERR|POLLHUP|POLLNVAL)) {
                close_client(i);
                continue;
            }
            if((e&POLLIN)&&read_client(i)<0) {
                close_client(i);
                continue;
            }
            if((e&POLLOUT)&&flush_client(i)<0)close_client(i);
        }
    }
    for(int i=0;i<CLIENTS;i++)close_client(i);
    close(server);
    return 0;
}
