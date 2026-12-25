#include "sfex_crash.h"
#include "cpu_state.h"
#include "psx_sdl.h"
#include "sfex_log.h"
#include <stdlib.h>
#include <string.h>
CPUState cpu0; CPUState* debug_cpu_ptr=&cpu0; uint64_t s_frame_count=0; volatile uint32_t g_psx_last_fn_entry=0x80012345;
__attribute__((noinline)) int deep(volatile int* p,int n){ volatile char b[4096]; b[0]=n; return n>0? deep(p,n+1)+b[0]:0; }
__attribute__((noinline)) void bad(volatile int* p){ *p=1; }
__attribute__((noinline)) void spin(double s){ uint64_t t=SDL_GetTicks()+(uint64_t)(s*1000); while(SDL_GetTicks()<t); }
int main(int c,char**v){ SDL_SetMainReady(); sfex_crash_install(); sfex_logf("hola %d\n",1); for(int i=0;i<40;i++) sfex_logf("linea %d\n",i); s_frame_count=5; sfex_crash_watch();
 const char*m=v[1];
 if(!strcmp(m,"av")) bad((int*)0x10); if(!strcmp(m,"so")) return deep(0,1); if(!strcmp(m,"ab")) abort(); if(!strcmp(m,"fa")) psx_fatal_halt("prueba");
 if(!strcmp(m,"fz")){ spin(9); s_frame_count++; SDL_Delay(1000);} if(!strcmp(m,"fz2")) spin(9);
 if(!strcmp(m,"pa")){ sfex_crash_pause(1); spin(8);} sfex_closing("fin normal"); return 0; }
