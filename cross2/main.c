#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <sys/epoll.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_DRIVERS 256
struct command {
    char code;
    int seconds;
};
struct reply {
    char status;
    int seconds;
};
struct driver {
    pid_t pid;
    int to,from;
};
static struct driver drivers[MAX_DRIVERS];
static int count=0;
static volatile sig_atomic_t stop=0;
static void on_sig(int s) {
    (void)s;
    stop=1;
}

static int write_all(int fd,const void *data,size_t size) {
    const char *p=data;
    while(size) {
        ssize_t n=write(fd,p,size);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return -1;
        p+=n;
        size-=n;
    }
    return 0;
}

static int read_all(int fd,void *data,size_t size) {
    char *p=data;
    while(size) {
        ssize_t n=read(fd,p,size);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return -1;
        p+=n;
        size-=n;
    }
    return 0;
}

static void child_loop(int input,int output) {
    int timer=timerfd_create(CLOCK_MONOTONIC,TFD_CLOEXEC);
    int ep=epoll_create1(EPOLL_CLOEXEC);
    if(timer<0||ep<0)_exit(1);
    struct epoll_event event= {
        .events=EPOLLIN|EPOLLHUP|EPOLLERR,.data.u32=1
    };
    if(epoll_ctl(ep,EPOLL_CTL_ADD,input,&event)<0)_exit(1);
    event.data.u32=2;
    if(epoll_ctl(ep,EPOLL_CTL_ADD,timer,&event)<0)_exit(1);
    int busy=0;
    for(;;) {
        struct epoll_event events[2];
        int n=epoll_wait(ep,events,2,-1);
        if(n<0) {
            if(errno==EINTR)continue;
            break;
        }
        int timer_ready=0,input_ready=0;
        for(int i=0;i<n;i++) {
            if(events[i].data.u32==2)timer_ready=1;
            if(events[i].data.u32==1)input_ready=1;
        }
        if(timer_ready) {
            uint64_t ticks;
            if(read(timer,&ticks,sizeof ticks)>0)busy=0;
        }
        if(input_ready) {
            struct command c;
            if(read_all(input,&c,sizeof c))break;
            struct reply r= {
                0
            };
            if(c.code=='T'&&c.seconds>0&&!busy) {
                struct itimerspec spec= {
                    .it_value= {
                        .tv_sec=c.seconds
                    }
                };
                if(timerfd_settime(timer,0,&spec,NULL)==0)busy=1;
                else r.status='E';
            }
            if(busy) {
                struct itimerspec current;
                if(timerfd_gettime(timer,&current)==0) {
                    r.status='B';
                    r.seconds=(int)current.it_value.tv_sec+(current.it_value.tv_nsec>0);
                }
            }
            else if(r.status!='E')r.status='A';
            if(write_all(output,&r,sizeof r))break;
        }
    }
    close(ep);
    close(timer);
    close(input);
    close(output);
    _exit(0);
}

static int driver_request(struct driver *d,char code,int sec,struct reply *r) {
    struct command c= {
        .code=code,.seconds=sec
    };
    return write_all(d->to,&c,sizeof c)||read_all(d->from,r,sizeof *r)?-1:0;
}

static struct driver *by_pid(long pid) {
    for(int i=0;i<count;i++)if(drivers[i].pid==pid)return &drivers[i];
    return NULL;
}

static void show(struct reply r) {
    if(r.status=='B')printf("Busy %d\n",r.seconds);
    else if(r.status=='A')puts("Available");
    else puts("Error");
}

static void create_driver(void) {
    if(count==MAX_DRIVERS) {
        puts("Достигнут лимит драйверов");
        return;
    }
    int a[2],b[2];
    if(pipe(a)||pipe(b)) {
        perror("pipe");
        return;
    }
    pid_t pid=fork();
    if(pid<0) {
        perror("fork");
        close(a[0]);
        close(a[1]);
        close(b[0]);
        close(b[1]);
        return;
    }
    if(pid==0) {
        for(int i=0;i<count;i++) {
            close(drivers[i].to);
            close(drivers[i].from);
        }
        close(a[1]);
        close(b[0]);
        child_loop(a[0],b[1]);
    }
    close(a[0]);
    close(b[1]);
    drivers[count++]=(struct driver) {
        .pid=pid,.to=a[1],.from=b[0]
    };
    printf("Создан driver PID=%ld\n",(long)pid);
}

int main(void) {
    signal(SIGPIPE,SIG_IGN);
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    puts("Taxi CLI: create_driver | send_task <pid> <seconds> | get_status <pid> | get_drivers | exit");
    char line[256];
    while(!stop) {
        printf("taxi> ");
        fflush(stdout);
        if(!fgets(line,sizeof line,stdin))break;
        long pid;
        int seconds;
        char extra;
        if(!strcmp(line,"create_driver\n"))create_driver();
        else if(sscanf(line,"send_task %ld %d %c",&pid,&seconds,&extra)==2) {
            struct driver *d=by_pid(pid);
            if(!d)puts("Driver не найден");
            else if(seconds<=0)puts("Время должно быть > 0");
            else {
                struct reply r;
                if(driver_request(d,'T',seconds,&r))puts("Ошибка связи");
                else show(r);
            }
        }
        else if(sscanf(line,"get_status %ld %c",&pid,&extra)==1) {
            struct driver *d=by_pid(pid);
            if(!d)puts("Driver не найден");
            else {
                struct reply r;
                if(driver_request(d,'S',0,&r))puts("Ошибка связи");
                else show(r);
            }
        }
        else if(!strcmp(line,"get_drivers\n")) {
            if(!count)puts("Пока нет водителей");
            for(int i=0;i<count;i++) {
                struct reply r;
                printf("%ld: ",(long)drivers[i].pid);
                if(driver_request(&drivers[i],'S',0,&r))puts("Ошибка связи");
                else show(r);
            }
        }
        else if(!strcmp(line,"exit\n")||!strcmp(line,"quit\n"))break;
        else puts("Неверная команда");
    }
    for(int i=0;i<count;i++) {
        close(drivers[i].to);
        close(drivers[i].from);
    }
    for(int i=0;i<count;i++)waitpid(drivers[i].pid,NULL,0);
    return 0;
}
