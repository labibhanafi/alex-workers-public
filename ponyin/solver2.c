// solver2.c — varian optimasi solver.c (Ponyin), antarmuka sama + bench2.
// Varian terukur: fill-interleave antar lane, NT-store fill, THP (MADV_HUGEPAGE),
// walk prefetch (self-next / jarak D), const-B unroll. Default range/words = combo.
// Kebenaran: bench2 mencetak checksum state; harus identik antar varian utk key sama.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <pthread.h>
#if defined(__x86_64__)
#include <immintrin.h>
#endif
static const uint8_t BUF[31]={0x9f,0xe2,0x0d,0x31,0x80,0xc6,0xb8,0x00,0xff,0xdc,0x9d,0x2d,0x91,0xe6,0x9b,0xc1,0x3a,0xc9,0xf6,0x2d,0xac,0x20,0x89,0x30,0x4a,0x88,0x0a,0x53,0x72,0xe3,0x96};
#define GOLD 0x9e3779b97f4a7c15ULL
#define M1 0xbf58476d1ce4e5b9ULL
#define M2 0x94d049bb133111ebULL
#define NCELL 4194304u
#define NWALK 16777216u
static inline uint64_t mix(uint64_t x){x+=GOLD;x=(x^(x>>30))*M1;x=(x^(x>>27))*M2;return x^(x>>31);}
static inline uint64_t fnv(const char*k,int n){uint64_t h=0xcbf29ce484222325ULL;for(int i=0;i<n;i++){h^=(uint8_t)k[i];h*=0x100000001b3ULL;}return h;}
static int score_key(uint64_t state,char*out){
  uint64_t a=state;int sc=0;
  for(int i=0;i<31;i++){uint64_t r8=a+GOLD;r8=(r8^(r8>>30))*M1;r8=(r8^(r8>>27))*M2;r8^=r8>>31;a+=GOLD;uint8_t c=BUF[i]^(uint8_t)r8;out[i]=c;
    if(c>=32&&c<127)sc+=2; if((c>='a'&&c<='z')||c==' '||c=='_')sc++;}
  out[31]=0;return sc;}
typedef struct{uint64_t*mem;uint64_t state;char key[64];int klen;} Lane;
typedef struct{int thp;int fill_g;int nt;int pf;int constb;} Opt; // fill_g 0=serial; pf 0=none,-1=self,>0=jarak lane
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static double g_fill_s,g_walk_s; // akumulasi fase wall (bench, 1 thread)
static double g_fill_cpu,g_walk_cpu; // akumulasi fase CPU-time thread
static double cpu_now(){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec+t.tv_nsec/1e9;}

static inline void nt_pair(uint64_t*p,uint64_t v0,uint64_t v1){
#if defined(__aarch64__)
  __asm__ volatile("stnp %0,%1,[%2]"::"r"(v0),"r"(v1),"r"(p):"memory");
#elif defined(__x86_64__)
  _mm_stream_si64((long long*)p,(long long)v0);
  _mm_stream_si64((long long*)(p+1),(long long)v1);
#else
  p[0]=v0;p[1]=v1;
#endif
}
static inline void nt_fence(void){
#if defined(__x86_64__)
  _mm_sfence();
#elif defined(__aarch64__)
  __asm__ volatile("dmb ish":::"memory");
#endif
}

// ---- fill generik ----
static void fill_generic(Lane*L,int B,const Opt*o){
  uint64_t a[64];uint64_t*mm[64];
  for(int b=0;b<B;b++){a[b]=fnv(L[b].key,L[b].klen);mm[b]=L[b].mem;}
  if(o->fill_g==0){ // serial per lane (baseline solver.c)
    for(int b=0;b<B;b++){uint64_t x=a[b];uint64_t*m=mm[b];
      if(o->nt){for(uint32_t i=0;i<NCELL;i+=2){x=mix(x);uint64_t v0=x;x=mix(x);nt_pair(m+i,v0,x);}}
      else for(uint32_t i=0;i<NCELL;i++){x=mix(x);m[i]=x;}
      a[b]=x;}
  }else{ // interleave: chunk fill_g sel per lane
    int G=o->fill_g;
    if(o->nt){ // G genap, NT pair
      for(uint32_t i=0;i<NCELL;i+=G)for(int b=0;b<B;b++){uint64_t x=a[b];uint64_t*m=mm[b]+i;
        for(int j=0;j<G;j+=2){x=mix(x);uint64_t v0=x;x=mix(x);nt_pair(m+j,v0,x);} a[b]=x;}
    }else{
      for(uint32_t i=0;i<NCELL;i+=G)for(int b=0;b<B;b++){uint64_t x=a[b];uint64_t*m=mm[b]+i;
        for(int j=0;j<G;j++){x=mix(x);m[j]=x;} a[b]=x;}
    }
  }
  if(o->nt)nt_fence();
  for(int b=0;b<B;b++)L[b].state=a[b];
}
// ---- walk generik ----
static void walk_generic(Lane*L,int B,const Opt*o){
  uint64_t st[64];uint64_t*mm[64];
  for(int b=0;b<B;b++){st[b]=L[b].state;mm[b]=L[b].mem;}
  if(o->pf==0){
    for(uint32_t i=0;i<NWALK;i++)
      for(int b=0;b<B;b++){uint64_t a=st[b];uint32_t idx=a&0x3fffff;uint64_t v=mm[b][idx];a=mix(a^v);mm[b][idx]=a;st[b]=a;}
  }else if(o->pf<0){ // prefetch alamat langkah berikutnya lane sendiri: -1 write/T0, -2 read/T0, -3 nta
    for(uint32_t i=0;i<NWALK;i++)
      for(int b=0;b<B;b++){uint64_t a=st[b];uint32_t idx=a&0x3fffff;uint64_t v=mm[b][idx];a=mix(a^v);mm[b][idx]=a;st[b]=a;
        if(o->pf==-1)__builtin_prefetch(&mm[b][a&0x3fffff],1,3);
        else if(o->pf==-2)__builtin_prefetch(&mm[b][a&0x3fffff],0,3);
        else __builtin_prefetch(&mm[b][a&0x3fffff],0,0);}
  }else{int D=o->pf; // prefetch lane D di depan
    for(uint32_t i=0;i<NWALK;i++)
      for(int b=0;b<B;b++){int c=b+D;if(c>=B)c-=B;
        __builtin_prefetch(&mm[c][st[c]&0x3fffff],1,3);
        uint64_t a=st[b];uint32_t idx=a&0x3fffff;uint64_t v=mm[b][idx];a=mix(a^v);mm[b][idx]=a;st[b]=a;}
  }
  for(int b=0;b<B;b++)L[b].state=st[b];
}
// ---- const-B: fill interleave G=1 / serial, walk pfself / polos, compiler unroll ----
#define DEF_CONST(BC,FG,PF) \
static void run_const_##BC##_##FG##_##PF(Lane*L){ \
  uint64_t a[BC];uint64_t*mm[BC]; \
  for(int b=0;b<BC;b++){a[b]=fnv(L[b].key,L[b].klen);mm[b]=L[b].mem;} \
  double tf=now();double cf=cpu_now(); \
  if(FG==0){for(int b=0;b<BC;b++){uint64_t x=a[b];uint64_t*m=mm[b]; \
      for(uint32_t i=0;i<NCELL;i++){x=mix(x);m[i]=x;} a[b]=x;}} \
  else{for(uint32_t i=0;i<NCELL;i++) \
      for(int b=0;b<BC;b++){a[b]=mix(a[b]);mm[b][i]=a[b];}} \
  g_fill_s+=now()-tf;g_fill_cpu+=cpu_now()-cf;double tw=now();double cw=cpu_now(); \
  for(uint32_t i=0;i<NWALK;i++) \
    for(int b=0;b<BC;b++){uint64_t x=a[b];uint32_t idx=x&0x3fffff;uint64_t v=mm[b][idx];x=mix(x^v);mm[b][idx]=x;a[b]=x; \
      if(PF)__builtin_prefetch(&mm[b][x&0x3fffff],1,3);} \
  g_walk_s+=now()-tw;g_walk_cpu+=cpu_now()-cw; \
  for(int b=0;b<BC;b++)L[b].state=a[b]; }
DEF_CONST(4,0,0) DEF_CONST(4,1,0) DEF_CONST(4,1,1)
DEF_CONST(8,0,0) DEF_CONST(8,1,0) DEF_CONST(8,1,1)
DEF_CONST(16,0,0) DEF_CONST(16,1,0) DEF_CONST(16,1,1)
DEF_CONST(24,0,0) DEF_CONST(24,1,0) DEF_CONST(24,1,1)
DEF_CONST(32,0,0) DEF_CONST(32,1,0) DEF_CONST(32,1,1)
DEF_CONST(48,1,1)
DEF_CONST(64,1,1)

static void run_batch2(Lane*L,int B,const Opt*o){
  if(o->constb&&!o->nt&&(o->fill_g==0||o->fill_g==1)&&(o->pf==0||o->pf==-1)){
    int fg=o->fill_g,pf=(o->pf==-1);
    if(B==4){if(fg&&pf)run_const_4_1_1(L);else if(fg)run_const_4_1_0(L);else run_const_4_0_0(L);return;}
    if(B==8){if(fg&&pf)run_const_8_1_1(L);else if(fg)run_const_8_1_0(L);else run_const_8_0_0(L);return;}
    if(B==16){if(fg&&pf)run_const_16_1_1(L);else if(fg)run_const_16_1_0(L);else run_const_16_0_0(L);return;}
    if(B==24){if(fg&&pf)run_const_24_1_1(L);else if(fg)run_const_24_1_0(L);else run_const_24_0_0(L);return;}
    if(B==32){if(fg&&pf)run_const_32_1_1(L);else if(fg)run_const_32_1_0(L);else run_const_32_0_0(L);return;}
    if(B==48&&fg&&pf){run_const_48_1_1(L);return;}
    if(B==64&&fg&&pf){run_const_64_1_1(L);return;}
  }
  double tf=now();double cf=cpu_now();fill_generic(L,B,o);g_fill_s+=now()-tf;g_fill_cpu+=cpu_now()-cf;
  double tw=now();double cw=cpu_now();walk_generic(L,B,o);g_walk_s+=now()-tw;g_walk_cpu+=cpu_now()-cw;
}
static Lane* alloc_lanes2(int B,int thp){
  Lane*L=calloc(B,sizeof(Lane));
  for(int b=0;b<B;b++){
    if(thp){ // 32MiB selaras 2MiB + MADV_HUGEPAGE
      size_t sz=33554432;char*base=mmap(NULL,sz+2097152,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
      if(base==MAP_FAILED){perror("mmap thp");exit(1);}
      uintptr_t p=((uintptr_t)base+2097151)&~(uintptr_t)2097151;
      madvise((void*)p,sz,MADV_HUGEPAGE);
      L[b].mem=(uint64_t*)p;
    }else{
      L[b].mem=mmap(NULL,33554432,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB,-1,0);
      if(L[b].mem==MAP_FAILED)L[b].mem=mmap(NULL,33554432,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
      if(L[b].mem==MAP_FAILED){perror("mmap");exit(1);}
    }
  }
  return L;
}
static long anon_huge_kb(void){
  FILE*f=fopen("/proc/self/smaps_rollup","r");if(!f)return -1;
  char line[256];long v=-1;
  while(fgets(line,sizeof line,f))if(sscanf(line,"AnonHugePages: %ld",&v)==1)break;
  fclose(f);return v;
}
static Opt parse_variant(const char*s){
  Opt o={0,0,0,0,0};
  if(!strcmp(s,"base")){}
  else if(!strcmp(s,"fill1"))o.fill_g=1;
  else if(!strcmp(s,"fill2"))o.fill_g=2;
  else if(!strcmp(s,"fill4"))o.fill_g=4;
  else if(!strcmp(s,"fill8"))o.fill_g=8;
  else if(!strcmp(s,"fill16"))o.fill_g=16;
  else if(!strcmp(s,"fill64"))o.fill_g=64;
  else if(!strcmp(s,"nt"))o.nt=1;
  else if(!strcmp(s,"fill2nt")){o.fill_g=2;o.nt=1;}
  else if(!strcmp(s,"fill8nt")){o.fill_g=8;o.nt=1;}
  else if(!strcmp(s,"thp"))o.thp=1;
  else if(!strcmp(s,"thp_fill1")){o.thp=1;o.fill_g=1;}
  else if(!strcmp(s,"pfself"))o.pf=-1;
  else if(!strcmp(s,"pfself_r"))o.pf=-2;
  else if(!strcmp(s,"pfself_nta"))o.pf=-3;
  else if(!strcmp(s,"pf4"))o.pf=4;
  else if(!strcmp(s,"pf8"))o.pf=8;
  else if(!strcmp(s,"const"))o.constb=1;
  else if(!strcmp(s,"const_fill1")){o.constb=1;o.fill_g=1;}
  else if(!strcmp(s,"const_fill1_pfself")){o.constb=1;o.fill_g=1;o.pf=-1;}
  else if(!strcmp(s,"combo")){o.thp=1;o.constb=1;o.fill_g=1;o.pf=-1;}
  else if(!strcmp(s,"combo_nothp")){o.constb=1;o.fill_g=1;o.pf=-1;}
  else if(!strcmp(s,"combo_nt")){o.thp=1;o.fill_g=2;o.nt=1;o.pf=-1;}
  else if(!strcmp(s,"thp_pfself")){o.thp=1;o.pf=-1;}
  else if(!strcmp(s,"thp_fill1_pfself")){o.thp=1;o.fill_g=1;o.pf=-1;}
  else{fprintf(stderr,"varian tak dikenal: %s\n",s);exit(1);}
  return o;
}
static const Opt COMBO={1,1,0,-1,1}; // default produksi solver2

// ---- bench2: warmup 1 batch (steady-state, lane dipakai ulang spt produksi) + reps ----
static int bench2(const char*name,int B,int reps){
  Opt o=parse_variant(name);Lane*L=alloc_lanes2(B,o.thp);
  for(int b=0;b<B;b++){snprintf(L[b].key,64,"warmup%d",b);L[b].klen=strlen(L[b].key);}
  g_fill_s=g_walk_s=0;double t0=now();double c0=cpu_now();run_batch2(L,B,&o);double cold=now()-t0;
  printf("BENCH %s B=%d cold=%.3f cpu=%.3f fill=%.3f walk=%.3f anonhuge_kb=%ld\n",name,B,cold,cpu_now()-c0,g_fill_s,g_walk_s,anon_huge_kb());fflush(stdout);
  for(int r=0;r<reps;r++){
    for(int b=0;b<B;b++){snprintf(L[b].key,64,"testkey%d_%d",r,b);L[b].klen=strlen(L[b].key);}
    g_fill_s=g_walk_s=0;t0=now();c0=cpu_now();run_batch2(L,B,&o);double dt=now()-t0;double dc=cpu_now()-c0;
    uint64_t cs=0;for(int b=0;b<B;b++)cs^=L[b].state+0x9e3779b97f4a7c15ULL*(b+1);
    char out[32];int sc=score_key(L[0].state,out);
    printf("BENCH %s B=%d rep=%d time=%.3f cpu=%.3f fill=%.3f walk=%.3f keys_per_sec=%.3f keys_per_cpu_sec=%.3f checksum=%016llx score0=%d\n",
      name,B,r,dt,dc,g_fill_s,g_walk_s,B/dt,B/dc,(unsigned long long)cs,sc);fflush(stdout);
  }
  return 0;
}
// ---- bench2all: semua varian 1 proses, warmup sekali per set (plain/THP), ronde interleave ----
// Metrik utama cpu (thread CPU-time): kebal deschedule di mesin berbeban; wall ikut dicetak.
static int bench2all(int B,int rounds,char*csv){
  char*names[32];int nv=0;char*save=NULL;
  for(char*t=strtok_r(csv,",",&save);t&&nv<32;t=strtok_r(NULL,",",&save))names[nv++]=t;
  Opt opts[32];int need_plain=0,need_thp=0;
  for(int i=0;i<nv;i++){opts[i]=parse_variant(names[i]);if(opts[i].thp)need_thp=1;else need_plain=1;}
  Lane*plain=need_plain?alloc_lanes2(B,0):NULL;
  Lane*thpl=need_thp?alloc_lanes2(B,1):NULL;
  Lane*sets[2]={plain,thpl};
  for(int s=0;s<2;s++)if(sets[s]){
    for(int b=0;b<B;b++){snprintf(sets[s][b].key,64,"warmup%d",b);sets[s][b].klen=strlen(sets[s][b].key);}
    Opt wo={s,1,0,-1,B==8||B==16||B==4||B==24||B==32};
    double t0=now();double c0=cpu_now();run_batch2(sets[s],B,&wo);
    printf("BENCHALL warmup set=%s B=%d wall=%.3f cpu=%.3f anonhuge_kb=%ld\n",s?"thp":"plain",B,now()-t0,cpu_now()-c0,anon_huge_kb());fflush(stdout);
  }
  for(int r=0;r<rounds;r++){
    for(int k=0;k<nv;k++){
      int i=(k+r)%nv; // rotasi urutan tiap ronde (anti efek posisi/collapse THP)
      Lane*L=opts[i].thp?thpl:plain;
      for(int b=0;b<B;b++){snprintf(L[b].key,64,"testkey%d_%d",r,b);L[b].klen=strlen(L[b].key);}
      g_fill_s=g_walk_s=g_fill_cpu=g_walk_cpu=0;
      double t0=now();double c0=cpu_now();run_batch2(L,B,&opts[i]);
      double dt=now()-t0;double dc=cpu_now()-c0;
      uint64_t cs=0;for(int b=0;b<B;b++)cs^=L[b].state+0x9e3779b97f4a7c15ULL*(b+1);
      printf("BENCHALL %s B=%d round=%d wall=%.3f cpu=%.3f fill_cpu=%.3f walk_cpu=%.3f keys_per_cpu_sec=%.3f checksum=%016llx anonhuge_kb=%ld\n",
        names[i],B,r,dt,dc,g_fill_cpu,g_walk_cpu,B/dc,(unsigned long long)cs,anon_huge_kb());fflush(stdout);
    }
  }
  return 0;
}
// ---- bench2mt: threads x (warmup+reps batch), makespan sesudah barrier ----
static Opt MT_O;static int MT_B,MT_REPS;static pthread_barrier_t MT_BAR;static double MT_MAX;
static void* mt_worker(void*arg){(void)arg;Lane*L=alloc_lanes2(MT_B,MT_O.thp);
  for(int b=0;b<MT_B;b++){snprintf(L[b].key,64,"warmup%d",b);L[b].klen=strlen(L[b].key);}
  run_batch2(L,MT_B,&MT_O);
  pthread_barrier_wait(&MT_BAR);
  double t0=now();double c0=cpu_now();
  for(int r=0;r<MT_REPS;r++){
    for(int b=0;b<MT_B;b++){snprintf(L[b].key,64,"testkey%d_%d",r,b);L[b].klen=strlen(L[b].key);}
    run_batch2(L,MT_B,&MT_O);}
  double dt=now()-t0;double dc=cpu_now()-c0;
  // catat makespan terlama (race benign utk bench, dilindungi atomic max via CAS loop sederhana)
  double old=MT_MAX;while(dt>old){if(__sync_bool_compare_and_swap((long long*)&MT_MAX,*(long long*)&old,*(long long*)&dt))break;old=MT_MAX;}
  uint64_t cs=0;for(int b=0;b<MT_B;b++)cs^=L[b].state;
  printf("MT thread done time=%.3f cpu=%.3f keys_per_cpu_sec=%.3f checksum=%016llx anonhuge_kb=%ld\n",dt,dc,MT_B*MT_REPS/dc,(unsigned long long)cs,anon_huge_kb());fflush(stdout);
  return NULL;}
static int bench2mt(const char*name,int B,int nth,int reps){
  MT_O=parse_variant(name);MT_B=B;MT_REPS=reps;MT_MAX=0;
  pthread_barrier_init(&MT_BAR,NULL,nth);
  pthread_t th[64];double t0=now();
  for(int i=0;i<nth;i++)pthread_create(&th[i],NULL,mt_worker,NULL);
  for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
  printf("BENCHMT %s B=%d threads=%d reps=%d makespan=%.3f total_keys=%d keys_per_sec=%.3f wall_incl_warmup=%.3f\n",
    name,B,nth,reps,MT_MAX,nth*B*reps,nth*B*reps/MT_MAX,now()-t0);fflush(stdout);
  return 0;
}
// ---- produksi: range / words / one, antarmuka = solver.c, jalur COMBO ----
static const char*CS;static int CSLEN,KLEN;static uint64_t GEND;static volatile uint64_t Gnext;static int BATCH,THRESH;
static void idx2key(uint64_t idx,char*k){for(int i=KLEN-1;i>=0;i--){k[i]=CS[idx%CSLEN];idx/=CSLEN;}k[KLEN]=0;}
static void* worker(void*arg){(void)arg;Lane*L=alloc_lanes2(BATCH,COMBO.thp);char out[32];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,BATCH);if(base>=GEND)break;
    int B=BATCH;if(base+B>GEND)B=GEND-base;
    for(int b=0;b<B;b++){idx2key(base+b,L[b].key);L[b].klen=KLEN;}
    if(B==BATCH)run_batch2(L,B,&COMBO);
    else{Opt o=COMBO;o.constb=0;run_batch2(L,B,&o);}
    for(int b=0;b<B;b++){int sc=score_key(L[b].state,out);
      if(sc>=THRESH)printf("HIT score=%d key=%s pt=[%s]\n",sc,L[b].key,out),fflush(stdout);}}
  return NULL;}
char (*WL)[64];
static void* wworker(void*arg){(void)arg;Lane*L=alloc_lanes2(BATCH,COMBO.thp);char out[32];
  for(;;){uint64_t base=__sync_fetch_and_add(&Gnext,BATCH);if(base>=GEND)break;
    int B=BATCH;if(base+B>GEND)B=GEND-base;
    for(int b=0;b<B;b++){strncpy(L[b].key,WL[base+b],63);L[b].klen=strlen(L[b].key);}
    if(B==BATCH)run_batch2(L,B,&COMBO);
    else{Opt o=COMBO;o.constb=0;run_batch2(L,B,&o);}
    for(int b=0;b<B;b++){int sc=score_key(L[b].state,out);
      if(sc>=THRESH)printf("HIT score=%d key=%s pt=[%s]\n",sc,L[b].key,out),fflush(stdout);}}
  return NULL;}
int main(int argc,char**argv){
  if(argc>4&&!strcmp(argv[1],"bench2"))return bench2(argv[2],atoi(argv[3]),atoi(argv[4]));
  if(argc>4&&!strcmp(argv[1],"bench2all"))return bench2all(atoi(argv[2]),atoi(argv[3]),argv[4]);
  if(argc>5&&!strcmp(argv[1],"bench2mt"))return bench2mt(argv[2],atoi(argv[3]),atoi(argv[4]),atoi(argv[5]));
  if(argc>1&&!strcmp(argv[1],"one")){
    Lane*L=alloc_lanes2(1,COMBO.thp);strncpy(L[0].key,argv[2],63);L[0].klen=strlen(argv[2]);
    Opt o=COMBO;o.constb=0;double t0=now();run_batch2(L,1,&o);char out[32];int sc=score_key(L[0].state,out);
    printf("key=%s score=%d pt=[%s] time=%.3fs\n",argv[2],sc,out,now()-t0);return 0;}
  if(argc>8&&!strcmp(argv[1],"range")){
    CS=argv[2];CSLEN=strlen(CS);KLEN=atoi(argv[3]);uint64_t start=strtoull(argv[4],0,10);GEND=strtoull(argv[5],0,10);
    int nth=atoi(argv[6]);BATCH=atoi(argv[7]);THRESH=atoi(argv[8]);Gnext=start;
    pthread_t th[64];double t0=now();
    for(int i=0;i<nth;i++)pthread_create(&th[i],NULL,worker,NULL);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    printf("DONE range %llu-%llu %.1fs %.2f keys/s\n",(unsigned long long)start,(unsigned long long)GEND,now()-t0,(GEND-start)/(now()-t0));
    return 0;}
  if(argc>5&&!strcmp(argv[1],"words")){
    FILE*f=fopen(argv[2],"r");if(!f){perror("words file");return 1;}
    int nth=atoi(argv[3]);BATCH=atoi(argv[4]);THRESH=atoi(argv[5]);
    char (*list)[64]=malloc(sizeof(char[64])*4000000);int n=0;char line[128];
    while(fgets(line,128,f)&&n<4000000){line[strcspn(line,"\r\n")]=0;if(line[0]){strncpy(list[n],line,63);n++;}}
    fclose(f);printf("words=%d\n",n);fflush(stdout);
    WL=list;Gnext=0;GEND=n;
    pthread_t th[64];double t0=now();
    for(int i=0;i<nth;i++)pthread_create(&th[i],NULL,wworker,NULL);
    for(int i=0;i<nth;i++)pthread_join(th[i],NULL);
    printf("DONE words %d %.1fs %.2f keys/s\n",n,now()-t0,n/(now()-t0));return 0;}
  fprintf(stderr,"usage: bench2 VAR B REPS | bench2mt VAR B THR REPS | one KEY | range charset len start end threads batch thresh | words file threads batch thresh\n");return 1;}
