# Netplay con GekkoNet

> **Estado (28 dic 2026):** se juega por internet con un codigo de 6 letras, sin IP ni abrir puertos.
> Probado aqui con dos casas simuladas; falta entre dos casas de verdad.

Codigo propio en `src/net/`; GekkoNet decide que cuadros volver y repetir. Del netplay de psxrecomp
no se usa nada.

## Como se juega

Los dos PC con la misma version y el mismo disco. Las opciones de F1 > GAME pueden ser distintas: en red valen igual para los dos (todo desbloqueado; sin retadores secretos; Practice con su escenario original).

1. Uno abre **F1 > NETPLAY > Create a room**. Es P1. El codigo queda copiado: se lo manda al otro.
2. El otro, **Join with a code**. Es P2. En la misma casa la sala aparece sola: basta aceptar.
3. Los dos estan en la **sala**: se ve quien es el otro, el ping y si ya dijo READY. Cuando los dos lo dicen, se
   cuentan 3 segundos (elegirlo otra vez la detiene) y empieza en MODE SELECT, que maneja P1. P1 tiene que haber
   pasado una vez por MODE SELECT con la sala abierta: el menu se lo pide, y se vuelve a abrir solo al llegar.
   El menu tambien se abre solo cuando llega el rival; si esta en plena pelea se le avisa y se abre al terminar.
   Los avisos de NETPLAY se ven aunque Notifications este en None.
4. **Match set** (lo elige P1 en la sala): No set, FT3, FT5 o FT10. Cuentan las victorias de VERSUS, que lleva el
   propio juego (P2 entra con START en la seleccion; si no, lo maneja la CPU); entre peleas sigue su menu CONTINUE / CHARACTER CHANGE. Cada partida en red parte 0 a 0. Cuando
   alguien completa el set se ve el resultado y los dos vuelven a la sala; READY empieza otro. Cambiar el set quita
   el READY de los dos. Si alguien se va antes, el set no cuenta.
5. **Leave the match** devuelve a los dos a la sala, con el mismo codigo: READY otra vez, y otra partida. Si se va el
   invitado, la sala sigue abierta; si la cierra P1, se acaba para los dos.

Por IP, sin servidor, siguen `netplay-host.bat` y `netplay-join.bat`, o:

| Opcion | |
|---|---|
| `--net-host` | Espera al otro jugador; es P1 |
| `--net-join IP[:puerto]` | Se conecta al anfitrion; es P2 |
| `--net-room host`, `--net-room CODIGO` | Lo mismo que el menu: abrir una sala o entrar |
| `--net-port N` | Puerto UDP (7845) |
| `--net-delay N` | Cuadros de delay propio, 0 a 8 (cada uno son 17 ms). Sin esto lo elige el anfitrion segun el ping, para los dos |
| `--net-rollback N` | Cuadros que se adivinan como maximo, 1 a 8 (6) |

Las opciones se pueden agregar al final de los .bat. Con el juego en red no hay pausa, avance rapido
ni estados guardados. Si el otro deja de responder 12 s, la partida se corta y el juego sigue solo.

## Como funciona

- `room/`: la sala. Son los archivos de KOF XI United (`docs/netplay.md` de kofxi-dev explica por que son
  asi) y deberian seguir iguales en los dos; lo propio de este juego esta en `room/release.h`.
  `meet.c` pregunta como se ve este PC desde afuera (STUN) y le da esas direcciones al servidor de codigos;
  los dos llaman a la vez y cada router deja entrar la respuesta. El servidor es propio desde el 29 dic 2026,
  `sfex2p.versusfcl.workers.dev` (`server/sfex2p-match`): solo presenta a los jugadores.
- **Routers estrictos** (internet movil, algunas casas y empresas): usan otro puerto para cada direccion, y el
  otro no sabe adonde llamar. Dos caminos, solos y sin preguntar nada (29 dic 2026, los de KOF XI United):
  - `router.c` le pide al router que abra el puerto (NAT-PMP y UPnP a la vez). Basta con que lo haga uno de los
    dos, aunque ambos sean estrictos. Se cierra al terminar; si el PC se apaga, el router lo cierra en 2 horas
    (los que no saben de plazos lo dejan abierto). Se apaga con `open_port = false` en `[netplay]` de settings.toml.
  - `hard()` en `room.c`: si a los 5 s no se oyen, el lado estricto abre 200 puertos y el otro prueba al azar.
    Tarda 5 a 10 s mas y solo sirve si uno de los dos es ordinario.
  - Los dos estrictos y ninguno abre el puerto: no hay como sin un relevo, y el juego lo dice a los 25 s.
- **De vuelta a la sala** (30 dic 2026, `match_over` en sfex_net.c y `room_back` en room.c): la partida devuelve el
  puerto y nadie tiene que buscarse de nuevo. Cada partida tiene su propia clave. El que sigue en la partida se entera
  por GekkoNet o, si ese aviso se pierde, porque le llegan los paquetes firmados de la sala (`room_calls`). Tambien
  vuelven ahi un desync, un cambio de opciones que no calza y un corte. Mientras se juega, el anfitrion le avisa al
  servidor cada 45 s que la sala sigue: sin eso olvidaria el codigo a los 2 minutos.
- `sfex_link.c`: sigue por el mismo puerto y con la clave que hizo la sala (todo cerrado; por IP, abierto).
  Un saludo compara version, disco y opciones que escriben en la memoria del juego, y dice cual difiere.
  Despues manda el estado inicial comprimido (~1 MB) a la velocidad que aguante la subida de esa casa.
- `sfex_net.c`: el anfitrion guarda en MODE SELECT, manda sus ajustes, memory cards y estado, y los
  dos lo cargan. Al terminar, cada uno recupera sus ajustes y sus memory cards.
- En cada cuadro GekkoNet da una lista (volver a tal cuadro, avanzar con tales botones, guardar).
  Avanzar es dejar correr el juego hasta el proximo fin de cuadro; guardar y volver se hacen en el
  primer punto entre dos bloques de codigo.
- El que va adelantado corre hasta 3 % mas lento, para que los dos adivinen parecido. Corrige desde
  0,15 cuadros: con 0,75 los dos quedaban a mas de un cuadro y uno solo hacia todos los rollbacks.
- **Delay automatico**: el anfitrion mide el ping medio segundo antes de empezar. Hasta 45 ms (medidos;
  leer una vez por cuadro suma unos 16), delay 0; hasta 100, 1; hasta 160, 2; hasta 230, 3; hasta 280, 4; mas, 5.
- **La foto de la pantalla de VS**: antes de cada pelea el juego lee la pantalla (512 x 240) a su memoria,
  le prende el bit 15 y la vuelve a subir. Si eso caia en un cuadro rehecho sin dibujar, la foto era otra
  y los dos PC quedaban distintos. En red el juego recibe una marca, igual en los dos, y al subirla cada
  PC pone su foto (`shot_*` en sfex_gpu.c).
- Los paneles muestran el nombre de cada jugador en lugar del personaje (que ya sale bajo la vida), y los botones que uso la partida: los propios al momento y los del rival
  `rollback + 1` cuadros despues, cuando ya no pueden cambiar.
- Los dos comparan la suma de la memoria; si difiere, la partida se corta y queda en `sfex_port.log`.

## Pruebas de la red

- `--net-tape pelea.psxrpl`: cada lado juega las manos de su jugador en esa repeticion, y al final la
  memoria y el reloj tienen que ser los de la repeticion.
- `SFEX_NET_MASH=9000`: botones al azar por esos cuadros, desde MODE SELECT.
- `SFEX_NET_AGAIN=2`, con lo anterior y una sala: dos partidas mas, volviendo a la sala entre una y otra. Con `SFEX_NET_MASH`
  los dos dicen READY solos.
- `SFEX_NET_FAST=1`, en los dos: cada round termina a los segundos y lo gana P1, para probar un set entero.
- `SFEX_NET_LAG`, `SFEX_NET_JITTER` (ms) y `SFEX_NET_LOSS` (%): red mala simulada.

- `SFEX_NET_UPLOAD` (KB/s): subida de la casa, con la cola de un router.
- `tools/nettest/up.sh cone cone`: dos casas con sus routers en un Linux; `strict`, un router estricto.
  Despues, `tools/nettest/upnp.sh`: un router que abre puertos.
  `SFEX_MATCH_SERVER` y `SFEX_STUN` apuntan a los servidores de prueba.

Por internet (28 dic 2026, dos casas simuladas y el servidor de codigos de verdad corriendo ahi):

| Prueba | Resultado |
|---|---|
| Codigo, 170 ms de ping, 2 % de perdida, subida de 600 KB/s, 4.000 cuadros | conecta; sin diferencias, 60 FPS |
| 330 ms, 3 %, 250 KB/s, 3.000 cuadros | conecta; sin diferencias, 60 FPS de promedio con 1 cuadro de cada 5 sobre 20 ms |
| Linux contra Windows (Wine) | conecta; sin diferencias |
| Misma casa, sin internet | conecta |
| Tres partidas seguidas en la misma sala, con un router estricto (30 dic) | sin diferencias |
| P2 deja la partida, deja la sala y vuelve con el mismo codigo | entra |
| El servidor de codigos responde 500 dos veces | reintenta y da el codigo |
| Responde 500 siempre | lo dice; la sala queda para esta red, y el invitado recibe el aviso |
| Codigo que no existe | lo dice |
| Un router estricto, el del anfitrion o el del invitado (29 dic) | conecta con los 200 puertos; sin diferencias |
| Los dos estrictos, y uno abre el puerto (UPnP o NAT-PMP, con miniupnpd) | conecta; sin diferencias; el puerto queda cerrado al terminar |
| Los dos estrictos y ninguno lo abre | no conecta; lo dice a los 25 s |

Resultados (26 dic 2026, dos copias en un PC):

| Prueba | Resultado |
|---|---|
| Dos peleas grabadas, sin lag y con 40 ms de ida, 15 de variacion y 3 % de perdida | iguales a la repeticion |
| Ejecutable de Windows (Wine) contra el de Linux | igual a la repeticion |
| 9.000 cuadros al azar, menus, cargas y peleas, con 30 ms, 20 de variacion y 2 % | sin diferencias; 539 vueltas atras de hasta 7 cuadros |
| 14.000 cuadros al azar, con 45 ms, 25 de variacion y 3 %, delay 1 | sin diferencias; unas 1.800 vueltas de 3,3 cuadros en cada lado |
| OpenGL contra Software, entrando a una pelea | sin diferencias |
| El otro se cierra de golpe | aviso en pantalla y el juego sigue |
| Versiones distintas | rechazado con mensaje |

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

PC de LetramChi, la misma pelea de Arcade (8.834 cuadros, OpenGL 4x). Trabajo por cuadro, de 16,7 ms:

| Rollback en todos los cuadros | Laptop A (Ryzen, RTX 3070 Ti) | Laptop B (Ryzen, RTX 3060) | Laptop B, desde pendrive |
|---|---|---|---|
| 1 | 3,9 ms | 6,1 ms | 8,3 ms |
| 3 | 5,8 ms | 6,9 ms | 9,6 ms |
| 5 | 8,2 ms | 8,6 ms | 11,6 ms |
| 7 | 10,6 ms | 11,1 ms | 13,9 ms |

- 0 diferencias en las 15 corridas.
- La corrida lenta fue con el juego en un pendrive USB (D:): quedo en ~52 fps aunque el trabajo
  cabia, y el juego base costo el triple. En una de las dos corridas el equipo partio con bateria;
  el informe ahora anota bateria, pausas y esperas al disco.
- En Laptop B hubo pausas sueltas de 0,5 a 5,5 s. No son del rollback (volver y repetir no pasa
  de 122 ms). La musica y los archivos se leian del disco durante la pelea: ahora se lee todo por adelantado.
- Acer (Laptop C, i5-1135G7, Iris Xe, desde USB, con corriente): 6,8 / 10,2 / 13,4 / 16,4 ms
  con rollback 1 / 3 / 5 / 7, y 0 diferencias. El disco ya no frena (max 6,8 ms). Con resolucion
  interna 2x da lo mismo que con 4x: no es la tarjeta. El promedio de 18,7 ms engana: ~70 de 8.834
  cuadros pasan de 20 ms, y ~55 pausas de unos 320 ms cada una lo suben.
- **Pausas desde USB** (~330 ms cada ~144 cuadros, solo desde el pendrive). Las 30 capturas de "donde
  estaba" caen en el mismo sitio: el registro de estado (`sfex_statelog.c`), que escribe
  `sfex_state_log.bin` en cada cuadro de pelea y se encendia con un archivo `sfex_state_log.on` junto
  al exe. Ahora solo se enciende con la variable SFEX_STATE_LOG=1. Confirmado: desde el pendrive,
  16,69 ms por cuadro en todas las pruebas y sin esas pausas.
- De paso, `sfex_port.log` lo escribe otro hilo en bloques (en Windows salia letra por letra) y el
  .exe y el disco se leen enteros al abrir.

### Escenarios

`--rollback-stage N` (1 a 19, orden de Director), sin `--replay`: espera la demo del titulo
(Dhalsim contra Blanka), pone ese escenario, mide 1.500 cuadros y cierra.

- 0 diferencias en los 19.
- Dibujos por cuadro: de 814 (9 y 19) a 874 (15). Le siguen 16 (864), 12 y 18 (855).
- El tiempo de re-simular cambia mas entre dos corridas del mismo escenario (14: 1,21 y 1,65 ms)
  que entre escenarios: pesan mas los personajes y los supers.

### En dos PC de verdad

26 dic 2026, Laptop A (anfitrion) y Acer (invitado), los dos por wifi, delay 2, 20.925 cuadros:

| | Laptop A | Acer |
|---|---|---|
| Ping | 17 a 28 ms | 17 a 33 ms |
| Esperas al rival | 0 | solo en los primeros 1.800 cuadros |
| Vueltas atras | 0 (el invitado casi no apreto botones) | 4, de 2,5 cuadros (max 5) |

Sin diferencias. Se sentia pesado: con esa red sobra margen, y el delay de fabrica bajo a 1.

Segunda partida, delay 1, 26.795 cuadros y 3 peleas: 60 FPS en los dos, 6 y 7 cuadros sobre 20 ms, 1 vuelta
atras en Laptop A y 669 de un cuadro en el Acer. Seguia sintiendose mas pesado que sin red.

## Del control a la imagen

Cada cuadro se calculaba, se esperaba su turno y recien ahi se mostraba. Ahora se muestra apenas esta
listo y se espera despues, con y sin red (SYSTEM > Low latency input; apagado, vuelve lo anterior). El
log dice cuanto pasa entre leer el control y mostrar el cuadro que lo uso. En el PC de desarrollo, sin
tarjeta de video: 49 ms antes y 31 despues; con resolucion 1x y en red, 11 a 12 ms.

El juego tarda ademas lo suyo en reaccionar. Adelantarlo (run-ahead) queda para despues de medirlo.

## Lo que falta

- Dos routers estrictos que no abren el puerto: pide un relevo.
- Cambiar el delay en plena partida. GekkoNet pierde botones al subirlo (visto en KOF XI; el arreglo
  son 2 lineas en `GekkoLib/src/input.cpp`): hoy el delay queda fijo al empezar.
- Grabar las peleas en red, y espectadores.
- Que P2 no mueva MODE SELECT, si el juego se lo permite.
