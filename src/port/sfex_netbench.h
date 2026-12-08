#ifndef SFEX_NETBENCH_H
#define SFEX_NETBENCH_H

/* Prueba de factibilidad del rollback: con SFEX_NET_BENCH=1 instala los
 * ganchos del runtime (patch psxrecomp 0012) y mide simulacion, guardado y
 * carga por cuadro en sfex_port.log. */
#ifdef __cplusplus
extern "C" {
#endif

void sfex_netbench_install(void);

#ifdef __cplusplus
}
#endif

#endif
