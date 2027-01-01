/* The router asked for the port and asked again (src/net/room/router.c), against the one of router_fake.py. Linux, as root:
 * see the header of router_fake.py. */
#define SFEX_NET_BUILD "t"
#define LONG 4
#include "../../src/net/room/router.c"
int main(int c,char**v){ double t=clock_s(); NETPLACE p; router_open(27000);
 while(!router_there(&p)&&clock_s()-t<4) rests();
 printf("there %d %s port %d ip %d.%d.%d.%d lease %d\n",router_there(&p),router_says(),p.port,p.ip[0],p.ip[1],p.ip[2],p.ip[3],door->lease);
 t=clock_s(); while(clock_s()-t<atof(v[1])) rests();
 printf("renewed %d\n",router_renewed()); router_close(); t=clock_s(); while(clock_s()-t<1) rests(); 
 router_open(27000); router_close(); t=clock_s(); while(clock_s()-t<3) rests(); puts("end"); return 0;}
