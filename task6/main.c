#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define PORT 39006
static volatile sig_atomic_t stop=0;
static void quit(int s) {
    (void)s;
    stop=1;
}

static void broadcast(int fd,struct sockaddr_in *dest,const char *user,const char *kind,const char *payload) {
    char buf[1400];
    snprintf(buf,sizeof buf,"M3CHAT|%ld|%s|%s|%s",(long)getpid(),user,kind,payload);
    if(sendto(fd,buf,strlen(buf),0,(struct sockaddr*)dest,sizeof *dest)<0)perror("sendto");
}

int main(int argc,char **argv) {
    if(argc<2||argc>4) {
        fprintf(stderr,"Использование: %s nickname [broadcast_ip] [port]\n",argv[0]);
        return 2;
    }
    const char *ip=argc>=3?argv[2]:"255.255.255.255";
    int port=argc>=4?atoi(argv[3]):PORT;
    if(port<1||port>65535||strlen(argv[1])>64) {
        fprintf(stderr,"Недопустимые параметры\n");
        return 2;
    }
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    if(fd<0) {
        perror("socket");
        return 1;
    }
    int yes=1;
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&yes,sizeof yes);
    struct sockaddr_in local= {
        .sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr.s_addr=htonl(INADDR_ANY)
    };
    if(bind(fd,(struct sockaddr*)&local,sizeof local)) {
        perror("bind");
        close(fd);
        return 1;
    }
    struct sockaddr_in dest= {
        .sin_family=AF_INET,.sin_port=htons((uint16_t)port)
    };
    if(inet_pton(AF_INET,ip,&dest.sin_addr)!=1) {
        fprintf(stderr,"Неверный IP\n");
        close(fd);
        return 2;
    }
    struct sigaction sa= {
        .sa_handler=quit
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    broadcast(fd,&dest,argv[1],"JOIN","");
    printf("Чат: %s:%d, /exit для выхода\n",ip,port);
    fflush(stdout);
    while(!stop) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd,&fds);
        FD_SET(STDIN_FILENO,&fds);
        struct timeval tv= {
            .tv_sec=0,.tv_usec=250000
        };
        int max=fd>STDIN_FILENO?fd:STDIN_FILENO;
        int r=select(max+1,&fds,NULL,NULL,&tv);
        if(r<0) {
            if(errno==EINTR)continue;
            perror("select");
            break;
        }
        if(FD_ISSET(fd,&fds)) {
            char buf[1500];
            ssize_t n=recvfrom(fd,buf,sizeof buf-1,0,NULL,NULL);
            if(n>0) {
                buf[n]=0;
                long id=0;
                char name[70]= {
                    0
                }
                ,kind[16]= {
                    0
                }
                ,msg[1200]= {
                    0
                };
                if(sscanf(buf,"M3CHAT|%ld|%69[^|]|%15[^|]|%1199[^\n]",&id,name,kind,msg)>=3&&id!=getpid()) {
                    if(!strcmp(kind,"JOIN"))printf("[+] %s подключился\n",name);
                    else if(!strcmp(kind,"LEAVE"))printf("[-] %s вышел\n",name);
                    else if(!strcmp(kind,"MSG"))printf("%s: %s\n",name,msg);
                    fflush(stdout);
                }
            }
        }
        if(FD_ISSET(STDIN_FILENO,&fds)) {
            char line[1100];
            if(!fgets(line,sizeof line,stdin)||!strcmp(line,"/exit\n"))break;
            line[strcspn(line,"\n")]=0;
            broadcast(fd,&dest,argv[1],"MSG",line);
        }
    }
    broadcast(fd,&dest,argv[1],"LEAVE","");
    close(fd);
    return 0;
}
