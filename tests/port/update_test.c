/* The version that GitHub's answer names (src/port/sfex_update.c).
 * gcc -Isrc/port -ffunction-sections -Wl,--gc-sections -DSFEX_VERSION=\"0.1.0\" $(pkg-config --cflags sdl3) tests/port/update_test.c src/port/sfex_update.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sfex_update.h"
int main(void){ char v[16];
#define A(s) "{\"url\":\"x\",\"tag_name\":\"" s "\",\"body\":\"y\"}"
 assert(sfex_update_read(A("v0.1.1"),"0.1.0",v,16)&&!strcmp(v,"0.1.1"));
 assert(sfex_update_read("{\"tag_name\" : \"v0.10.0\"}","0.9.9",v,16));
 assert(!sfex_update_read(A("v0.1.0"),"0.1.0",v,16)); assert(!sfex_update_read(A("v0.0.9"),"0.1.0",v,16));
 assert(!sfex_update_read(A("v0.2.0-beta"),"0.1.0",v,16)); assert(!sfex_update_read(A("0.2.0"),"0.1.0",v,16)); assert(!sfex_update_read(A("v99999.1.1"),"0.1.0",v,16));
 assert(!sfex_update_read("{\"message\":\"Not Found\"}","0.1.0",v,16)); assert(!sfex_update_read("{\"tag_name\":\"v0.2","0.1.0",v,16)); assert(!sfex_update_read("\"tag_name\"","0.1.0",v,16)); assert(!sfex_update_read("","0.1.0",v,16));
 puts("update_test: OK"); return 0;}
