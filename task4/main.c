#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define MEM_SIZE 65536
#define SHM_KEY ((key_t)0x33445566)
#define SEM_KEY ((key_t)0x33445567)
#define SHM_NAME "/module3_numbers_shared"
#define SEM_NAME "/module3_numbers_sem"
struct header {
    uint32_t used,first,last,total,done,finished;
};
struct block {
    uint32_t count,next;
    int32_t values[];
};
static volatile sig_atomic_t stopping=0;
static void on_sig(int s) {
    (void)s;
    stopping=1;
}

static void sleep_ms(int n) {
    struct timespec t= {
        n/1000,(n%1000)*1000000L
    };
    nanosleep(&t,NULL);
}

static void *region;
#ifdef USE_POSIX
static int shmfd=-1;
static sem_t *sem=SEM_FAILED;
static int sem_lock(void) {
    while(sem_wait(sem)<0) {
        if(errno!=EINTR)return -1;
        if(stopping)return -1;
    }
    return 0;
}

static void sem_unlock(void) {
    sem_post(sem);
}

static int attach(int producer) {
    int flags=O_RDWR|(producer?(O_CREAT|O_EXCL):0);
    shmfd=shm_open(SHM_NAME,flags,0600);
    if(shmfd<0)return -1;
    if(producer&&ftruncate(shmfd,MEM_SIZE)<0)return -1;
    region=mmap(NULL,MEM_SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,shmfd,0);
    if(region==MAP_FAILED)return -1;
    sem=sem_open(SEM_NAME,producer?(O_CREAT|O_EXCL):0,0600,1);
    return sem==SEM_FAILED?-1:0;
}

static void cleanup(int producer) {
    if(region&&region!=MAP_FAILED)munmap(region,MEM_SIZE);
    if(shmfd>=0)close(shmfd);
    if(sem!=SEM_FAILED)sem_close(sem);
    if(producer) {
        shm_unlink(SHM_NAME);
        sem_unlink(SEM_NAME);
    }
}

#else
static int shmid=-1,semid=-1;
static int sem_lock(void) {
    struct sembuf op= {
        0,-1,SEM_UNDO
    };
    while(semop(semid,&op,1)<0) {
        if(errno!=EINTR)return -1;
        if(stopping)return -1;
    }
    return 0;
}

static void sem_unlock(void) {
    struct sembuf op= {
        0,1,SEM_UNDO
    };
    semop(semid,&op,1);
}

static int attach(int producer) {
    shmid=shmget(SHM_KEY,MEM_SIZE,0600|(producer?(IPC_CREAT|IPC_EXCL):0));
    if(shmid<0)return -1;
    region=shmat(shmid,NULL,0);
    if(region==(void*)-1)return -1;
    semid=semget(SEM_KEY,1,0600|(producer?(IPC_CREAT|IPC_EXCL):0));
    if(semid<0)return -1;
    if(producer&&semctl(semid,0,SETVAL,1)<0)return -1;
    return 0;
}

static void cleanup(int producer) {
    if(region&&region!=(void*)-1)shmdt(region);
    if(producer) {
        if(shmid>=0)shmctl(shmid,IPC_RMID,NULL);
        if(semid>=0)semctl(semid,0,IPC_RMID);
    }
}

#endif
static struct block *block_at(uint32_t offset) {
    return (struct block*)((char*)region+offset);
}

static int producer(void) {
    if(attach(1)<0) {
        perror("Создание IPC: возможно, производитель уже работает");
        return 1;
    }
    struct header *h=region;
    memset(region,0,MEM_SIZE);
    h->used=sizeof *h;
    unsigned seed=(unsigned)(time(NULL)^getpid());
    puts("Производитель запущен");
    fflush(stdout);
    while(!stopping) {
        if(sem_lock()<0)break;
        int count=1+(int)(rand_r(&seed)%32);
        size_t bytes=sizeof(struct block)+(size_t)count*sizeof(int32_t);
        bytes=(bytes+7u)&~7u;
        if(h->used+bytes>MEM_SIZE) {
            h->finished=1;
            int completed=h->done==h->total;
            sem_unlock();
            if(completed)break;
            sleep_ms(200);
            continue;
        }
        uint32_t offset=h->used;
        struct block *b=block_at(offset);
        b->count=(uint32_t)count;
        b->next=0;
        for(int i=0;i<count;i++)b->values[i]=(int32_t)(rand_r(&seed)%2001)-1000;
        if(h->last)block_at(h->last)->next=offset;
        else h->first=offset;
        h->last=offset;
        h->used+=(uint32_t)bytes;
        h->total++;
        sem_unlock();
        sleep_ms(20);
    }
    if(sem_lock()==0) {
        h->finished=1;
        sem_unlock();
    }
    printf("Сгенерировано %u, обработано %u\n",h->total,h->done);
    cleanup(1);
    return 0;
}

static int consumer(void) {
    if(attach(0)<0) {
        perror("Подключение IPC: сначала запустите производителя");
        return 1;
    }
    struct header *h=region;
    printf("Потребитель pid=%ld\n",(long)getpid());
    fflush(stdout);
    while(!stopping) {
        if(sem_lock()<0)break;
        uint32_t offset=h->first;
        int found=0;
        while(offset) {
            struct block *b=block_at(offset);
            if(b->count) {
                int32_t min=b->values[0],max=min;
                for(uint32_t i=1;i<b->count;i++) {
                    if(b->values[i]<min)min=b->values[i];
                    if(b->values[i]>max)max=b->values[i];
                }
                printf("pid=%ld блок=%u элементов=%u min=%d max=%d\n",(long)getpid(),offset,b->count,min,max);
                fflush(stdout);
                b->count=0;
                h->done++;
                found=1;
                break;
            }
            offset=b->next;
        }
        int complete=h->finished&&h->done==h->total;
        sem_unlock();
        if(complete)break;
        sleep_ms(found?80:150);
    }
    cleanup(0);
    return 0;
}

int main(int argc,char **argv) {
    struct sigaction sa= {
        .sa_handler=on_sig
    };
    sigaction(SIGINT,&sa,NULL);
    sigaction(SIGTERM,&sa,NULL);
    if(argc!=2) {
        fprintf(stderr,"Использование: %s producer|consumer\n",argv[0]);
        return 2;
    }
    if(!strcmp(argv[1],"producer"))return producer();
    if(!strcmp(argv[1],"consumer"))return consumer();
    return 2;
}
