/* Banco de las cargas: LoadFile y la tarea del CD del juego (codigo real,
 * interpretado) con src/port/sfex_loads.c. Carga todos los archivos de la lista
 * y compara la RAM con el archivo.
 *   gcc -O2 -w -Itools/re/banco -Isrc/port -Ipsxrecomp/runtime/include \
 *       tools/re/banco/cargas.c src/port/sfex_loads.c -o cargas
 *   ./cargas <carpeta del disco extraido> <files.txt> */
#include "interp.inc"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "cpu_state.h"
#include "mod_plugins.h"
static struct CPUState cs; static const char* disc; static int frames, idle = 1, netplay, cdcalls;
static struct { char n[64]; uint32_t lba, size; } F[600]; static int nf;
static PSXModFunctionEntryCallback e_load, e_task; static PSXModFunctionReplacement r_search; static int searches;
int psx_mod_set_function_replacement(uint32_t a, PSXModFunctionReplacement f) { r_search = f; return 1; }
int psx_mod_host_write_ram(uint32_t a, const void* d, uint32_t n) { memcpy(m(a), d, n); return 1; }
static void (*vb)(void), (*act)(void);
int watch(uint32_t k, int s, uint32_t pc) { return 0; }
uint32_t psx_mod_read_word(uint32_t a) { return *(uint32_t*)m(a); } uint8_t psx_mod_read_byte(uint32_t a) { return *m(a); }
void psx_mod_write_word(uint32_t a, uint32_t v) { *(uint32_t*)m(a) = v; } void psx_mod_write_byte(uint32_t a, uint8_t v) { *m(a) = v; }
static int find(const char* p) { for (int i = 0; i < nf; i++) if (!strcmp(F[i].n, p)) return i; return -1; }
int psx_mod_disc_file_extent(const char* p, uint32_t* l, uint32_t* s) { int i = find(p); if (i < 0) return 0; *l = F[i].lba; *s = F[i].size; return 1; }
int psx_mod_read_disc_file(const char* p, void* b, uint32_t cap, uint32_t* s) { char f[300]; snprintf(f, 300, "%s/%s", disc, p); FILE* h = fopen(f, "rb"); if (!h) return 0; *s = fread(b, 1, cap, h); fclose(h); return 1; }
int psx_mod_dma_write_ram(uint32_t a, const void* d, uint32_t n, int l) { memcpy(m(a), d, n); return 1; }
static int holds; void psx_host_hold_image(int n) { holds += n > 0; }
int psx_netplay_active(void) { return netplay; } int sfex_replay_idle(void) { return idle; }
void sfex_logf(const char* f, ...) { va_list v; va_start(v, f); vprintf(f, v); va_end(v); }
int psx_mod_register_activation_plugin(const char* i, PSXModActivationCallback f) { act = f; return 1; }
int psx_mod_register_savestate_plugin(const char* i, void (*f)(void)) { return 1; }
int psx_mod_register_vblank_plugin(const char* i, PSXModVBlankCallback f) { vb = f; return 1; }
int psx_mod_register_function_entry_plugin(const char* i, uint32_t a, PSXModFunctionEntryCallback f) { if (a == 0x80145A7C) e_load = f; else e_task = f; return 1; }
static int letters;
static int nested(uint32_t f) { uint32_t s[32], h = hi, l = lo; memcpy(s, g, sizeof s); g[31] = 0x80010000; g[29] -= 0x100; int e = run(f, 0x80010000, 1000000); memcpy(g, s, sizeof s); hi = h; lo = l; return e; }
static uint32_t bcd(uint32_t v) { return v / 10 << 4 | v % 10; }
int call_hook(uint32_t to) {
    switch (to) {
    case 0x80145A7C: memcpy(cs.gpr, g, sizeof g); e_load(&cs, to); return 0;
    case 0x80144F98: memcpy(cs.gpr, g, sizeof g); e_task(&cs, to); return 0;
    case 0x80130878: frames++; if (frames > 100000) { puts("se quedo esperando"); exit(1); } vb(); if (nested(0x80144F98)) { printf("err %x %x\n", errpc, erra); exit(1); } return 1;
    case 0x801CAB38: { /* CdSearchFile(a0, "\\PL\\P00X.PAC;1") */
        memcpy(cs.gpr, g, sizeof g); if (r_search && r_search(&cs, to)) { g[2] = cs.gpr[2]; return 1; } searches++;
        char p[80]; int n = 0; const char* q = (char*)m(g[5]) + 1; for (; *q && *q != ';'; q++) p[n++] = *q == '\\' ? '/' : *q; p[n] = 0;
        int i = find(p); if (i < 0) { printf("no esta %s\n", p); exit(1); }
        uint32_t l = F[i].lba + 150, a = g[4]; *m(a) = bcd(l / 4500); *m(a + 1) = bcd(l / 75 % 60); *m(a + 2) = bcd(l % 75); *(uint32_t*)m(a + 4) = F[i].size; g[2] = 1; return 1; }
    case 0x801469E4: if (*(char*)m(g[6])) letters++; g[2] = 0; return 1; /* texto */
    case 0x8013576C: g[2] = 0; return 1;            /* AddPrim */
    case 0x801C2534: case 0x801C28A0: g[2] = 0; return 1;
    case 0x801CCD14: cdcalls++; g[2] = 1; return 1; /* CdControl */
    case 0x801CCBB8: g[2] = 2; return 1;            /* CdSync: listo */
    case 0x801CD6B8: { /* CdRead: queda leido; CdReadSync da 0 */
        for (int i = 0; i < nf; i++) { uint32_t l = F[i].lba + 150; if (*m(0x801E4D50) == bcd(l / 4500) && *m(0x801E4D51) == bcd(l / 75 % 60) && *m(0x801E4D52) == bcd(l % 75)) { uint32_t s; psx_mod_read_disc_file(F[i].n, m(g[5]), F[i].size, &s); } } g[2] = 1; return 1; }
    case 0x801CD854: case 0x801C99D8: case 0x801C0F18: case 0x80145750: case 0x801456C4: g[2] = 0; return 1; }
    return 0; }
static uint32_t load(const char* n, uint32_t dst) { strcpy((char*)m(0x80011000), n); memset(g, 0, sizeof g); g[4] = 0x80011000; g[5] = dst; g[29] = 0x801FF000; g[31] = 0x80010000; memcpy(cs.gpr, g, sizeof g); e_load(&cs, 0x80145A7C); int e = run(0x80145A7C, 0x80010000, 60000000); if (e) { printf("err %d %x %x\n", e, errpc, erra); exit(1); } return g[2]; }
void sfex_loads_register(void);
int main(int c, char** v) {
    disc = v[1]; R = calloc(1, 0x800000); char f[300], line[400]; snprintf(f, 300, "%s/SLUS_011.05", disc); FILE* h = fopen(f, "rb"); fseek(h, 0x800, 0); fread(R + 0x130000, 1, 0xB5000, h); fclose(h);
    h = fopen(v[2], "r"); fgets(line, 400, h); while (fgets(line, 400, h)) if (sscanf(line, "%63s %u %u", F[nf].n, &F[nf].lba, &F[nf].size) == 3 && strncmp(F[nf].n, "SLUS", 4)) nf++; fclose(h);
    sfex_loads_register(); act();
    static uint8_t buf[0x200000]; const char* names[] = { "directo", "directo, con musica sonando", "grabando (lector)", "en red (lector)" };
    for (int mode = 0; mode < 4; mode++) { idle = mode != 2; netplay = mode == 3; int bad = 0, n = 0, fr = 0; cdcalls = 0;
        for (int i = 0; i < nf; i++) { uint32_t s; if (F[i].size > 0x100000 || !psx_mod_read_disc_file(F[i].n, buf, sizeof buf, &s) || s != F[i].size) continue;
            memset(R + 0x20000, 0xEE, 0x100000); if (mode == 1) { *(uint32_t*)m(0x801D0E2C) = 9; *(uint32_t*)m(0x801E4D70) = 0x80; }
            frames = 0; uint32_t r = load(F[i].n, 0x80020000); n++; fr += frames;
            if (r != s || memcmp(buf, R + 0x20000, s) || *(uint32_t*)m(0x801D0E2C) || *m(0x80020000 + (s + 2047) / 2048 * 2048) != 0xEE) bad++; }
        printf("%-30s %d archivos, %d mal, %.1f cuadros por archivo, %d ordenes al CD; aviso '%s'\n", names[mode], n, bad, (double)fr / n, cdcalls, (char*)m(0x801D0464)); }
    /* La tabla de archivos del arranque, con el lector y con el port. */
    for (int i = 0; i < 5; i++) { sprintf(F[nf].n, "STR/M%02d.XA", i); F[nf].lba = 90000 + i * 7000; F[nf++].size = 12345678 + i; }
    { static uint8_t t[2][0x600]; PSXModFunctionReplacement keep = r_search; idle = 1; netplay = 0;
      for (int k = 0; k < 2; k++) { r_search = k ? keep : 0; searches = 0; g[29] = 0x801FF000; for (int i = 0; i < 116; i++) memset(m(0x801DD7B8 + i * 12 + 4), 0, 8);
        if (nested(0x801455D8)) { printf("err %x %x\n", errpc, erra); return 1; } memcpy(t[k], m(0x801DD7B8), 0x600); printf("arranque %s: %d busquedas en el lector\n", k ? "con la opcion" : "original", searches); }
      printf("tabla de archivos: %s\n", memcmp(t[0], t[1], 0x600) ? "DISTINTA" : "igual"); }
    /* El aviso: textos con letras y color del recuadro, antes y despues. */
    fseek(h = fopen(f, "rb"), 0x800, 0); fread(R + 0x130000, 1, 0xB5000, h); fclose(h); idle = 1; netplay = 0;
    g[29] = 0x801FF000; nested(0x80132028);
    for (int after = 0; after < 2; after++) { if (after) vb(); letters = 0;
        for (int kind = 1; kind < 7; kind++) { *m(0x801F4F18) = 0; *m(0x801F4F07) = kind; for (int i = 0; i < 120; i++) { if (!i) *m(0x801F4F18) = kind; if (nested(0x801320B0)) { printf("err %x %x\n", errpc, erra); return 1; } } }
        printf("aviso %s: %d textos dibujados, recuadro %08x %08x\n", after ? "con la opcion" : "original", letters, *(uint32_t*)m(0x801E4C74), *(uint32_t*)m(0x801E4C84)); }
    return 0; }
