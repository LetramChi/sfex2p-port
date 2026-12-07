/* sfex_log.h - mensajes del port: a stderr y a sfex_port.log junto al exe.
 *
 * Nombre distinto del que se usa al redirigir stderr (sfex_log.txt): si
 * coinciden, los dos escriben el mismo archivo y queda vacio. stderr solo
 * llega a un archivo si el juego se abre redirigido; ademas el
 * runtime puede relanzar el proceso (menu / launcher). El archivo propio se
 * escribe con la opcion "Save log" (activa por defecto): la sesion anterior
 * queda en sfex_port.old.log. */
#ifndef SFEX_LOG_H
#define SFEX_LOG_H

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void sfex_logf(const char* fmt, ...);
void sfex_log_enable(void);   /* activacion de la opcion: crea el archivo */

#endif
