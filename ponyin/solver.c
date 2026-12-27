#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <pthread.h>
static const uint8_t BUF[31]={0x9f,0xe2,0x0d,0x31,0x80,0xc6,0xb8,0x00,0xff,0xdc,0x9d,0x2d,0x91,0xe6,0x9b,0xc1,0x3a,0xc9,0xf6,0x2d,0xac,0x20,0x89,0x30,0x4a,0x88,0x0a,0x53,0x72,0xe3,0x96};
#define GOLD 0x9e3779b97f4a7c15ULL
#define M1 0xbf58476d1ce4e5b9ULL
#define M2 0x94d049bb133111ebULL
static inline uint64_t mix(uint64_t x){x+=GOLD;x=(x^(x>>30))*M1;x=(x^(x>>27))*M2;return x^(x>>31);}
static inline uint64_t fnv(const char*k,int n){uint64_t h=0xcbf29ce484222325ULL;for(int i=0;i<n;i++){h^=(uint8_t)k[i];h*=0x100000001b3ULL;}return h;}
static int score_key(uint64_t state,char*out){
  uint64_t a=state;int sc=0;
  for(int i=0;i<31;i++){uint64_t r8=a+GOLD;r8=(r8^(r8>>30))*M1;r8=(r8^(r8>>27))*M2;r8^=r8>>31;a+=GOLD;uint8_t c=BUF[i]^(uint8_t)r8;out[i]=c;
    if(c>=32&&c<127)sc+=2; if((c>='a'&&c<='z')||c==' '||c=='_')sc++;}
  out[31]=0;return sc;}
// batch of B keys interleaved
typedef struct{uint64_t*mem;uint64_t state;char key[64];int klen;} Lane;
static void run_batch(Lane*L,int B){
  for(int b=0;b<B;b++){uint64_t a=fnv(L[b].key,L[b].klen);uint64_t*m=L[b].mem;
    for(uint32_t i=0;i<4194304;i++){a=mix(a);m[i]=a;} L[b].state=a;}
  uint64_t st[64];uint64_t*mm[64];
  for(int b=0;b<B;b++){st[b]=L[b].state;mm[b]=L[b].mem;}
  for(uint32_t i=0;i<16777216;i++){
    for(int b=0;b<B;b++){uint64_t a=st[b];uint32_t idx=a&0x3fffff;uint64_t v=mm[b][idx];a=mix(a^v);mm[b][idx]=a;st[b]=a;}
  }
  for(int b=0;b<B;b++)L[b].state=st[b];
}
static Lane* alloc_lanes(int B){Lane*L=calloc(B,sizeof(Lane));
  for(int b=0;b<B;b++){L[b].mem=mmap(NULL,33554432,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB,-1,0);
    if(L[b].mem==MAP_FAILED)L[b].mem=mmap(NULL,33554432,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);}
  return L;}
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
// global work: charset+len, index range [start,end) stepped by stride across threads internally via atomic counter chunks
static const char*CS;static int CSLEN,KLEN;static uint64_t GSTART,GEND;static volatile uint64_t Gnext;static int BATCH,THRESH;
static void idx2key(uint64_t idx,char*k){for(int i=KLEN-1;i>=0;i--){k[i]=CS[idx%CSLEN];idx/=CSLEN;}k[KLEN]=0;}
static void* worker(void*arg){(void)arg;Lane*L=alloc_lanes(BATCH);char out[32];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,BATCH);if(base>=GEND)break;
    int B=BATCH;if(base+B>GEND)B=GEND-base;
    for(int b=0;b<B;b++){idx2key(base+b,L[b].key);L[b].klen=KLEN;}
    run_batch(L,B);
    for(int b=0;b<B;b++){int sc=score_key(L[b].state,out);
      if(sc>=THRESH)printf("HIT score=%d key=%s pt=[%s]\n",sc,L[b].key,out),fflush(stdout);}}
  return NULL;}
char (*WL)[64];int WN;
static void* wworker(void*arg){(void)arg;Lane*L=alloc_lanes(BATCH);char out[32];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,BATCH);if(base>=GEND)break;
    int B=BATCH;if(base+B>GEND)B=GEND-base;
    for(int b=0;b<B;b++){strncpy(L[b].key,WL[base+b],63);L[b].klen=strlen(L[b].key);}
    run_batch(L,B);
    for(int b=0;b<B;b++){int sc=score_key(L[b].state,out);
      if(sc>=THRESH)printf("HIT score=%d key=%s pt=[%s]\n",sc,L[b].key,out),fflush(stdout);}}
  return NULL;}
int main(int argc,char**argv){
  if(argc>1&&!strcmp(argv[1],"bench")){
    int B=atoi(argv[2]);Lane*L=alloc_lanes(B);
    for(int b=0;b<B;b++){snprintf(L[b].key,64,"testkey%d",b);L[b].klen=strlen(L[b].key);}
    double t0=now();run_batch(L,B);double dt=now()-t0;char out[32];
    printf("batch=%d time=%.3fs per_key=%.3fs keys_per_sec=%.2f pt0=[%s] score=%d\n",B,dt,dt/B,B/dt,out,score_key(L[0].state,out));
    return 0;}
  if(argc>1&&!strcmp(argv[1],"one")){
    Lane*L=alloc_lanes(1);strncpy(L[0].key,argv[2],63);L[0].klen=strlen(argv[2]);
    double t0=now();run_batch(L,1);char out[32];int sc=score_key(L[0].state,out);
    printf("key=%s score=%d pt=[%s] time=%.3fs\n",argv[2],sc,out,now()-t0);return 0;}
  // range: solver range charset len start end threads batch thresh
  if(argc>8&&!strcmp(argv[1],"range")){
    CS=argv[2];CSLEN=strlen(CS);KLEN=atoi(argv[3]);GSTART=strtoull(argv[4],0,10);GEND=strtoull(argv[5],0,10);
    int nth=atoi(argv[6]);BATCH=atoi(argv[7]);THRESH=atoi(argv[8]);Gnext=GSTART;
    pthread_t th[64];double t0=now();
    for(int i=0;i<nth;i++)pthread_create(&th[i],NULL,worker,NULL);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    printf("DONE range %llu-%llu %.1fs %.2f keys/s\n",(unsigned long long)GSTART,(unsigned long long)GEND,now()-t0,(GEND-GSTART)/(now()-t0));
    return 0;}

  if(argc>4&&!strcmp(argv[1],"words")){
    FILE*f=fopen(argv[2],"r");int nth=atoi(argv[3]);BATCH=atoi(argv[4]);THRESH=atoi(argv[5]);
    char (*list)[64]=malloc(sizeof(char[64])*4000000);int n=0;char line[128];
    while(fgets(line,128,f)&&n<4000000){line[strcspn(line,"\r\n")]=0;if(line[0]){strncpy(list[n],line,63);n++;}}
    fclose(f);printf("words=%d\n",n);fflush(stdout);
    // reuse range machinery via globals hack: store list in static via CS pointer abuse not possible; do simple pthread below
    extern char (*WL)[64]; extern int WN; WL=list; WN=n; Gnext=0; GEND=n;
    pthread_t th[64];double t0=now();
    for(int i=0;i<nth;i++)pthread_create(&th[i],NULL,wworker,NULL);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    printf("DONE words %d %.1fs %.2f keys/s\n",n,now()-t0,n/(now()-t0));return 0;}
  fprintf(stderr,"usage: bench B | one KEY | range charset len start end threads batch thresh\n");return 1;}
