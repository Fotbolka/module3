
#include "raw.h"
#include <signal.h>
#include <sys/select.h>

static volatile sig_atomic_t stop=0;
static void on_sig(int n) {
    (void)n;
    stop=1;
}

int main(int argc,char **argv) {
    if(argc<3||argc>4) {
        fprintf(stderr,"Использование: sudo %s source_ip server_ip [client_port]\n",argv[0]);
        return 2;
    }
    struct in_addr src,dst;
    if(inet_pton(AF_INET,argv[1],&src)!=1||inet_pton(AF_INET,argv[2],&dst)!=1)return 2;
    int port=argc==4?atoi(argv[3]):(40000+getpid()%10000);
    if(port<1||port>65535)return 2;
    int fd=make_raw();
    if(fd<0)return 1;
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    printf("RAW echo client (UDP %d), /exit — выход\n",port);
    fflush(stdout);
    while(!stop) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd,&fds);
        FD_SET(0,&fds);
        struct timeval tv= {
            0,250000
        };
        int n=select(fd+1,&fds,NULL,NULL,&tv);
        if(n<0) {
            if(errno==EINTR)continue;
            break;
        }
        if(FD_ISSET(fd,&fds)) {
            unsigned char pkt[65536];
            ssize_t r=recv(fd,pkt,sizeof pkt,0);
            struct in_addr a,b;
            uint16_t sp,dp;
            char msg[1200];
            if(parse_packet(pkt,r,&a,&b,&sp,&dp,msg,sizeof msg)&&sp==SERVER_PORT&&dp==port&&a.s_addr==dst.s_addr) {
                printf("Ответ: %s\n",msg);
                fflush(stdout);
            }
        }
        if(FD_ISSET(0,&fds)) {
            char line[1001];
            if(!fgets(line,sizeof line,stdin)||!strcmp(line,"/exit\n"))break;
            line[strcspn(line,"\n")]=0;
            if(raw_send(fd,src,dst,(uint16_t)port,SERVER_PORT,line)<0)perror("send");
        }
    }
    raw_send(fd,src,dst,(uint16_t)port,SERVER_PORT,"/close");
    close(fd);
    return 0;
}
