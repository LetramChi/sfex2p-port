/* Bench: compiles the port's .c files against an R3000 interpreter and runs fights
 * frame by frame from a savestate (sim.py). Without graphics, sound or BIOS. */
#include "interp.inc"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "cpu_state.h"
#include "mod_plugins.h"
#include "replay_session.h"
static struct CPUState cs; int bad; char msg[256];
static uint8_t* a_(uint32_t a){uint8_t*p=m(a);if(!p){snprintf(msg,sizeof msg,"access %08x",a);bad=1;static uint32_t z;return (uint8_t*)&z;}return p;}
uint32_t psx_mod_read_word(uint32_t a){return *(uint32_t*)a_(a);} uint16_t psx_mod_read_half(uint32_t a){return *(uint16_t*)a_(a);} uint8_t psx_mod_read_byte(uint32_t a){return *a_(a);}
void psx_mod_write_word(uint32_t a,uint32_t v){*(uint32_t*)a_(a)=v;} void psx_mod_write_half(uint32_t a,uint16_t v){*(uint16_t*)a_(a)=v;} void psx_mod_write_byte(uint32_t a,uint8_t v){*a_(a)=v;}
void psx_mod_write_code_word(uint32_t a,uint32_t v){psx_mod_write_word(a,v);}
int psx_mod_host_write_ram(uint32_t a,const void*d,uint32_t n){memcpy(a_(a),d,n);return 1;}
int psx_mod_read_disc_file(const char*p,void*b,uint32_t cap,uint32_t*sz){char f[300];snprintf(f,300,"%s/%s",getenv("SFEX_DISCO"),p);FILE*h=fopen(f,"rb");if(!h)return 0;fseek(h,0,2);*sz=ftell(h);rewind(h);if(b)fread(b,1,*sz,h);fclose(h);return 1;}
static char stage_opt[16]="original"; int psx_mod_current_option_value(const char*i,char*o,uint32_t n){snprintf(o,n,"%s",stage_opt);return 1;}
void sfex_logf(const char*f,...){va_list v;va_start(v,f);vprintf(f,v);va_end(v);}
int sfex_replay_idle(void){return 1;} ReplayState replay_session_state(void){return REPLAY_IDLE;} int sfex_jp_stage_active(void){return 1;}
typedef struct{const char*id;uint32_t a;PSXModFunctionEntryCallback f;}H; static H hk[64];static int nh; static struct{const char*id;void(*f)(void);}vb[8],ac[8];static int nvb,nac;
int psx_mod_register_function_entry_plugin(const char*i,uint32_t a,PSXModFunctionEntryCallback f){hk[nh++]=(H){i,a,f};return 1;}
int psx_mod_register_vblank_plugin(const char*i,PSXModVBlankCallback f){vb[nvb].id=i;vb[nvb++].f=f;return 1;}
int psx_mod_register_activation_plugin(const char*i,PSXModActivationCallback f){ac[nac].id=i;ac[nac++].f=f;return 1;}
int psx_mod_register_session_reset_plugin(const char*i,PSXModActivationCallback f){return 1;} int psx_mod_register_option_changed_plugin(const char*i,PSXModOptionChangedCallback f){return 1;}
int in_mod; 
/* keep it from going outside: what the drawing of a clone writes */
uint32_t guard_lo,guard_hi; int guard;
int watch(uint32_t k,int sz,uint32_t pc){ if((k>=0x130000&&k<0x1cb000)||(k>=0x100000&&k<0x113000)){snprintf(msg,sizeof msg,"writes code %08x from %08x",k,pc);return 1;}
 return 0;}
uint32_t psx_mod_call_guest(struct CPUState*c,uint32_t f,uint32_t ra,uint32_t a0,uint32_t a1,uint32_t a2,uint32_t a3){uint32_t s[32],h=hi,l=lo;memcpy(s,g,sizeof s);g[4]=a0;g[5]=a1;g[6]=a2;g[7]=a3;g[31]=0x80010000;int e=run(f,0x80010000,30000000);uint32_t r=g[2];if(e&&!bad){bad=1;snprintf(msg+strlen(msg),100," | call %08x err %d pc %08x a %08x",f,e,errpc,erra);}memcpy(g,s,sizeof s);hi=h;lo=l;return r;}
uint32_t psx_mod_call_guest_uncharged(struct CPUState*c,uint32_t f,uint32_t ra,uint32_t a0,uint32_t a1,uint32_t a2,uint32_t a3,uint32_t b,int*ch){return psx_mod_call_guest(c,f,ra,a0,a1,a2,a3);}
static int stub(uint32_t to){switch(to){case 0x801c249c:{static uint32_t v=5000;g[2]=++v;return 1;}case 0x801c2534:case 0x801c2b28:case 0x80130878:case 0x801b6488:case 0x801b6b04:case 0x801c99d8:case 0x801c2a20:g[2]=0;return 1;} if((to&0x1fffffff)<0x10000||(to&0x1fffffff)>=0x1fc00000){g[2]=0;return 1;} return 0;}
int hooks_on=1;
int call_hook(uint32_t to){ if(bad)return 0; if(hooks_on)for(int i=0;i<nh;i++)if(((hk[i].a^to)&0x1fffffff)==0){memcpy(cs.gpr,g,sizeof g);hk[i].f(&cs,to);} return stub(to);}
void sfex_clones_register(void);void sfex_practice_stage_register(void);
void h_init(uint8_t*ram,const char*st){R=ram;snprintf(stage_opt,16,"%s",st);sfex_clones_register();sfex_practice_stage_register();for(int i=0;i<nac;i++)if(strcmp(ac[i].id,"sfex.fight-replays"))ac[i].f();}
void h_ram(uint8_t*ram){R=ram;bad=0;msg[0]=0;}
int h_vblank(void){for(int i=0;i<nvb;i++)vb[i].f();return bad;}
int h_call(uint32_t f,uint32_t a0,uint32_t a1,uint32_t a2,uint32_t a3,uint32_t gp){memset(g,0,sizeof g);g[4]=a0;g[5]=a1;g[6]=a2;g[7]=a3;g[28]=gp;g[29]=0x801ff000;g[31]=0x80010000;int e=run(f,0x80010000,60000000);if(bad)return 100;return e;}
uint32_t h_v0(void){return g[2];} const char*h_msg(void){return msg;} uint32_t h_pc(void){return errpc;} uint32_t h_ad(void){return erra;} uint32_t h_ra(void){return g[31];}
