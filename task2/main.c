#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define KEY ((key_t)0x4d334250)
#define MAX_TEXT 1024
struct msg {
    long type;
    char text[MAX_TEXT];
};
struct entry {
    pid_t pid;
    char topic[128];
};
static volatile sig_atomic_t stop=0;
static void on_sig(int s) {
    (void)s;
    stop=1;
}

static int sendmsg(int q,long type,const char *str,int flags) {
    struct msg m= {
        .type=type
    };
    snprintf(m.text,sizeof m.text,"%s",str);
    return msgsnd(q,&m,strlen(m.text)+1,flags);
}

static void pause_ms(int n) {
    struct timespec t= {
        .tv_sec=n/1000,.tv_nsec=(n%1000)*1000000L
    };
    nanosleep(&t,NULL);
}

static int broker(void) {
    int q=msgget(KEY,IPC_CREAT|IPC_EXCL|0600);
    if(q<0) {
        perror(errno==EEXIST?"Брокер уже работает":"msgget");
        return 1;
    }
    struct entry *subs=NULL;
    size_t ns=0,capacity=0;
    pid_t *pubs=NULL;
    size_t np=0,cp=0;
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    puts("Брокер запущен (Ctrl+C для остановки)");
    fflush(stdout);
    while(!stop) {
        struct msg m;
        ssize_t n=msgrcv(q,&m,sizeof m.text,1,IPC_NOWAIT|MSG_NOERROR);
        if(n<0) {
            if(errno==ENOMSG||errno==EINTR) {
                pause_ms(80);
                continue;
            }
            perror("msgrcv");
            break;
        }
        m.text[MAX_TEXT-1]=0;
        char *first=strchr(m.text,',');
        if(!first)continue;
        *first++=0;
        char *second=strchr(first,',');
        if(!second)continue;
        *second++=0;
        char *end=NULL;
        long id=strtol(first,&end,10);
        if(*end||id<=1)continue;
        pid_t pid=(pid_t)id;
        if(!strcmp(m.text,"subscribe")) {
            if(strlen(second)>=128)continue;
            int found=0;
            for(size_t i=0;i<ns;i++)if(subs[i].pid==pid&&!strcmp(subs[i].topic,second))found=1;
            if(!found) {
                if(ns==capacity) {
                    capacity=capacity?capacity*2:16;
                    void *p=realloc(subs,capacity*sizeof *subs);
                    if(!p)break;
                    subs=p;
                }
                subs[ns].pid=pid;
                strcpy(subs[ns++].topic,second);
            }
            printf("Подписка %ld на %s\n",id,second);
        }
        else if(!strcmp(m.text,"unsubscribe")) {
            for(size_t i=0;i<ns;)if(subs[i].pid==pid&&!strcmp(subs[i].topic,second))subs[i]=subs[--ns];
            else i++;
        }
        else if(!strcmp(m.text,"publisher")) {
            int found=0;
            for(size_t i=0;i<np;i++)if(pubs[i]==pid)found=1;
            if(!found) {
                if(np==cp) {
                    cp=cp?cp*2:16;
                    void *p=realloc(pubs,cp*sizeof *pubs);
                    if(!p)break;
                    pubs=p;
                }
                pubs[np++]=pid;
            }
        }
        else if(!strcmp(m.text,"send")) {
            char *payload=strchr(second,',');
            if(!payload)continue;
            *payload++=0;
            char out[MAX_TEXT];
            snprintf(out,sizeof out,"from %ld [%.*s]: %.*s",id,100,second,850,payload);
            for(size_t i=0;i<ns;i++)if(!strcmp(subs[i].topic,second))if(sendmsg(q,subs[i].pid,out,IPC_NOWAIT)<0&&errno!=EAGAIN)perror("Отправка подписчику");
        }
    }
    for(size_t i=0;i<np;i++)kill(pubs[i],SIGINT);
    for(size_t i=0;i<ns;i++)kill(subs[i].pid,SIGINT);
    for(int i=0;i<25;i++) {
        struct msqid_ds info;
        if(msgctl(q,IPC_STAT,&info)<0||!info.msg_qnum)break;
        pause_ms(100);
    }
    msgctl(q,IPC_RMID,NULL);
    free(subs);
    free(pubs);
    puts("Брокер остановлен");
    return 0;
}

static int subscriber(int argc,char **argv) {
    if(argc<3) {
        fprintf(stderr,"Использование: %s -s topic [topic...]\n",argv[0]);
        return 2;
    }
    int q=msgget(KEY,0600);
    if(q<0) {
        perror("Нет брокера");
        return 1;
    }
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    char buf[MAX_TEXT];
    for(int i=2;i<argc;i++) {
        snprintf(buf,sizeof buf,"subscribe,%ld,%s",(long)getpid(),argv[i]);
        if(sendmsg(q,1,buf,0)<0) {
            perror("subscribe");
            return 1;
        }
    }
    printf("Подписчик pid=%ld\n",(long)getpid());
    fflush(stdout);
    while(!stop) {
        struct msg m;
        ssize_t n=msgrcv(q,&m,sizeof m.text,getpid(),IPC_NOWAIT|MSG_NOERROR);
        if(n>=0) {
            m.text[MAX_TEXT-1]=0;
            puts(m.text);
            fflush(stdout);
        }
        else if(errno==ENOMSG||errno==EINTR)pause_ms(100);
        else if(errno==EIDRM||errno==EINVAL)break;
        else {
            perror("msgrcv");
            break;
        }
    }
    for(int i=2;i<argc;i++) {
        snprintf(buf,sizeof buf,"unsubscribe,%ld,%s",(long)getpid(),argv[i]);
        sendmsg(q,1,buf,IPC_NOWAIT);
    }
    return 0;
}

static int publisher(int argc,char **argv) {
    if(argc!=3) {
        fprintf(stderr,"Использование: %s -p topic\n",argv[0]);
        return 2;
    }
    if(strlen(argv[2])>=128) {
        fprintf(stderr,"Тема слишком длинная\n");
        return 2;
    }
    int q=msgget(KEY,0600);
    if(q<0) {
        perror("Нет брокера");
        return 1;
    }
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    char buf[MAX_TEXT];
    snprintf(buf,sizeof buf,"publisher,%ld,-",(long)getpid());
    if(sendmsg(q,1,buf,0)<0)return 1;
    printf("Введите сообщения по теме %s (Ctrl+D или Ctrl+C — выход)\n",argv[2]);
    fflush(stdout);
    char line[800];
    while(!stop&&fgets(line,sizeof line,stdin)) {
        line[strcspn(line,"\n")]=0;
        snprintf(buf,sizeof buf,"send,%ld,%s,%s",(long)getpid(),argv[2],line);
        if(sendmsg(q,1,buf,IPC_NOWAIT)<0) {
            perror("msgsnd");
            break;
        }
    }
    return 0;
}

int main(int argc,char **argv) {
    if(argc<2) {
        fprintf(stderr,"Использование: %s -b | -p topic | -s topic...\n",argv[0]);
        return 2;
    }
    if(!strcmp(argv[1],"-b"))return broker();
    if(!strcmp(argv[1],"-p"))return publisher(argc,argv);
    if(!strcmp(argv[1],"-s"))return subscriber(argc,argv);
    fprintf(stderr,"Неизвестный режим\n");
    return 2;
}
