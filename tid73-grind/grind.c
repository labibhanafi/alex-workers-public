// TID-73 stage grinder v2: direct SHA256_Transform (SHA-NI path in OpenSSL)
// usage: grind2 <c_hex64> <slot> <threshold_u64> <start_nonce> <max_tries> <threads>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <openssl/sha.h>

static uint8_t C[32];
static uint32_t SLOTFIELD;
static uint64_t THRESH;
static volatile uint64_t found_nonce = UINT64_MAX;
static volatile int done = 0;

typedef struct { uint64_t start; uint64_t tries; uint64_t tried; uint32_t leafw[8]; } job_t;

static void* worker(void* arg){
    job_t* j=(job_t*)arg;
    // template block (64 bytes): preimage 54B + padding
    uint8_t blk[64];
    memcpy(blk, C, 8);
    uint32_t sf=SLOTFIELD;
    blk[16]=(uint8_t)(sf>>24); blk[17]=(uint8_t)(sf>>16); blk[18]=(uint8_t)(sf>>8); blk[19]=(uint8_t)sf;
    blk[20]=0x82; blk[21]=0x82;
    memcpy(blk+22, C, 32);
    blk[54]=0x80; memset(blk+55,0,5);
    blk[60]=0; blk[61]=0; blk[62]=0x01; blk[63]=0xB0; // 432 bits
    uint64_t n=j->start; uint64_t end=j->start+j->tries;
    while(n<end && !done){
        for(int k=0;k<8192 && n<end;k++,n++){
            for(int i=0;i<8;i++) blk[8+i]=(uint8_t)(n>>(56-8*i));
            uint32_t st[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
            SHA256_Transform(st, blk);
            uint64_t v=((uint64_t)st[0]<<32)|st[1];
            if(v<THRESH){
                if(!done){ done=1; found_nonce=n; memcpy(j->leafw,st,sizeof(st)); }
                j->tried=n-j->start+1; return NULL;
            }
        }
    }
    j->tried=n-j->start; return NULL;
}

static int hexval(char ch){ if(ch>='0'&&ch<='9')return ch-'0'; if(ch>='a'&&ch<='f')return ch-'a'+10; if(ch>='A'&&ch<='F')return ch-'A'+10; return -1; }

int main(int argc,char**argv){
    if(argc<7){ fprintf(stderr,"usage\n"); return 2; }
    const char* hx=argv[1];
    for(int i=0;i<32;i++) C[i]=(uint8_t)((hexval(hx[2*i])<<4)|hexval(hx[2*i+1]));
    SLOTFIELD=16384+(uint32_t)strtoul(argv[2],NULL,10);
    THRESH=strtoull(argv[3],NULL,10);
    uint64_t start=strtoull(argv[4],NULL,10);
    uint64_t tries=strtoull(argv[5],NULL,10);
    int nthreads=atoi(argv[6]);
    pthread_t th[64]; job_t jobs[64];
    uint64_t per=tries/nthreads;
    for(int i=0;i<nthreads;i++){
        jobs[i].start=start+per*i; jobs[i].tries=(i==nthreads-1)?(tries-per*(nthreads-1)):per; jobs[i].tried=0;
        pthread_create(&th[i],NULL,worker,&jobs[i]);
    }
    uint64_t total=0; uint32_t leafw[8]; int have=0;
    for(int i=0;i<nthreads;i++){ pthread_join(th[i],NULL); total+=jobs[i].tried; if(found_nonce!=UINT64_MAX && jobs[i].start<=found_nonce && found_nonce<jobs[i].start+jobs[i].tries){ memcpy(leafw,jobs[i].leafw,sizeof(leafw)); have=1; } }
    if(have){
        printf("FOUND %llu ",(unsigned long long)found_nonce);
        for(int w=0;w<8;w++) printf("%08x",leafw[w]);
        printf(" tried=%llu\n",(unsigned long long)total);
    } else printf("NONE tried=%llu\n",(unsigned long long)total);
    return 0;
}
