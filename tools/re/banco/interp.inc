#include <stdint.h>
#include <string.h>
/* R3000 minimo para probar los overlays: cop2 = registros sin calculo */
uint8_t *R; uint8_t S[0x1000]; uint32_t g[32],hi,lo; uint32_t c2[64];
uint32_t base_,maxw,errpc,erra; int nw; uint32_t rlo,rhi,nread;
static uint8_t IO[0x2010];
int watch(uint32_t k,int sz,uint32_t pc);
static uint8_t* m(uint32_t a){uint32_t p=a&0x1fffffff; if(p<0x800000)return R+(p&0x1fffff); if(p>=0x1f800000&&p<0x1f801000)return S+(p&0xfff); if(p>=0x1f801000&&p<0x1f803000){if(p==0x1f801814)*(uint32_t*)(IO+0x1814)=0x5c000000;if((p&~3u)==0x1f8010a8)*(uint32_t*)(IO+0x10a8)=0;return IO+(p&0x1fff);} erra=a; return 0;}
unsigned long long unk;

#define D(n) c2[n]
#define K(n) c2[32+(n)]
static int64_t mac[4]; static int32_t cl(int64_t v,int32_t a,int32_t b){return v<a?a:v>b?b:v;}
static int16_t lo16(uint32_t v){return (int16_t)v;} static int16_t hi16(uint32_t v){return (int16_t)(v>>16);}
static void mat(int b,int16_t m[9]){m[0]=lo16(K(b));m[1]=hi16(K(b));m[2]=lo16(K(b+1));m[3]=hi16(K(b+1));m[4]=lo16(K(b+2));m[5]=hi16(K(b+2));m[6]=lo16(K(b+3));m[7]=hi16(K(b+3));m[8]=lo16(K(b+4));}
static void setir(int sf,int lm){for(int i=1;i<4;i++){mac[i]>>=sf?12:0;D(24+i)=(uint32_t)mac[i];D(8+i)=(uint32_t)cl(mac[i],lm?0:-32768,32767);}}
static void mul(int b,int tb,int32_t x,int32_t y,int32_t z,int sf,int lm){int16_t m[9];mat(b,m);for(int i=0;i<3;i++)mac[i+1]=(tb>=0?((int64_t)(int32_t)K(tb+i)<<12):0)+(int64_t)m[i*3]*x+(int64_t)m[i*3+1]*y+(int64_t)m[i*3+2]*z;setir(sf,lm);}
static void rtp(int v,int sf,int lm){int16_t x=lo16(D(v*2)),y=hi16(D(v*2)),z=lo16(D(v*2+1));mul(0,5,x,y,z,sf,lm);
 int32_t sz=cl(sf?mac[3]:mac[3]>>12,0,65535);D(16)=D(17);D(17)=D(18);D(18)=D(19);D(19)=sz;
 uint32_t h=K(26)&0xffff;int64_t q=(sz*2>(int)h&&sz)?((((int64_t)h*0x20000/sz)+1)/2):0x1ffff;if(q>0x1ffff)q=0x1ffff;
 int64_t sx=((int64_t)(int32_t)K(24)+(int64_t)(int32_t)D(9)*q)>>16,sy=((int64_t)(int32_t)K(25)+(int64_t)(int32_t)D(10)*q)>>16;
 D(12)=D(13);D(13)=D(14);D(14)=(uint16_t)cl(sx,-1024,1023)|(uint32_t)cl(sy,-1024,1023)<<16;D(15)=D(14);}
static void pushc(void){uint32_t r=cl((int32_t)D(25)>>4,0,255),g_=cl((int32_t)D(26)>>4,0,255),b=cl((int32_t)D(27)>>4,0,255);D(20)=D(21);D(21)=D(22);D(22)=r|g_<<8|b<<16|(D(6)&0xff000000);}
static void ncc(int v,int sf,int lm){mul(8,-1,lo16(D(v*2)),hi16(D(v*2)),lo16(D(v*2+1)),sf,lm);
 mul(16,13,(int32_t)D(9),(int32_t)D(10),(int32_t)D(11),sf,lm);
 for(int i=0;i<3;i++)mac[i+1]=(int64_t)((D(6)>>(8*i)&255)<<4)*(int32_t)D(9+i);setir(sf,lm);pushc();}
static void gteop(uint32_t i){int sf=i>>19&1,lm=i>>10&1;switch(i&63){
 case 1:rtp(0,sf,lm);break;case 0x30:rtp(0,sf,lm);rtp(1,sf,lm);rtp(2,sf,lm);break;
 case 6:{int64_t x0=lo16(D(12)),y0=hi16(D(12)),x1=lo16(D(13)),y1=hi16(D(13)),x2=lo16(D(14)),y2=hi16(D(14));D(24)=(uint32_t)(x0*y1+x1*y2+x2*y0-x0*y2-x1*y0-x2*y1);}break;
 case 0x2d:{int64_t t=(int64_t)lo16(K(29))*(D(17)+D(18)+D(19));D(24)=t;D(7)=cl(t>>12,0,65535);}break;
 case 0x2e:{int64_t t=(int64_t)lo16(K(30))*((uint64_t)D(16)+D(17)+D(18)+D(19));D(24)=t;D(7)=cl(t>>12,0,65535);}break;
 case 0x1b:ncc(0,sf,lm);break;case 0x3f:ncc(0,sf,lm);ncc(1,sf,lm);ncc(2,sf,lm);break;
 case 0x12:{int mx=i>>17&3,v=i>>15&3,cv=i>>13&3;int32_t x,y,z;if(v==3){x=lo16(D(9));y=lo16(D(10));z=lo16(D(11));}else{x=lo16(D(v*2));y=hi16(D(v*2));z=lo16(D(v*2+1));}
   mul(mx*8,cv==0?5:cv==1?13:cv==2?21:-1,x,y,z,sf,lm);}break;
 case 0x28:mac[1]=(int64_t)(int32_t)D(9)*(int32_t)D(9);mac[2]=(int64_t)(int32_t)D(10)*(int32_t)D(10);mac[3]=(int64_t)(int32_t)D(11)*(int32_t)D(11);setir(sf,lm);break;
 case 0x0c:{int64_t d1=lo16(K(0)),d2=lo16(K(2)),d3=lo16(K(4)),a=(int32_t)D(9),b=(int32_t)D(10),c=(int32_t)D(11);mac[1]=c*d2-b*d3;mac[2]=a*d3-c*d1;mac[3]=b*d1-a*d2;setir(sf,lm);}break;
 case 0x3d:for(int j=0;j<3;j++)mac[j+1]=(int64_t)(int16_t)D(8)*(int32_t)D(9+j);setir(sf,lm);pushc();break;
 default:unk|=1ull<<(i&63);}}
static void wd(int n,uint32_t v){switch(n){case 1:case 3:case 5:case 8:case 9:case 10:case 11:D(n)=(uint32_t)(int32_t)(int16_t)v;break;case 7:case 16:case 17:case 18:case 19:D(n)=v&0xffff;break;case 30:{D(30)=v;uint32_t t=(v&0x80000000u)?~v:v;int n=0;while(n<32&&!(t&0x80000000u)){t<<=1;n++;}D(31)=n;}break;case 28:D(9)=(v&31)<<7;D(10)=(v>>5&31)<<7;D(11)=(v>>10&31)<<7;break;case 15:D(12)=D(13);D(13)=D(14);D(14)=v;break;default:D(n)=v;}}

int call_hook(uint32_t to);
long total;
int run(uint32_t pc,uint32_t ret,long max){
 uint32_t np=pc+4; int CALL=0,call2=0;
 if(call_hook(pc))return 0;
 for(long n=0;n<max;n++){ total++;
  if(pc==ret)return 0;
  errpc=pc; uint8_t*ip=m(pc); if(!ip||pc&3)return 1; uint32_t i=*(uint32_t*)ip; uint32_t nn=np+4;
  uint32_t op=i>>26,rs=i>>21&31,rt=i>>16&31,rd=i>>11&31,sh=i>>6&31; int32_t im=(int16_t)i; uint32_t u=i&0xffff,A=g[rs],B=g[rt],ea=A+im; uint8_t*p;
  #define BR(c) if(c)nn=np+(im<<2)
  #define RD if(!(p=m(ea)))return 2; if((ea&0x1fffffff)>=rlo&&(ea&0x1fffffff)<rhi)nread++;
  #define WR(sz) if(!(p=m(ea)))return 3; {uint32_t k=ea&0x1fffffff; if(k>=base_&&k<base_+0x8000&&k+sz>maxw)maxw=k+sz; if(watch(k,sz,pc))return 11;}
  switch(op){
  case 0: switch(i&63){
   case 0:g[rd]=B<<sh;break;case 2:g[rd]=B>>sh;break;case 3:g[rd]=(int32_t)B>>sh;break;
   case 4:g[rd]=B<<(A&31);break;case 6:g[rd]=B>>(A&31);break;case 7:g[rd]=(int32_t)B>>(A&31);break;
   case 8:nn=A;break;case 9:g[rd]=np+4;nn=A;CALL=1;break;case 12:break;case 13:return 5;
   case 16:g[rd]=hi;break;case 17:hi=A;break;case 18:g[rd]=lo;break;case 19:lo=A;break;
   case 24:{int64_t r=(int64_t)(int32_t)A*(int32_t)B;lo=r;hi=r>>32;}break;case 25:{uint64_t r=(uint64_t)A*B;lo=r;hi=r>>32;}break;
   case 26:if(B&&!(A==0x80000000&&B==~0u)){lo=(int32_t)A/(int32_t)B;hi=(int32_t)A%(int32_t)B;}else{lo=0;hi=A;}break;case 27:if(B){lo=A/B;hi=A%B;}break;
   case 32:case 33:g[rd]=A+B;break;case 34:case 35:g[rd]=A-B;break;case 36:g[rd]=A&B;break;case 37:g[rd]=A|B;break;case 38:g[rd]=A^B;break;case 39:g[rd]=~(A|B);break;
   case 42:g[rd]=(int32_t)A<(int32_t)B;break;case 43:g[rd]=A<B;break;default:return 6;}break;
  case 1:{int c=(rt&1)?(int32_t)A>=0:(int32_t)A<0; if((rt&0x1e)==0x10)g[31]=np+4; BR(c);}break;
  case 2:nn=(np&0xf0000000)|((i&0x3ffffff)<<2);break;case 3:g[31]=np+4;nn=(np&0xf0000000)|((i&0x3ffffff)<<2);CALL=1;break;
  case 4:BR(A==B);break;case 5:BR(A!=B);break;case 6:BR((int32_t)A<=0);break;case 7:BR((int32_t)A>0);break;
  case 8:case 9:g[rt]=A+im;break;case 10:g[rt]=(int32_t)A<im;break;case 11:g[rt]=A<(uint32_t)im;break;
  case 12:g[rt]=A&u;break;case 13:g[rt]=A|u;break;case 14:g[rt]=A^u;break;case 15:g[rt]=u<<16;break;
  case 16:break;
  case 18:if(i&0x2000000)gteop(i);else{if(rs==0)g[rt]=c2[rd];else if(rs==2)g[rt]=c2[32+rd];else if(rs==4)wd(rd,B);else if(rs==6)c2[32+rd]=B;}break;
  case 32:RD g[rt]=(int8_t)*p;break;case 33:RD g[rt]=*(int16_t*)p;break;case 35:RD g[rt]=*(uint32_t*)p;break;
  case 36:RD g[rt]=*p;break;case 37:RD g[rt]=*(uint16_t*)p;break;
  case 34:{uint32_t s=ea&3;ea&=~3u;RD uint32_t w=*(uint32_t*)p;g[rt]=s==3?w:(B&(0xffffffu>>(s*8)))|(w<<(24-s*8));}break;
  case 38:{uint32_t s=ea&3;ea&=~3u;RD uint32_t w=*(uint32_t*)p;g[rt]=s==0?w:(B&(0xffffff00u<<(24-s*8)))|(w>>(s*8));}break;
  case 40:WR(1)*p=B;break;case 41:WR(2)*(uint16_t*)p=B;break;case 43:WR(4)*(uint32_t*)p=B;break;
  case 42:{uint32_t s=ea&3;ea&=~3u;WR(4)uint32_t w=*(uint32_t*)p;*(uint32_t*)p=s==3?B:(w&(0xffffff00u<<(s*8)))|(B>>(24-s*8));}break;
  case 46:{uint32_t s=ea&3;ea&=~3u;WR(4)uint32_t w=*(uint32_t*)p;*(uint32_t*)p=s==0?B:(w&(0xffffffu>>(24-s*8)))|(B<<(s*8));}break;
  case 50:RD wd(rt,*(uint32_t*)p);break;case 58:WR(4)*(uint32_t*)p=c2[rt];break;
  default:return 7;}
  g[0]=0;pc=np;np=nn; if(call2){call2=0; if(call_hook(pc)){pc=g[31];np=pc+4;}} else if(CALL){call2=1;} CALL=0;}
 return 9;}
