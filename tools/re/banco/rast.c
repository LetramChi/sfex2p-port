#include <stdint.h>
/* triangles with a 4/8-bit texture, 1x, for checking */
static uint16_t *V; uint32_t npoly;
static int texel(int u,int v,uint32_t tp,uint32_t cl){int tx=(tp&15)*64,ty=((tp>>4)&1)*256+((tp>>11)&1)*512,m=tp>>7&3;int cx=(cl&63)*16,cy=cl>>6&1023;
 if(m==0){int w=V[(ty+v)*1024+((tx+(u>>2))&1023)];return V[cy*1024+cx+((w>>((u&3)*4))&15)];}
 if(m==1){int w=V[(ty+v)*1024+((tx+(u>>1))&1023)];return V[cy*1024+cx+((w>>((u&1)*8))&255)];}
 return V[(ty+v)*1024+((tx+u)&1023)];}
typedef struct{int x,y,u,v,r,g,b;}P;
static void tri(uint8_t*o,int W,int H,int ox,int oy,P a,P b,P c,int tex,uint32_t tp,uint32_t cl){
 long A=(long)(b.x-a.x)*(c.y-a.y)-(long)(c.x-a.x)*(b.y-a.y);if(!A)return;
 int x0=a.x,x1=a.x,y0=a.y,y1=a.y;
 #define M(p) if(p.x<x0)x0=p.x;if(p.x>x1)x1=p.x;if(p.y<y0)y0=p.y;if(p.y>y1)y1=p.y;
 M(b)M(c) if(x1-x0>1023||y1-y0>511)return; npoly++;
 for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){int X=x+ox,Y=y+oy;if(X<0||Y<0||X>=W||Y>=H)continue;
  double w1=((double)(x-a.x)*(c.y-a.y)-(double)(c.x-a.x)*(y-a.y))/A,w2=((double)(b.x-a.x)*(y-a.y)-(double)(x-a.x)*(b.y-a.y))/A,w0=1-w1-w2;
  if(w0<-1e-9||w1<-1e-9||w2<-1e-9)continue;
  #define I(f) (w0*a.f+w1*b.f+w2*c.f)
  int r=I(r),g=I(g),bb=I(b);uint8_t*q=o+(Y*W+X)*3;
  if(tex){int t=texel((int)I(u)&255,(int)I(v)&255,tp,cl);if(!t)continue;r=((t&31)<<3)*r>>7;g=((t>>5&31)<<3)*g>>7;bb=((t>>10&31)<<3)*bb>>7;}
  q[0]=r>255?255:r;q[1]=g>255?255:g;q[2]=bb>255?255:bb;}}
int walk(uint8_t*ram,uint16_t*vram,uint32_t head,uint8_t*o,int W,int H,int ox,int oy){V=vram;npoly=0;int n=0;uint32_t a=head&0xffffff;
 while(a!=0xffffff&&n<200000){n++;uint32_t*w=(uint32_t*)(ram+(a&0x1fffff));int len=w[0]>>24;uint32_t c=len?w[1]>>24:0;
  if(len&&c>=0x20&&c<0x40){int g=c>>4&1,q=c>>3&1,t=c>>2&1,nv=q?4:3,k=1;P p[4];uint32_t cl=0,tp=0;uint32_t col=w[1];
   for(int i=0;i<nv;i++){if(i==0||g)col=w[k++];p[i].r=col&255;p[i].g=col>>8&255;p[i].b=col>>16&255;p[i].x=(int16_t)w[k];p[i].y=(int16_t)(w[k]>>16);k++;
    if(t){p[i].u=w[k]&255;p[i].v=w[k]>>8&255;if(i==0)cl=w[k]>>16;if(i==1)tp=w[k]>>16;k++;}}
   tri(o,W,H,ox,oy,p[0],p[1],p[2],t,tp,cl);if(q)tri(o,W,H,ox,oy,p[1],p[3],p[2],t,tp,cl);}
  a=w[0]&0xffffff;}
 return n;}
