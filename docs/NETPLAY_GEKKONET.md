# Netplay con GekkoNet

> **Estado (26 dic 2026):** el rollback del juego ya funciona y se mide; falta conectarlo con
> GekkoNet. Todavia no hay partidas en red.

## Por que GekkoNet y no recomp-net

psxrecomp trae su propio netplay (recomp-net + lobby). Este port usa
GekkoNet para reutilizar lo hecho en el port de KOF XI: codigos de partida
con el worker de Cloudflare, conexion directa sin VPN, modo arcade estilo
Fightcade, delay ajustable en partida, espectadores y repeticiones.
`PSX_NETPLAY` queda apagado; GekkoNet se activa con `SFEX_GEKKONET=ON`.

## Como encaja

GekkoNet entrega por cada update una lista de eventos:

```
[Load f] [Advance f] [Save f+1] [Advance f+1] ... [Advance live]
```

El juego es codigo nativo que corre solo hasta el siguiente
vblank. Por eso `sfex_net_frame()` (src/net/sfex_gekko.c):

1. Si la cola esta vacia: atiende la red, lee el control local, se lo da a
   GekkoNet y encola los eventos del update.
2. Consume eventos en orden: `Save` serializa el estado, `Load` pide
   restaurarlo, y al llegar a un `Advance` fija los botones de ambos
   jugadores y devuelve 1 para que corra ese cuadro.
3. En el siguiente vblank sigue con la misma cola.

Un `Load` se aplica en el siguiente borde seguro y el runtime vuelve a
despachar desde el PC guardado; los botones fijados viven en el host, asi
que sobreviven a la restauracion.

## Prueba del adaptador (ya pasa)

`tests/net/fake_bridge_test.c` reemplaza el runtime por un juego
determinista diminuto con el mismo contrato. Dos procesos por UDP local, con
botones distintos y ritmo distinto:

```bash
G=third_party/GekkoNet/GekkoLib
cmake -S $G -B /tmp/gk -G Ninja && cmake --build /tmp/gk
gcc -O2 -DGEKKONET_STATIC -I$G/include tests/net/fake_bridge_test.c \
    src/net/sfex_gekko.c /tmp/gk/libGekkoNet_STATIC.a -lstdc++ -lpthread -o /tmp/fbt
/tmp/fbt host 7001 127.0.0.1:7002 1200 & /tmp/fbt guest 7002 127.0.0.1:7001 1200
```

Resultado (5 dic 2026, 3 corridas): el hash del estado en un cuadro
confirmado coincide en los dos procesos, con unos 400 rollbacks por corrida
en el anfitrion y sin desync.

## Volver atras y jugar de nuevo (hecho, 26 dic 2026)

`src/port/sfex_rollback.c`, ya con el port nativo:

- **Guardar** en el primer punto entre dos bloques de codigo de cada cuadro. La memoria del
  juego, la de sonido y las texturas y paletas van en paginas de 4 KB y solo se copian las que
  cambiaron (unas 50 por cuadro en pelea); procesador, relojes y chips son ~17 KB y van enteros.
- **Volver** repone solo las paginas distintas y los botones de ese cuadro (el juego los lee
  despues del punto de guardado).
- **Jugar de nuevo**: sin imagen, sonido, paneles, avisos ni guardado automatico. Lo del port que
  escribe en la memoria del juego (todo desbloqueado, retadores secretos, clones, escenarios y
  voces japonesas) si se repite. Las dos pantallas de la memoria de video no se guardan: el juego
  las dibuja enteras en cada cuadro.
- **Paletas**: en plena pelea el juego las copia y las oscurece dibujando encima. Se sigue todo
  eso aparte y al terminar se sube a la tarjeta lo que quedo distinto.

### La prueba

```
Street_Fighter_EX2_Plus --no-launcher --replay pelea.psxrpl --rollback-test 7
Street_Fighter_EX2_Plus --no-launcher --replay pelea.psxrpl --rollback-stress 3
```

- `--rollback-test N`: cada tanto vuelve N cuadros, los juega con botones al azar, vuelve otra
  vez y los juega con los de antes; compara cada cuadro byte por byte y dice que difiere.
- `--rollback-stress N`: vuelve N cuadros en todos los cuadros, a velocidad normal.

Al terminar la repeticion se cierra y agrega el resultado a `rollback-result.txt`.
`tools/rollback-test.bat`, copiado junto al ejecutable, corre las cinco pruebas.

### Resultados

PC de desarrollo (2 nucleos, sin tarjeta de video, dibujo por CPU), tres peleas:

| | |
|---|---|
| Diferencias al volver 7 cuadros | 0 (memoria, chips, sonido y repeticion) |
| Imagen con y sin rollback 3 en todos los cuadros | igual en los 6 cuadros comparados, OpenGL y Software |
| Guardar / volver | 0,17-0,20 ms / 0,31-0,36 ms |
| Re-simular un cuadro, con su guardado | 1,3 ms |
| Volver 7 cuadros completos | 9,2 ms |

Antes (psxrecomp, dic 2026): guardar 3,3-3,5 ms y 6-9 ms por cuadro re-simulado.

PC de Pablo, la misma pelea de Arcade (8.834 cuadros, OpenGL 4x). Trabajo por cuadro, de 16,7 ms:

| Rollback en todos los cuadros | LC-LAPTOP (Ryzen, RTX 3070 Ti) | MAXI-NTBK (Ryzen, RTX 3060) | MAXI-NTBK, desde pendrive |
|---|---|---|---|
| 1 | 3,9 ms | 6,1 ms | 8,3 ms |
| 3 | 5,8 ms | 6,9 ms | 9,6 ms |
| 5 | 8,2 ms | 8,6 ms | 11,6 ms |
| 7 | 10,6 ms | 11,1 ms | 13,9 ms |

- 0 diferencias en las 15 corridas.
- La corrida lenta fue con el juego en un pendrive USB (D:): quedo en ~52 fps aunque el trabajo
  cabia, y el juego base costo el triple. En una de las dos corridas el equipo partio con bateria;
  el informe ahora anota bateria, pausas y esperas al disco.
- En MAXI-NTBK hubo pausas sueltas de 0,5 a 5,5 s. No son del rollback (volver y repetir no pasa
  de 122 ms). La musica y los archivos se leian del disco durante la pelea: ahora se lee todo por adelantado.
- Acer (LAPTOP-VALELUZ, i5-1135G7, Iris Xe, desde USB, con corriente): 6,8 / 10,2 / 13,4 / 16,4 ms
  con rollback 1 / 3 / 5 / 7, y 0 diferencias. El disco ya no frena (max 6,8 ms). Con resolucion
  interna 2x da lo mismo que con 4x: no es la tarjeta. El promedio de 18,7 ms engana: ~70 de 8.834
  cuadros pasan de 20 ms, y ~55 pausas de unos 320 ms cada una lo suben.
- **Pausas desde USB.** En Windows el registro se escribia letra por letra (2.175 escrituras para 33
  lineas); ahora lo escribe otro hilo, en bloques (19). Y el .exe (70 MB de codigo) se leia recien
  al usarse: ahora se lee entero al abrir. No eran esas: LC-LAPTOP desde
  el mismo tipo de pendrive da lo mismo (desde C: va limpio), con pausas de ~330 ms cada ~144 cuadros
  y siempre en el cuadro en vivo. No hay lecturas ni escrituras del juego en ese momento, tampoco con
  progreso guardado. Sospecha: Windows suelta el codigo del .exe y lo vuelve a traer del pendrive. El
  .exe sale marcado para copiarse entero a memoria desde un medio extraible (tools/run_from_memory.py),
  y el informe agrega las paginas traidas en cada pausa y en que codigo estaba el juego. Por confirmar.

### Escenarios

`--rollback-stage N` (1 a 19, orden de Director), sin `--replay`: espera la demo del titulo
(Dhalsim contra Blanka), pone ese escenario, mide 1.500 cuadros y cierra.

- 0 diferencias en los 19.
- Dibujos por cuadro: de 814 (9 y 19) a 874 (15). Le siguen 16 (864), 12 y 18 (855).
- El tiempo de re-simular cambia mas entre dos corridas del mismo escenario (14: 1,21 y 1,65 ms)
  que entre escenarios: pesan mas los personajes y los supers.

## Lo que hay que cuidar al conectar la red

- GekkoNet: subir el delay local en plena partida pierde botones (visto en KOF XI; el arreglo
  son 2 lineas en `GekkoLib/src/input.cpp`). Revisar nuestra copia.
- Los dos parten del mismo estado, el mismo disco y la misma build, con las mismas opciones de
  las que escriben en la memoria del juego.
- Las cargas de disco avanzan por cuadros del juego y no por reloj; probar con carga rapida.

## Inicio de una partida online (idea acordada, 10 dic 2026)

Con rollback los dos juegos deben partir del mismo estado exacto. Plan:

1. La primera vez que el juego llega a MODE SELECT, el port guarda ese
   estado por su cuenta (uno por build, en `saves/netplay/`). No se incluye
   un estado fijo en el paquete: los savestates dependen de la build.
2. Al conectarse, el anfitrion carga ese estado y se lo envia al invitado
   (~2 MB). Los dos parten en MODE SELECT en el mismo cuadro y desde ahi
   corre GekkoNet.
3. Roles: anfitrion = P1 (maneja MODE SELECT y los menus), invitado = P2
   (elige personaje en VERSUS y pelea). Si el juego deja que P2 mueva
   MODE SELECT, se filtran sus botones fuera de la seleccion y la pelea.
4. Mismos requisitos que las repeticiones: la misma build y el mismo dump;
   si no coinciden se avisa antes de conectar. El estado lleva todo
   desbloqueado. Cada pelea online queda grabada (repeticiones con P2).
