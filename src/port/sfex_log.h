/* sfex_log.h - mensajes del port: a stderr y a sfex_port.log junto al exe.
 *
 * Nombre distinto del que se usa al redirigir stderr (sfex_log.txt): si
 * coinciden, los dos escriben el mismo archivo y queda vacio. stderr solo
 * llega a un archivo si el juego se abre redirigido; ademas el
 * runtime puede relanzar el proceso (menu / launcher). El archivo propio se
 * escribe con el ajuste General "Save log (sfex_port.log)", activo por
 * defecto: la sesion anterior queda en sfex_port.old.log. */
#ifndef SFEX_LOG_H
#define SFEX_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void sfex_logf(const char* fmt, ...);
/* Lo escribe otro hilo; antes de cerrar o de un informe de fallo, esperar a que termine. */
void sfex_log_flush(void);

/* Los ultimos mensajes, para los informes de fallo: 0 es el mas nuevo. */
#define SFEX_LOG_KEPT 32        /* potencia de 2 */
const char* sfex_log_last(int back);

#ifdef __cplusplus
}
#endif

#endif
