// Ponyin puzzle LAMA 26 Des 2026 (post 2136813327758311741)
// Rekonstruksi persis dari assembly di post (old-asm.txt):
//   rax = FNV-1a64(key)
//   stretch 10000x: rax = mix(rax)   [mix: +GOLD, finalizer splitmix]
//   decode 112 byte: rax += GOLD; buf[i] ^= (uint8)finalizer(rax)
// Tanpa fill/walk memory-hard (beda puzzle baru buf31).
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
static const uint8_t BUF[112]={0xe0,0xca,0xe3,0xe5,0x48,0x38,0x29,0xa2,0x51,0x3b,0x42,0x23,0x5d,0x91,0x32,0x1b,0xa1,0x96,0x4c,0xf3,0xed,0x09,0x9f,0xca,0x06,0xbe,0x8d,0xba,0x89,0xb1,0x79,0x8c,0x52,0xb6,0x29,0xf5,0xf5,0xe0,0x2e,0x78,0x22,0x76,0x5d,0x6c,0x2f,0x48,0x8d,0xa1,0xd6,0x73,0x19,0x55,0x0e,0xf4,0x39,0xd8,0x80,0xb8,0xc3,0xd4,0xea,0x30,0xfd,0x80,0x46,0x5a,0x10,0x4f,0xc2,0xc4,0x2d,0x7b,0x06,0x69,0xe2,0xcd,0x69,0xe5,0xe7,0xba,0x1b,0x12,0xad,0x83,0xb4,0x71,0x25,0xee,0x5c,0xb7,0x59,0x80,0x1e,0x99,0x2f,0xee,0x31,0x3a,0xc0,0x83,0x28,0x38,0x76,0xaf,0x28,0xc0,0xac,0x72,0x8a,0xc7,0x50,0x39};
#define GOLD 0x9e3779b97f4a7c15ULL
#define M1 0xbf58476d1ce4e5b9ULL
#define M2 0x94d049bb133111ebULL
static inline uint64_t mix(uint64_t x){x+=GOLD;x=(x^(x>>30))*M1;x=(x^(x>>27))*M2;return x^(x>>31);}
static inline uint64_t fin(uint64_t x){x=(x^(x>>30))*M1;x=(x^(x>>27))*M2;return x^(x>>31);}
// returns printable count; out gets plaintext (112 + NUL, non-printable -> '.')
static int try_key(const char*k,int n,char*out,int*letters){
  uint64_t a=0xcbf29ce484222325ULL;
  for(int i=0;i<n;i++){a^=(uint8_t)k[i];a*=0x100000001b3ULL;}
  for(int i=0;i<10000;i++)a=mix(a);
  int pr=0,lt=0;
  for(int i=0;i<112;i++){a+=GOLD;uint8_t c=BUF[i]^(uint8_t)fin(a);
    if(c>=32&&c<127){pr++;out[i]=c;}else if(c=='\n'||c=='\t'){pr++;out[i]=' ';}else out[i]='.';
    if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||c==' ')lt++;}
  out[112]=0;*letters=lt;return pr;
}
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static char (*WL)[64];static int WN;static volatile uint64_t Gnext;static int THRESH;
typedef struct{int pr,lt;char key[64];char pt[113];} Best;
static Best TB[64][5];
static void* wworker(void*arg){
  long tid=(long)arg;char out[113];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,256);if(base>=(uint64_t)WN)break;
    uint64_t end=base+256;if(end>(uint64_t)WN)end=WN;
    for(uint64_t i=base;i<end;i++){int lt;int pr=try_key(WL[i],strlen(WL[i]),out,&lt);
      if(pr>=THRESH)printf("HIT printable=%d/112 letters=%d key=%s pt=[%s]\n",pr,lt,WL[i],out),fflush(stdout);
      // keep thread top5 by printable then letters
      Best*b=TB[tid];
      if(pr>b[4].pr||(pr==b[4].pr&&lt>b[4].lt)){
        b[4].pr=pr;b[4].lt=lt;strncpy(b[4].key,WL[i],63);strcpy(b[4].pt,out);
        for(int j=4;j>0&&(b[j].pr>b[j-1].pr||(b[j].pr==b[j-1].pr&&b[j].lt>b[j-1].lt));j--){Best t=b[j];b[j]=b[j-1];b[j-1]=t;}
      }
    }}
  return NULL;
}
static const char*CS;static int CSLEN,KLEN;static uint64_t GEND;
static void* rworker(void*arg){
  long tid=(long)arg;char out[113],key[64];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,256);if(base>=GEND)break;
    uint64_t end=base+256;if(end>GEND)end=GEND;
    for(uint64_t idx=base;idx<end;idx++){uint64_t v=idx;
      for(int i=KLEN-1;i>=0;i--){key[i]=CS[v%CSLEN];v/=CSLEN;}key[KLEN]=0;
      int lt;int pr=try_key(key,KLEN,out,&lt);
      if(pr>=THRESH)printf("HIT printable=%d/112 letters=%d key=%s pt=[%s]\n",pr,lt,key,out),fflush(stdout);
      Best*b=TB[tid];
      if(pr>b[4].pr||(pr==b[4].pr&&lt>b[4].lt)){
        b[4].pr=pr;b[4].lt=lt;strncpy(b[4].key,key,63);strcpy(b[4].pt,out);
        for(int j=4;j>0&&(b[j].pr>b[j-1].pr||(b[j].pr==b[j-1].pr&&b[j].lt>b[j-1].lt));j--){Best t=b[j];b[j]=b[j-1];b[j-1]=t;}
      }
    }}
  return NULL;
}
static void print_top(int nth){
  Best all[320];int m=0;
  for(int t=0;t<nth;t++)for(int j=0;j<5;j++)if(TB[t][j].key[0])all[m++]=TB[t][j];
  for(int i=0;i<m;i++)for(int j=i+1;j<m;j++)
    if(all[j].pr>all[i].pr||(all[j].pr==all[i].pr&&all[j].lt>all[i].lt)){Best t=all[i];all[i]=all[j];all[j]=t;}
  for(int i=0;i<m&&i<5;i++)printf("TOP%d printable=%d/112 letters=%d key=%s pt=[%s]\n",i+1,all[i].pr,all[i].lt,all[i].key,all[i].pt);
}
int main(int argc,char**argv){
  if(argc>2&&!strcmp(argv[1],"one")){
    char out[113];int lt;double t0=now();int pr=try_key(argv[2],strlen(argv[2]),out,&lt);
    printf("key=%s printable=%d/112 letters=%d pt=[%s] time=%.4fs\n",argv[2],pr,lt,out,now()-t0);return 0;}
  if(argc>4&&!strcmp(argv[1],"words")){
    FILE*f=fopen(argv[2],"r");if(!f){perror("open");return 1;}
    int nth=atoi(argv[3]);THRESH=atoi(argv[4]);
    WL=malloc(sizeof(char[64])*8000000);int n=0;char line[128];
    while(fgets(line,128,f)&&n<8000000){line[strcspn(line,"\r\n")]=0;if(line[0]){strncpy(WL[n],line,63);WL[n][63]=0;n++;}}
    fclose(f);WN=n;Gnext=0;printf("words=%d threads=%d thresh=%d\n",n,nth,THRESH);fflush(stdout);
    pthread_t th[64];double t0=now();
    for(long i=0;i<nth;i++)pthread_create(&th[i],NULL,wworker,(void*)i);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    double dt=now()-t0;print_top(nth);
    printf("DONE words %d %.2fs %.0f keys/s\n",n,dt,n/dt);return 0;}
  if(argc>7&&!strcmp(argv[1],"range")){
    CS=argv[2];CSLEN=strlen(CS);KLEN=atoi(argv[3]);
    uint64_t start=strtoull(argv[4],0,10);GEND=strtoull(argv[5],0,10);
    int nth=atoi(argv[6]);THRESH=atoi(argv[7]);Gnext=start;
    printf("range charset=%s len=%d %llu-%llu threads=%d thresh=%d\n",CS,KLEN,
      (unsigned long long)start,(unsigned long long)GEND,nth,THRESH);fflush(stdout);
    pthread_t th[64];double t0=now();
    for(long i=0;i<nth;i++)pthread_create(&th[i],NULL,rworker,(void*)i);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    double dt=now()-t0;print_top(nth);
    printf("DONE range %llu %.2fs %.0f keys/s\n",(unsigned long long)(GEND-start),dt,(GEND-start)/dt);return 0;}
  fprintf(stderr,"usage: one KEY | words FILE THREADS THRESH | range CHARSET LEN START END THREADS THRESH\n");return 1;
}
