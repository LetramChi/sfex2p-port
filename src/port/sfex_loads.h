/* sfex2p-port: buscar archivos sin recorrer el disco y ocultar los avisos de
 * carga del juego (sfex_loads.c). */
#ifndef SFEX_LOADS_H
#define SFEX_LOADS_H

void sfex_loads_register(void);
void sfex_loads_clean(void);      /* borra los avisos; la llama sfex_cd.c */

#endif
