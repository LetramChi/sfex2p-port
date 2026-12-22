// Menu del port fuera del juego: host y catalogo de mentira, el codigo real de
// recomp-ui (psx_menu_*.cpp) y un rasterizador. Escribe capturas .ppm, imprime
// donde queda el foco y termina con 200.000 teclas y clics al azar.
// Compilar: tools/menu_test/build.sh <carpeta de build de Linux con Ninja>.
#include <math.h>
#include "psx_menu_host.h"
#include "recomp_launcher.h"
#include "recomp_ui_psx_menu.h"
#include "common/recomp_runtime_ui_internal.h"
#include "consoles/psx/psx_menu_provider_internal.h"
#include "consoles/psx/psx_menu_panel.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "feat.inc"
#define CP(d,s) snprintf(d,sizeof d,"%s",s)
static int fc(void*){return FS.size();}
static int fg(void*,int i,RecompLauncherCModFeature*o){memset(o,0,sizeof*o);auto&f=FS[i];CP(o->id,f.id);CP(o->package_id,f.pkg);CP(o->name,f.name);CP(o->description,f.desc);CP(o->group,f.group);o->enabled=f.en;o->option_count=f.o.size();return 1;}
static F*ff(const char*p,const char*i){for(auto&f:FS)if(!strcmp(f.pkg,p)&&!strcmp(f.id,i))return&f;return 0;}
static int fo(void*,const char*p,const char*i,int k,RecompLauncherCModOption*o){F*f=ff(p,i);if(!f||k>=(int)f->o.size())return 0;auto&x=f->o[k];memset(o,0,sizeof*o);CP(o->id,x.id);CP(o->label,x.label);CP(o->description,x.desc);CP(o->value,x.val.c_str());CP(o->default_value,x.def);CP(o->group,x.grp);o->type=x.type;o->min_value=x.mn;o->max_value=x.mx;o->step=x.st;o->choice_count=x.ch.size();return 1;}
static int fch(void*,const char*p,const char*i,const char*on,int k,RecompLauncherCModChoice*c){F*f=ff(p,i);for(auto&x:f->o)if(!strcmp(x.id,on)&&k<(int)x.ch.size()){CP(c->value,x.ch[k].v);CP(c->label,x.ch[k].l);return 1;}return 0;}
static RecompLauncherCModProvider MP;
static int paused(int p){printf("[pausa %d]",p);return 1;} static int zero(void){return 0;}
static void vg(PsxHostVideoSettings*o){memset(o,0,sizeof*o);o->renderer=1;} static unsigned va(const PsxHostVideoSettings*){return 0;}
static int mset(const char*p,const char*f,const char*o,const char*v){printf("[mod_set %s.%s=%s]",f,o?o:"-",v);return 1;}
static void rb(void){} static void rx(int h){printf("[salir %d]",h);}
static void gi(RecompLauncherCGameInfo*g){g->name="Street Fighter EX2 Plus";g->mods=&MP;g->num_renderers=2;g->keybinds_path="keybinds.ini";}
static void sg(RecompLauncherCSettings*s){s->player_src[0]=1;s->player_src[1]=0;} static unsigned sa(const RecompLauncherCSettings*){return 0;}
static int sv[20]={0,2,80,0,0,0,3,0,0,1,0,1,0,0,0}; static int sget(int s,int*o){*o=sv[s];return 1;} static int sset(int s,int v){sv[s]=v;return 1;} static int sen(int){return 1;}
static int rc(void){return 13;} static int rl(int i,char*o,size_t n){snprintf(o,n,"%02d/12 21:%02d  %-8s RYU 2-1 SHADOWGEIST  1:%02d",21-i/3,59-i*4,i%3?"Versus":"Arcade",10+i);return 1;} static int rp(int i){printf("[ver %d]",i);return 1;} static void rs(char*,size_t){} static int rpl(void){return 0;} static void rst(void){}
static const PsxReplayMenu RM={rc,rl,rp,rs,rpl,rst}; static const PsxReplayMenu*rmf(void){return&RM;}
static void px(std::vector<unsigned char>&b,int W,int H,int x,int y,ImU32 c,float cov){if(x<0||y<0||x>=W||y>=H)return;float a=(c>>24)/255.f*cov;unsigned char*p=&b[(y*W+x)*3];for(int i=0;i<3;i++)p[i]=p[i]*(1-a)+((c>>(8*i))&255)*a+.5f;}
static void shot(const char*n,int W,int H){ImGui::GetIO().DisplaySize=ImVec2(W,H);ImGui::GetIO().DeltaTime=1/60.f;unsigned char*t;int a,c;ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&t,&a,&c);ImGui::NewFrame();rui_psx::ctl_tick();rui_psx::panel_draw(rui_psx::model(),W,H);rui_psx::menu_remember_spot();ImGui::Render();
 if(!n)return; std::vector<unsigned char>b(W*H*3,90);auto*dd=ImGui::GetDrawData();for(auto*l:dd->CmdLists)for(auto&cm:l->CmdBuffer)for(unsigned i=0;i+2<cm.ElemCount;i+=3){ImDrawVert v[3];for(int j=0;j<3;j++)v[j]=l->VtxBuffer[cm.VtxOffset+l->IdxBuffer[cm.IdxOffset+i+j]];
  float A=(v[1].pos.x-v[0].pos.x)*(v[2].pos.y-v[0].pos.y)-(v[2].pos.x-v[0].pos.x)*(v[1].pos.y-v[0].pos.y);if(A==0)continue;float x0=1e9,x1=-1e9,y0=1e9,y1=-1e9;for(auto&q:v){x0=fmin(x0,q.pos.x);x1=fmax(x1,q.pos.x);y0=fmin(y0,q.pos.y);y1=fmax(y1,q.pos.y);}
  for(int y=fmax(0,y0);y<=fmin(H-1,y1);y++)for(int x=fmax(0,x0);x<=fmin(W-1,x1);x++){float X=x+.5f,Y=y+.5f;float w[3];for(int j=0;j<3;j++){auto&p=v[(j+1)%3].pos;auto&q=v[(j+2)%3].pos;w[j]=((q.x-p.x)*(Y-p.y)-(X-p.x)*(q.y-p.y))/A;}if(w[0]>=0&&w[1]>=0&&w[2]>=0&&(w[0]+w[1]+w[2])>0){bool e=false;for(int j=0;j<3;j++)if(w[j]==0){auto&p=v[(j+1)%3].pos;auto&q=v[(j+2)%3].pos;float dy=(q.y-p.y)*(A>0?1:-1),dx=(q.x-p.x)*(A>0?1:-1);if(!(dy<0||(dy==0&&dx>0)))e=true;}if(e)continue;float al=0;for(int j=0;j<3;j++)al+=w[j]*(v[j].col>>24);ImU32 c=(v[0].col&0xffffff)|((ImU32)(al+.5f)<<24);px(b,W,H,x,y,c,1);}}}
 FILE*f=fopen(n,"wb");fprintf(f,"P6\n%d %d\n255\n",W,H);fwrite(b.data(),1,b.size(),f);fclose(f);}
static void where(const char*t){auto*u=rui_psx::model();rui_psx::LeftLine l[rui_psx::kMaxLeft];int n=rui_psx::menu_left(l);char pg[256];recomp_runtime_ui_page_title(u,pg,sizeof pg);printf("%-28s abierto=%d izq=%s der=%d pag=%s fila=%zu %s\n",t,u->open,rui_psx::menu_left_index()<n?l[rui_psx::menu_left_index()].name:"?",rui_psx::menu_focus_right(),pg,u->row_index,u->status_frames?u->status:"");}
static void key(SDL_Keycode k,int n=1){for(int i=0;i<n;i++){SDL_Event e;memset(&e,0,sizeof e);e.type=SDL_EVENT_KEY_DOWN;e.key.key=k;e.key.scancode=SDL_GetScancodeFromKey(k,0);rui_psx::sdl_event(&e);}}
static void pad(int b){SDL_Event e;memset(&e,0,sizeof e);e.type=SDL_EVENT_GAMEPAD_BUTTON_DOWN;e.gbutton.button=b;rui_psx::sdl_event(&e);}
int main(){MP.feature_count=fc;MP.feature_get=fg;MP.feature_option_get=fo;MP.feature_choice_get=fch;PsxMenuHost h;memset(&h,0,sizeof h);h.abi_version=PSX_MENU_ABI_VERSION;h.set_paused=paused;h.netplay_active=zero;h.video_get=vg;h.video_apply=va;h.mod_set=mset;h.reload_bindings=rb;h.request_exit=rx;h.disc_count=zero;h.disc_mounted=zero;h.launcher_game_info=gi;h.launcher_settings_get=sg;h.launcher_settings_apply=sa;h.session_get=sget;h.session_set=sset;h.session_enabled=sen;h.replay_menu=rmf;
 ImGui::CreateContext();ImGui::GetIO().IniFilename=0;auto*p=recomp_ui_psx_menu_provider();printf("attach %d\n",p->attach(p->ctx,0,0,&h));
 key(SDLK_F1);where("F1");shot("a0.ppm",1280,720);
 key(SDLK_DOWN);where("abajo");shot("a1.ppm",1280,720);key(SDLK_RIGHT);where("derecha");shot("a2.ppm",1280,720);
 key(SDLK_E,2);where("E x2");shot("a3.ppm",1280,720);key(SDLK_DOWN,4);where("abajo x4");key(SDLK_RIGHT);where("derecha (cambia)");shot("a4.ppm",1280,720);
 key(SDLK_ESCAPE);where("Esc");key(SDLK_E);key(SDLK_RIGHT);shot("a5.ppm",1280,720);where("GAME");
 key(SDLK_E);where("CONTROLS");shot("a6.ppm",1280,720);key(SDLK_RIGHT);key(SDLK_DOWN);shot("a6b.ppm",1280,720);key(SDLK_UP);key(SDLK_LEFT);where("Player 2 y vuelta");
 key(SDLK_DOWN,2);key(SDLK_RETURN);where("Change buttons");shot("a7.ppm",1280,720);key(SDLK_ESCAPE);where("sale carpeta");
 key(SDLK_DOWN);key(SDLK_RETURN);shot("a8.ppm",1280,720);where("quick remap");key(SDLK_ESCAPE);key(SDLK_DOWN);key(SDLK_RETURN);{key(SDLK_U);shot("a9.ppm",1280,720);}key(SDLK_ESCAPE);where("sale test");key(SDLK_ESCAPE);where("Esc a la izq");
 key(SDLK_E,3);key(SDLK_RIGHT);where("REPLAYS");shot("b0.ppm",1280,720);key(SDLK_DOWN);key(SDLK_RIGHT);where("pagina 2");shot("b0b.ppm",1280,720);key(SDLK_RIGHT);where("no hay 3");key(SDLK_LEFT);where("pagina 1");key(SDLK_LEFT);where("Izq en la 1 vuelve");key(SDLK_F1);where("F1 cierra");key(SDLK_F1);where("F1 reabre");
 key(SDLK_ESCAPE);key(SDLK_DOWN);where("abajo");key(SDLK_RETURN);where("restart 1");shot("b1.ppm",1280,720);key(SDLK_DOWN);where("se arrepiente");key(SDLK_UP);key(SDLK_RETURN);key(SDLK_RETURN);where("restart 2");
 pad(SDL_GAMEPAD_BUTTON_GUIDE);where("Guide abre");pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);shot("b2.ppm",1920,1080);pad(SDL_GAMEPAD_BUTTON_GUIDE);where("Guide cierra");
 /* mouse */ key(SDLK_F1);shot(0,1280,720);for(int y=150;y<560;y+=32){rui_psx::panel_mouse(200,y,0);}where("mouse sobre izq");rui_psx::panel_mouse(200,190,1);where("clic");shot(0,1280,720);rui_psx::panel_mouse(800,230,1);where("clic fila");shot("b3.ppm",1280,720);
 key(SDLK_ESCAPE,3);shot(0,640,480);key(SDLK_F1);shot("b4.ppm",640,480);key(SDLK_ESCAPE,3);key(SDLK_F1);key(SDLK_Q,2);key(SDLK_RIGHT);shot("b5.ppm",1280,720);where("ADVANCED");
 key(SDLK_ESCAPE,3);key(SDLK_F1);key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RIGHT);key(SDLK_ESCAPE);key(SDLK_Q);key(SDLK_RIGHT);for(int i=0;i<14;i++)key(SDLK_DOWN);where("VIDEO abajo");key(SDLK_RIGHT);shot("c0.ppm",1280,720);key(SDLK_ESCAPE);key(SDLK_UP);key(SDLK_UP);key(SDLK_UP);key(SDLK_UP);where("RESTART con cambios");shot("c1.ppm",1280,720);
 /* recorrido al azar */ srand(5);const SDL_Keycode K[]={SDLK_UP,SDLK_DOWN,SDLK_LEFT,SDLK_RIGHT,SDLK_RETURN,SDLK_ESCAPE,SDLK_Q,SDLK_E,SDLK_F1};freopen("/dev/null","w",stdout);for(int i=0;i<200000;i++){key(K[rand()%9]);if(i%7==0){int W=600+rand()%2000,H=400+rand()%1200;if(rui_psx::model()->open)shot(0,W,H);rui_psx::panel_mouse(rand()%W,rand()%H,rand()%3-1);}}fprintf(stderr,"azar ok\n");p->detach(p->ctx);}
