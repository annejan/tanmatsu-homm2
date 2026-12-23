// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Heap of a game on a PC, without what SDL 3 and X11 allocate (about 40 MB
// under sdl2-compat): counts only allocations whose near callers are in
// the game binary, here 0x400000-0x900000 of a non-PIE build (-no-pie).
//   gcc -O2 -shared -fPIC -o gamemalloc.so gamemalloc.c
//   LD_PRELOAD=./gamemalloc.so ./game &   kill -USR1 <pid>
// Each SIGUSR1 prints: live bytes, peak since the last print, blocks, and
// bytes/blocks in six size classes (<256, <4K, <64K, <1M, <4M, more).

#define _GNU_SOURCE
#include <execinfo.h>
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <pthread.h>
extern void *__libc_malloc(size_t); extern void __libc_free(void*); extern void *__libc_realloc(void*,size_t); extern void *__libc_calloc(size_t,size_t);
#define N (1u<<22)
static uintptr_t K[N]; static uint32_t V[N];
static pthread_mutex_t m=PTHREAD_MUTEX_INITIALIZER; static __thread int in;
static long live,peak,nl,bk[6],bn[6];
static int bi(long s){return s<256?0:s<4096?1:s<65536?2:s<1048576?3:s<4194304?4:5;}
static int game(void){ if(in)return 0; in=1; void*f[4]; int k=backtrace(f,4); in=0; for(int i=1;i<k&&i<4;i++){uintptr_t a=(uintptr_t)f[i]; if(a>=0x400000&&a<0x900000)return 1;} return 0; }
static void add(void*p,size_t s){ if(!p)return; pthread_mutex_lock(&m); uint32_t h=((uintptr_t)p>>4)*2654435761u&(N-1); while(K[h]&&K[h]!=1)h=(h+1)&(N-1); K[h]=(uintptr_t)p; V[h]=s; live+=s; nl++; bk[bi(s)]+=s; bn[bi(s)]++; if(live>peak)peak=live; pthread_mutex_unlock(&m); }
static void sub(void*p){ if(!p)return; pthread_mutex_lock(&m); uint32_t h=((uintptr_t)p>>4)*2654435761u&(N-1); while(K[h]){ if(K[h]==(uintptr_t)p){ long s=V[h]; K[h]=1; live-=s; nl--; bk[bi(s)]-=s; bn[bi(s)]--; break;} h=(h+1)&(N-1);} pthread_mutex_unlock(&m); }
void *malloc(size_t n){ void*p=__libc_malloc(n); if(game())add(p,n); return p; }
void *calloc(size_t a,size_t b){ void*p=__libc_calloc(a,b); if(game())add(p,a*b); return p; }
void *realloc(void*o,size_t n){ int g=game(); sub(o); void*p=__libc_realloc(o,n); if(g)add(p,n); return p; }
void free(void*p){ sub(p); __libc_free(p); }
static void h(int s){ char b[200]; int n=snprintf(b,sizeof b,"GM live %ld peak %ld blocks %ld |",live,peak,nl); for(int i=0;i<6;i++)n+=snprintf(b+n,sizeof b-n," %ld/%ld",bk[i],bn[i]); b[n++]='\n'; write(2,b,n); peak=live; }
__attribute__((constructor)) static void init(void){ void*f[2]; backtrace(f,2); signal(SIGUSR1,h); }
