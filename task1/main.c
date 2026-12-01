#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define BLOCK 4096
static int wr(int fd,const void *p,size_t n) {
    const char *s=p;
    while(n) {
        ssize_t k=write(fd,s,n);
        if(k<0&&errno==EINTR)continue;
        if(k<=0)return -1;
        s+=k;
        n-=k;
    }
    return 0;
}

static int rd(int fd,void *p,size_t n) {
    char *s=p;
    while(n) {
        ssize_t k=read(fd,s,n);
        if(k<0&&errno==EINTR)continue;
        if(k<=0)return -1;
        s+=k;
        n-=k;
    }
    return 0;
}

static int receiver(int data,int ack) {
    for(;;) {
        char ready='R';
        if(wr(ack,&ready,1))return 1;
        uint32_t name_len;
        uint64_t size;
        if(rd(data,&name_len,4))return 1;
        if(!name_len)return 0;
        if(name_len==UINT32_MAX)continue;
        if(name_len>4096||rd(data,&size,8))return 1;
        char name[4102];
        if(rd(data,name,name_len))return 1;
        name[name_len]=0;
        if(name_len>4090) {
            return 1;
        }
        strcat(name,".copy");
        int out=open(name,O_WRONLY|O_CREAT|O_TRUNC,0666);
        if(out<0)perror(name);
        char buf[BLOCK];
        int failed=(out<0);
        while(size) {
            size_t count=size<BLOCK?(size_t)size:BLOCK;
            if(rd(data,buf,count)) {
                if(out>=0)close(out);
                return 1;
            }
            if(out>=0&&wr(out,buf,count))failed=1;
            size-=count;
        }
        if(out>=0&&close(out))failed=1;
        char result=failed?'E':'K';
        if(wr(ack,&result,1))return 1;
        fprintf(stderr,"%s: %s\n",name,failed?"ошибка копирования":"готово");
    }
}

int main(int argc,char **argv) {
    const char *fifo=NULL;
    int start=1;
    if(argc>1&&!strcmp(argv[1],"-p")) {
        if(argc<4) {
            fprintf(stderr,"Использование: %s [-p имя_канала] файл...\n",argv[0]);
            return 2;
        }
        fifo=argv[2];
        start=3;
    }
    if(start>=argc) {
        fprintf(stderr,"Использование: %s [-p имя_канала] файл...\n",argv[0]);
        return 2;
    }
    int to_child[2],to_parent[2];
    char fwd[4096],back[4096];
    if(fifo) {
        if(snprintf(fwd,sizeof fwd,"%s.data",fifo)>=(int)sizeof fwd||snprintf(back,sizeof back,"%s.ack",fifo)>=(int)sizeof back) {
            fprintf(stderr,"Слишком длинное имя FIFO\n");
            return 2;
        }
        if(mkfifo(fwd,0600)||mkfifo(back,0600)) {
            perror("mkfifo");
            unlink(fwd);
            unlink(back);
            return 1;
        }
    }
    else if(pipe(to_child)||pipe(to_parent)) {
        perror("pipe");
        return 1;
    }
    pid_t pid=fork();
    if(pid<0) {
        perror("fork");
        if(fifo) {
            unlink(fwd);
            unlink(back);
        }
        return 1;
    }
    int tx,rx;
    if(fifo) {
        if(pid==0) {
            rx=open(fwd,O_RDONLY);
            tx=open(back,O_WRONLY);
        }
        else {
            tx=open(fwd,O_WRONLY);
            rx=open(back,O_RDONLY);
        }
        if(tx<0||rx<0) {
            perror("FIFO open");
            return 1;
        }
    }
    else if(pid==0) {
        close(to_child[1]);
        close(to_parent[0]);
        rx=to_child[0];
        tx=to_parent[1];
    }
    else {
        close(to_child[0]);
        close(to_parent[1]);
        tx=to_child[1];
        rx=to_parent[0];
    }
    if(pid==0) {
        int code=receiver(rx,tx);
        close(rx);
        close(tx);
        _exit(code);
    }
    int errors=0;
    for(int i=start;i<argc;i++) {
        char signal;
        if(rd(rx,&signal,1)) {
            errors++;
            break;
        }
        int in=open(argv[i],O_RDONLY);
        if(in<0) {
            perror(argv[i]);
            errors++;
            uint32_t skip=UINT32_MAX;
            if(wr(tx,&skip,4))break;
            continue;
        }
        struct stat st;
        if(fstat(in,&st)||!S_ISREG(st.st_mode)||st.st_size<0) {
            fprintf(stderr,"%s: требуется обычный файл\n",argv[i]);
            close(in);
            errors++;
            break;
        }
        size_t len=strlen(argv[i]);
        if(len>4090) {
            fprintf(stderr,"Слишком длинное имя: %s\n",argv[i]);
            close(in);
            errors++;
            break;
        }
        uint32_t n=(uint32_t)len;
        uint64_t count=(uint64_t)st.st_size;
        int ok=!wr(tx,&n,4)&&!wr(tx,&count,8)&&!wr(tx,argv[i],len);
        char buf[BLOCK];
        while(ok&&count) {
            size_t need=count<BLOCK?(size_t)count:BLOCK;
            ssize_t k=read(in,buf,need);
            if(k<0&&errno==EINTR)continue;
            if(k<=0) {
                ok=0;
                break;
            }
            if(wr(tx,buf,(size_t)k)) {
                ok=0;
                break;
            }
            count-=(size_t)k;
        }
        close(in);
        if(!ok) {
            fprintf(stderr,"Ошибка передачи файла: %s\n",argv[i]);
            errors++;
            break;
        }
        if(rd(rx,&signal,1)||signal!='K')errors++;
    }
    char signal;
    if(rd(rx,&signal,1)==0) {
        uint32_t end=0;
        wr(tx,&end,4);
    }
    close(tx);
    close(rx);
    int status=0;
    waitpid(pid,&status,0);
    if(fifo) {
        unlink(fwd);
        unlink(back);
    }
    return errors||( !WIFEXITED(status)||WEXITSTATUS(status))?1:0;
}
