/* sfex2p-port: con que tarjeta de video corre el juego en equipos con dos (sfex_card.cpp).
 * Es la preferencia por programa de Windows (Configuracion > Pantalla > Graficos): la lee el
 * sistema al abrir el programa, asi que un cambio vale desde la proxima vez que se abre. */
#ifndef SFEX_CARD_H
#define SFEX_CARD_H
#ifdef __cplusplus
extern "C" {
#endif
/* choice: "auto", "integrated" o "dedicated". 1 = habia otra cosa escrita y se cambio.
 * "auto" quita lo escrito y decide Windows. Fuera de Windows no hace nada. */
int sfex_card_set(const char* choice);
/* Abre el juego de nuevo con los mismos argumentos, espera a que cierre y devuelve con que
 * codigo; -1 = no se pudo, o este ya es el segundo. */
int sfex_card_reopen(void);
#ifdef __cplusplus
}
#endif
#endif
