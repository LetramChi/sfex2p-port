/* Pasa por sfex_sound.c lo que el juego le pidio al sonido (grabado con sus tiempos
 * desde un build con spu.c original) y compara cada muestra y cada lectura.
 *   cc -O2 -DPSX_MAX_PLAYERS=2 -Isrc/port -Ipsxrecomp/runtime/include \
 *      tools/prueba/sonido/comparar.c src/port/sfex_sound.c -o comparar && ./comparar x   (x.log, x.pcm)
 * Registros del .log: u64 ciclo, u8 tipo, u32 a, u32 b y datos. */
#include "spu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t s_now;
uint64_t psx_get_cycle_count(void) { return s_now; }
void sfex_logf(const char* format, ...) { fputs(format, stderr); }

int main(int argc, char** argv)
{
    static uint8_t data[2000000];
    static int16_t got[16384 * 2], want[16384 * 2];
    int bad_all = 0;
    for (int k = 1; k < argc; k++) {
        char name[512];
        snprintf(name, sizeof(name), "%s.log", argv[k]);
        FILE* log = fopen(name, "rb");
        snprintf(name, sizeof(name), "%s.pcm", argv[k]);
        FILE* pcm = fopen(name, "rb");
        if (!log || !pcm) { fprintf(stderr, "falta %s\n", name); return 2; }
        uint64_t total = 0, bad = 0, reads = 0, bad_reads = 0, loud = 0, first = 0;
        uint8_t op;
        uint32_t a, b;
        s_now = 0;
        spu_init();
        while (fread(&s_now, 8, 1, log) == 1 && fread(&op, 1, 1, log) == 1 &&
               fread(&a, 4, 1, log) == 1 && fread(&b, 4, 1, log) == 1) {
            const uint32_t extra = op == 'S' ? a + 524288u : op == 'p' ? a * 4u : 0;
            if (extra && fread(data, 1, extra, log) != extra) break;
            switch (op) {
            case 'i': spu_init(); break;
            case 'x': spu_cd_audio_reset(); break;
            case 'w': spu_write(a, b); break;
            case 'd': spu_dma_write(a); break;
            case 'e': spu_dma_read(); break;
            case 'p': spu_cd_audio_push((int16_t*)data, (int)a); break;
            case 'S': {     /* se grabo con muestras pendientes: van desde el ciclo anterior */
                const uint64_t now = s_now;
                uint32_t owed;
                memcpy(&owed, data + a - 4u, 4);
                memset(data + a - 4u, 0, 4);
                s_now -= owed;
                if (!spu_snapshot_read(data, a)) printf("no abre un estado de %u bytes\n", a);
                memcpy(spu_get_ram_ptr(), data + a, 524288u);
                s_now = now;
                break;
            }
            case 'r': reads++; if ((spu_read(a) & 0xFFFFu) != (b & 0xFFFFu)) bad_reads++; break;
            }
            spu_catch_up();
            for (uint32_t n; (n = spu_output_pop(got, 16384)) != 0;) {
                if (fread(want, 4, n, pcm) != n) break;
                for (uint32_t i = 0; i < n * 2u; i++) {
                    if (want[i]) loud++;
                    if (got[i] != want[i] && !bad++) first = total + i / 2u;
                }
                total += n;
            }
        }
        printf("%s: %.0f s, %llu muestras con sonido, %llu distintas (primera %llu); "
               "%llu lecturas, %llu distintas\n", argv[k], total / 44100.0, (unsigned long long)loud,
               (unsigned long long)bad, (unsigned long long)first, (unsigned long long)reads,
               (unsigned long long)bad_reads);
        bad_all |= bad || bad_reads;
        fclose(log);
        fclose(pcm);
    }
    return bad_all;
}
