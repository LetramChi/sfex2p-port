/* Banco de la GPU: el codigo grafico del port (gpu.c, dibujo por software) con
 * la lista de dibujos de un savestate. build.sh lo compila, ver.py dibuja. */
#include <stdint.h>
#include <string.h>
void gpu_init(void);void gpu_write_gp0(uint32_t);void gr_vram_transfer_in(int,int,int,int,const uint16_t*);void gr_vram_transfer_out(int,int,int,int,uint16_t*);
void gpu_set_reveal_top_rows(int,int,int,int);
/* env[8]: palabras E1..E6 antes de la lista */
void t_run(const uint8_t*ram,const uint16_t*vram,uint32_t head,int buf,int rows,uint16_t*out){
 static int once;if(!once){gpu_init();once=1;}
 gpu_set_reveal_top_rows(12,252,216,rows);
 gr_vram_transfer_in(0,0,1024,512,vram);
 int y=buf*240; 
 gpu_write_gp0(0xE3000000|((y+12)<<10));gpu_write_gp0(0xE4000000|((y+227)<<10)|511);gpu_write_gp0(0xE5000000|(y<<11));gpu_write_gp0(0xE2000000);gpu_write_gp0(0xE6000000);
 gpu_write_gp0(0x02000000);gpu_write_gp0((uint32_t)(y+12)<<16);gpu_write_gp0(216u<<16|512);
 uint32_t a=head&0xffffff;int n=0;
 while(a!=0xffffff&&n++<200000){const uint32_t*w=(const uint32_t*)(ram+(a&0x1fffff));int len=w[0]>>24;for(int i=1;i<=len;i++)gpu_write_gp0(w[i]);a=w[0]&0xffffff;}
 gr_vram_transfer_out(0,y,512,240,out);}
