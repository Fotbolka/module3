#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <signal.h>
#include <sys/select.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define MSG_SIZE 1024
#define END_PRIORITY 0
static volatile sig_atomic_t stop=0;
static void on_sig(int s) {
    (void)s;
    stop=1;
}

static void delay(void) {
    struct timespec t= {
        0,100000000
    };
    nanosleep(&t,NULL);
}

int main(int argc,char **argv) {
    if(argc!=2||argv[1][0]!='/'||strchr(argv[1]+1,'/')) {
        fprintf(stderr,"Использование: %s /имя_чата\n",argv[0]);
        return 2;
    }
    char n1[256],n2[256];
    if(snprintf(n1,sizeof n1,"%s_1",argv[1])>=(int)sizeof n1||snprintf(n2,sizeof n2,"%s_2",argv[1])>=(int)sizeof n2)return 2;
    struct mq_attr attr= {
        .mq_maxmsg=10,.mq_msgsize=MSG_SIZE
    };
    int owner=0;
    mqd_t first=mq_open(n1,O_CREAT|O_EXCL|O_RDWR|O_NONBLOCK,0600,&attr);
    if(first!=(mqd_t)-1)owner=1;
    else if(errno==EEXIST)first=mq_open(n1,O_RDWR|O_NONBLOCK);
    if(first==(mqd_t)-1) {
        perror("mq_open first");
        return 1;
    }
    mqd_t second=mq_open(n2,O_CREAT|O_RDWR|O_NONBLOCK,0600,&attr);
    if(second==(mqd_t)-1) {
        perror("mq_open second");
        mq_close(first);
        if(owner)mq_unlink(n1);
        return 1;
    }
    mqd_t rx=owner?first:second,tx=owner?second:first;
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    printf("%s. Вводите сообщения; /exit для выхода.\n",owner?"Первый участник":"Второй участник");
    fflush(stdout);
    int remote_end=0;
    while(!stop&&!remote_end) {
        char msg[MSG_SIZE+1];
        unsigned prio=0;
        ssize_t len=mq_receive(rx,msg,MSG_SIZE,&prio);
        if(len>=0) {
            msg[len]=0;
            if(prio==END_PRIORITY) {
                puts("Собеседник завершил чат");
                remote_end=1;
                break;
            }
            printf("Собеседник: %s\n",msg);
            fflush(stdout);
        }
        else if(errno!=EAGAIN&&errno!=EINTR) {
            perror("mq_receive");
            break;
        }
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO,&fds);
        struct timeval tv= {
            0,100000
        };
        int r=select(STDIN_FILENO+1,&fds,NULL,NULL,&tv);
        if(r>0&&FD_ISSET(STDIN_FILENO,&fds)) {
            if(!fgets(msg,MSG_SIZE,stdin)||!strcmp(msg,"/exit\n"))break;
            msg[strcspn(msg,"\n")]=0;
            if(mq_send(tx,msg,strlen(msg)+1,1)<0&&errno!=EAGAIN) {
                perror("mq_send");
                break;
            }
        }
        else if(r<0&&errno!=EINTR)break;
    }
    if(!remote_end) {
        for(int i=0;i<10;i++) {
            if(mq_send(tx,"bye",4,END_PRIORITY)==0)break;
            if(errno!=EAGAIN)break;
            delay();
        }
    }
    mq_close(first);
    mq_close(second);
    if(owner) {
        mq_unlink(n1);
        mq_unlink(n2);
    }
    return 0;
}
