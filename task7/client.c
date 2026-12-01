#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t stop=0;
static void on_sig(int x) {
    (void)x;
    stop=1;
}

static int sendall(int fd,const void *data,size_t len) {
    const char *p=data;
    while(len) {
        ssize_t n=send(fd,p,len,MSG_NOSIGNAL);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return -1;
        p+=n;
        len-=n;
    }
    return 0;
}

static int sendframe(int fd,char kind,const void *buf,size_t size) {
    if(size+1>MAX_FRAME)return -1;
    uint32_t h=htonl((uint32_t)(size+1));
    return sendall(fd,&h,4)||sendall(fd,&kind,1)||(size&&sendall(fd,buf,size));
}

static void name_safe(char *dst,size_t cap,const char *src,size_t n) {
    size_t i=0;
    for(size_t j=0;j<n&&i+1<cap;j++) {
        unsigned char c=(unsigned char)src[j];
        dst[i++]=(c=='/'||c=='\\'||c<32)?'_':(char)c;
    }
    dst[i]=0;
    if(!i)strcpy(dst,"unnamed");
}

static void receive_frame(const unsigned char *frame,size_t size,int *out) {
    char type=(char)frame[0];
    const unsigned char *p=frame+1;
    size_t n=size-1;
    if(type=='T') {
        printf("Сообщение: %.*s\n",(int)n,p);
        fflush(stdout);
    }
    else if(type=='F') {
        char name[256],path[320];
        name_safe(name,sizeof name,(const char*)p,n);
        snprintf(path,sizeof path,"received_%s",name);
        if(*out>=0)close(*out);
        *out=open(path,O_CREAT|O_TRUNC|O_WRONLY,0600);
        printf("Приём файла: %s\n",path);
        fflush(stdout);
    }
    else if(type=='D') {
        if(*out>=0) {
            size_t done=0;
            while(done<n) {
                ssize_t k=write(*out,p+done,n-done);
                if(k<0&&errno==EINTR)continue;
                if(k<=0) {
                    perror("write");
                    close(*out);
                    *out=-1;
                    break;
                }
                done+=(size_t)k;
            }
        }
    }
    else if(type=='E') {
        if(*out>=0) {
            close(*out);
            *out=-1;
        }
        puts("Файл принят");
        fflush(stdout);
    }
}

static int file_send(int fd,const char *path) {
    int f=open(path,O_RDONLY);
    if(f<0) {
        perror(path);
        return -1;
    }
    struct stat st;
    if(fstat(f,&st)||!S_ISREG(st.st_mode)) {
        fprintf(stderr,"Нужен обычный файл\n");
        close(f);
        return -1;
    }
    const char *base=strrchr(path,'/');
    base=base?base+1:path;
    if(sendframe(fd,'F',base,strlen(base))) {
        close(f);
        return -1;
    }
    char buf[2048];
    ssize_t n;
    while((n=read(f,buf,sizeof buf))>0)if(sendframe(fd,'D',buf,(size_t)n)) {
        close(f);
        return -1;
    }
    close(f);
    return n<0?-1:sendframe(fd,'E',NULL,0);
}

int main(int argc,char **argv) {
    if(argc!=3) {
        fprintf(stderr,"Использование: %s server_ip port\n",argv[0]);
        return 2;
    }
    struct addrinfo hints= {
        .ai_family=AF_UNSPEC,.ai_socktype=SOCK_STREAM
    }
    ,*res=NULL;
    int code=getaddrinfo(argv[1],argv[2],&hints,&res);
    if(code) {
        fprintf(stderr,"getaddrinfo: %s\n",gai_strerror(code));
        return 1;
    }
    int fd=-1;
    for(struct addrinfo *a=res;a;a=a->ai_next) {
        fd=socket(a->ai_family,a->ai_socktype,a->ai_protocol);
        if(fd>=0&&connect(fd,a->ai_addr,a->ai_addrlen)==0)break;
        if(fd>=0)close(fd);
        fd=-1;
    }
    freeaddrinfo(res);
    if(fd<0) {
        perror("connect");
        return 1;
    }
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    puts("Сообщения вводите с клавиатуры; /file путь — отправить файл; /exit — выход");
    fflush(stdout);
    unsigned char in[INBUF];
    size_t used=0;
    int out=-1;
    while(!stop) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd,&fds);
        FD_SET(STDIN_FILENO,&fds);
        struct timeval tv= {
            0,250000
        };
        int r=select(fd+1,&fds,NULL,NULL,&tv);
        if(r<0) {
            if(errno==EINTR)continue;
            perror("select");
            break;
        }
        if(FD_ISSET(fd,&fds)) {
            ssize_t n=recv(fd,in+used,sizeof in-used,0);
            if(n<=0) {
                puts("Сервер отключился");
                break;
            }
            used+=(size_t)n;
            size_t pos=0;
            while(used-pos>=4) {
                uint32_t h;
                memcpy(&h,in+pos,4);
                size_t size=ntohl(h);
                if(size<1||size>MAX_FRAME) {
                    stop=1;
                    break;
                }
                if(used-pos<4+size)break;
                receive_frame(in+pos+4,size,&out);
                pos+=4+size;
            }
            if(pos) {
                memmove(in,in+pos,used-pos);
                used-=pos;
            }
            if(used==sizeof in) {
                fprintf(stderr,"Переполнение буфера\n");
                break;
            }
        }
        if(FD_ISSET(STDIN_FILENO,&fds)) {
            char line[2048];
            if(!fgets(line,sizeof line,stdin)||!strcmp(line,"/exit\n"))break;
            line[strcspn(line,"\n")]=0;
            int ok;
            if(!strncmp(line,"/file ",6))ok=file_send(fd,line+6);
            else ok=sendframe(fd,'T',line,strlen(line));
            if(ok) {
                perror("send");
                break;
            }
        }
    }
    if(out>=0)close(out);
    close(fd);
    return 0;
}
