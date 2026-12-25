/* sfex2p-port: informes de fallo.
 *
 * Mientras todo va bien no se escribe nada en el disco. Junto al ejecutable quedan:
 *   sfex_crash.txt    el juego se cayo o se detuvo por un error interno
 *   sfex_freeze.txt   dejo de avanzar por varios segundos. Si despues sigue solo,
 *                     el archivo se borra y queda una linea en sfex_port.log
 * El motivo de un cierre normal va a sfex_port.log. */
#ifndef SFEX_CRASH_H
#define SFEX_CRASH_H

#ifdef __cplusplus
extern "C" {
#endif

void sfex_crash_install(void);            /* al empezar main(), desde el hilo principal */
void sfex_crash_watch(void);              /* empieza a vigilar que el juego avance */
void sfex_crash_pause(int paused);        /* menus y pausas: el juego se detiene a proposito */
void sfex_closing(const char* why);       /* antes de cada salida */

/* Error interno sin arreglo: deja el informe y cierra. */
void psx_fatal_halt(const char* reason);

#ifdef __cplusplus
}
#endif
#endif
