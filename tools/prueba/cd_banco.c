#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
uint8_t ram[0x200000]; int queue; uint32_t loads; int pushes;
#define A(a) ((a)&0x1fffff)
uint32_t psx_mod_read_word(uint32_t a){uint32_t v;memcpy(&v,ram+A(a),4);return v;}
uint8_t psx_mod_read_byte(uint32_t a){return ram[A(a)];}
void psx_mod_write_word(uint32_t a,uint32_t v){memcpy(ram+A(a),&v,4);}
void psx_mod_write_byte(uint32_t a,uint8_t v){ram[A(a)]=v;}
int psx_mod_dma_write_ram(uint32_t d,const void*p,uint32_t n,int l){memcpy(ram+A(d),p,n);loads++;return 1;}
static int (*fn)(void*,uint32_t);
int psx_mod_set_function_replacement(uint32_t a,int(*f)(void*,uint32_t)){(void)a;fn=f;return 1;}
void sfex_logf(const char*f,...){va_list a;va_start(a,f);vprintf(f,a);va_end(a);}
void sfex_loads_clean(void){} int replay_session_state(void){return 0;}
void cdrom_write(uint32_t a,uint32_t v){(void)a;(void)v;}
int iso_mounted_read_raw(uint32_t l,uint8_t*b){memset(b,0,2352);b[15]=2;b[16]=1;b[17]=l%8;b[18]=0x64;b[19]=1;return 1;}
void spu_cd_audio_push(const int16_t*s,int n){(void)s;queue+=n;if(n)pushes++;}
uint32_t spu_cd_snapshot_bytes(void){return 4+4*queue;}
int step(void){int r=fn(0,0);queue=queue>735?queue-735:0;return r;}
