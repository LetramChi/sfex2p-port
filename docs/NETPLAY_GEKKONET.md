# Netplay con GekkoNet sobre psxrecomp

> **Cambio de rumbo (11 dic 2026):** se prueba primero el netplay propio de
> psxrecomp (recomp-net + rbengine, `psxrecomp/lib`), que ya trae el rollback
> hecho para este runtime, LAN, IP directa, lobby en linea
> (`ws://netplay.retcomm.net:8765`), delay ajustable y envio de las memory
> cards del anfitrion. Se activa con `SFEX_NETPLAY=ON` (por defecto) en el
> CMakeLists; el adaptador GekkoNet de abajo queda en pausa. Ver la seccion
> "Netplay de psxrecomp" al final.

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

En psxrecomp el juego es codigo nativo que corre solo hasta el siguiente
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

## Puente con el runtime (pendiente)

`src/net/sfex_psx_bridge.c` debe implementarse sobre estos puntos del
runtime (psxrecomp `1a7366d`):

| Necesidad | Punto del runtime |
|---|---|
| Borde de cuadro y control local | `runtime/src/main.cpp`, loop de admision por vblank: `capture_local_human_pad()` -> `psx_netplay_stage_local()` -> `psx_netplay_poll_admit()` |
| Botones que lee el juego | `psx_netplay_sim_pad(seat, out)` en `runtime/src/psx_netplay.c` |
| Guardar / cargar estado | `netplay_snap_ring_save/_load` (boot_state completo); la carga se aplica en `psx_netplay_rb_poll()` y vuelve al scheduler con `psx_netplay_rb_flush_resume()` |
| Re-simular sin audio ni imagen | `psx_netplay_is_resimulating()` |

Plan: implementar una variante GekkoNet de la fachada `psx_netplay_*`
(mismo encabezado, otro backend) y dejar `main.cpp` sin tocar, para que el
parche al framework sea chico y facil de mantener al actualizar psxrecomp.

## Paso 1: prueba de factibilidad (en curso)

`SFEX_NET_BENCH=1` (src/port/sfex_netbench.c + patch psxrecomp 0012) escribe
en sfex_port.log, cada 600 cuadros:

- **simulacion**: ms de juego por cuadro (re-simular N cuadros cuesta N
  veces esto; con 7 cuadros de rollback tiene que caber en ~16 ms junto con
  la imagen).
- **guardado**: boot_state en memoria en el primer borde seguro de cada
  cuadro, como el rewind; cuantos cuadros no tuvieron borde seguro (ahi el
  rollback no podria guardar), cuanto se espero al borde, ms y tamano.
- **carga**: cada 120 guardados recarga el mismo estado y vuelve al
  planificador; ms de la carga y de la vuelta.

Resultado 1 (8 dic, PC principal, OpenGL 4x, con SFEX_STATE_LOG activo):

- Borde seguro para guardar en todos los cuadros (2 sin borde al arrancar el
  juego, ninguno despues). El riesgo principal no aparece.
- Guardado 3,6 MB. En menus 0,6-1,4 ms; en pelea ~3,3 ms (max ~10). El borde
  llega ~9 ms despues del inicio del cuadro (al final del trabajo del juego).
- Carga ~0,8 ms + ~2 ms de vuelta; 0 fallos en ~150 cargas.
- Simulacion en pelea ~10 ms por cuadro (p95 13), menus 4-7 ms. Incluye el
  dibujo con OpenGL a 4x: asi no queda espacio para re-simular. Falta medir
  con el renderer Software 1x (el de la verdad en red de psxrecomp) y sin el
  registro de estado.

Resultado 2 y 3 (sin SFEX_STATE_LOG; OpenGL y Software): igual que el 1,
pelea ~10 ms y guardado ~3,5 ms con los dos renderers. Que Software no cambie
nada indica que el tiempo de pared entre presents no es solo trabajo del juego
(puede incluir esperas del runtime). Se agrega la CPU del hilo
(CLOCK_THREAD_CPUTIME_ID) para medir el costo real.

Criterio: guardado en todos los cuadros de pelea, simulacion + guardado
<= ~2 ms en el PC de prueba (7 cuadros de rollback = ~14 ms) y carga de
pocos ms.

### Resultado 4: selfcheck de psxrecomp en la demo (sin jugar)

`PSX_RB_SELFCHECK=1`, ventanas de 32 cuadros cada 600, unos 7 minutos de demo:

- **41 de 41 ventanas PASS.** Re-simular el mismo tramo dos veces da el mismo
  estado (RAM, CPU, VRAM, SPU, DMA). Cargar el estado toma 0,3-0,5 ms.
- **restore-drift** (cuadro en vivo vs el mismo cuadro re-simulado): casi
  siempre 0, a veces 1-3 cuadros solo en `aux` (SPU). En la ventana 39, en la
  demo PULLUM vs SKULLO, se separo todo desde el primer cuadro (cpu, clk,
  tim, ram, av, spad, dma); el ciclo del chequeo de interrupciones difiere en
  82 ciclos entre la pasada en vivo y las re-simulaciones. Despues de esa
  ventana el juego quedo detenido en un bucle de espera (0x2104), con la misma
  CPU en las ventanas 40 y 41, hasta cerrar la ventana. Para netplay importa:
  un cuadro que un jugador corre en vivo y el otro re-simula tiene que dar lo
  mismo.
- Los ganchos del port corren tambien durante la re-simulacion (en la ventana
  34 la escena salto 1/9 cinco veces en el log). Con netplay, el meter, el
  historial, los wins y el log no deben avanzar en cuadros re-simulados.
- `resim_ms_por_cuadro` no salio: el cambio iba dentro de 0012 ya aplicado y
  el CMake no lo reaplico. Ahora es el parche 0013.

### Resultado 5: selfcheck jugando (arcade, primera pelea)

- 13 ventanas PASS. `resim_ms_por_cuadro`: 5,6-7 ms en menus y cargas,
  9-11 ms en la pelea (5 ms en las ultimas). Incluye los digests del selfcheck
  por cuadro; el parche 0014 da el neto.
- restore-drift fuerte en las ventanas 4 (cpu), 5 (ram) y 9 (todo), las tres
  cerca de cargas de CD. En la ventana 14 el juego se colgo: el contador de
  cuadros quedo en 9124, la CPU en un bucle que recorre memoria con un puntero
  fuera de la RAM (0x801412E0, a0 = 0x17FExxxx subiendo de a 2) y una VBlank
  pendiente sin entregar. Sin selfcheck no pasa.
- Los paneles contaron 4 wins por un round: la deteccion corrio en la pasada
  en vivo y en las tres re-simulaciones. Corregido: sfex_wide_vblank no corre
  mientras `psx_selfcheck_replay_input()` o `psx_netplay_is_resimulating()`.

### Resultado 6: selfcheck jugando con "Fast loading" apagado

- 33 ventanas PASS, sin cuelgue, wins bien contados (1-0, 2-0, 3-0).
- restore-drift solo en `aux` (SPU, 0-4 de 32 cuadros): las diferencias
  grandes entre cuadro en vivo y re-simulado venian de la carga acelerada.
  Para netplay: Fast loading apagado durante la partida en red (o arreglar
  que el estado del CD sea el mismo con y sin aceleracion).
- `neto_sin_digests` (costo real de re-simular un cuadro): 3,7-5 ms en menus y
  pantallas de carga, 7,5-8,6 ms en pelea (picos de 9,7). Con un cuadro de
  ~16,7 ms y la simulacion normal costando lo mismo, no queda espacio ni para
  un cuadro de rollback en este PC. KOF XI re-simulaba en 2-3 ms en el Acer.
- Siguiente: perfil por muestreo (SFEX_PROFILE=1, src/port/sfex_prof.c) para
  ver en que se van los 8 ms.

### Resultado 7: perfil por muestreo en pelea (sin selfcheck)

283 s de pelea, cuadro completo 16,6 ms (60 fps). Hilo del juego por cuadro:
exe 4,7 ms (GTE 0,55, interrupciones 0,5, memoria 0,45, paneles 0,33, PGXP
0,33, codigo del juego 0,5...), driver OpenGL 0,7, msvcrt 0,3, win32u 2,9
(SwapBuffers) y ntdll 7,9 (esperas del ritmo). El trabajo real es ~5,7 ms.

Los ~8 ms por cuadro re-simulado del selfcheck coinciden con un refresco de
120 Hz (8,3 ms): el selfcheck presenta cada cuadro re-simulado (gpu.c,
"Offline selfcheck keeps immediate present") y SwapBuffers espera el vsync.
El perfil ahora separa pelea en vivo y cuadros re-simulados para confirmarlo.

### Resultado 8: perfil con selfcheck (Fast loading apagado)

- Cuadros re-simulados en pelea: 5,4 ms cada uno, de los cuales 1,7 ms son
  los CRC del propio selfcheck y 1,4 ms esperas (ntdll). Simulacion real
  ~2,2 ms por cuadro, como KOF XI. win32u ~0: en esta corrida no se presento
  en el hilo del juego (barra de titulo "Present 59.9 fps"; en la corrida de
  8 ms decia 118.8): el costo de 8 ms dependia de la presentacion, no de la
  simulacion.
- Ventana 7 (en pelea, sin carga acelerada): restore-drift 32/32 (cpu, clk,
  ram, aux, spad), con el ultimo chequeo de interrupciones 81 ciclos antes en
  las re-simulaciones que en vivo (igual que en la demo: 82). ~400 cuadros
  despues el juego salto a datos (FAIL-FAST unknown dispatch 0x84340404,
  interprete corriendo en 0x801F0000). Las re-simulaciones entre si siempre
  coinciden; lo que falla es cuadro en vivo vs re-simulado.
- psxrecomp apaga los mods en netplay (mod_runtime_clear_for_netplay). Siguiente
  prueba: selfcheck con los mods que escriben RAM apagados (unlock-all,
  secret-challengers) para separar port de runtime.

### Resultado 9: selfcheck en pelea, segunda corrida

- 23 ventanas PASS, sin diferencias grandes en vivo vs re-simulado, sin
  cuelgue. Las opciones que escriben RAM seguian activas (el log muestra
  "todo desbloqueado" y "retadores secretos" al arrancar), asi que no separa
  port de runtime. Hasta ahora, con Fast loading apagado: 1 ventana con
  diferencia en 67.
- Re-simulado en pelea: 9,5 ms por cuadro = exe 6,2 (CRC del selfcheck 1,7;
  simulacion ~4,5) + ntdll 3,2 (esperas). En vivo: exe 5,0, ntdll 10,9.
- El perfil ahora anota, para las muestras fuera del exe, la primera llamada
  del exe en la pila: dira que espera en ntdll durante la re-simulacion.

### Resultado 10: selfcheck con los mods que escriben RAM apagados

- unlock-all y secret-challengers apagados de verdad (no salen en el log).
- Ventana 5, al entrar a la pelea: restore-drift 32/32 solo en `aux` (SPU),
  ultimo chequeo de interrupciones 73 ciclos antes en las re-simulaciones.
  ~500 cuadros despues, al pausar y entrar al menu del juego, se congelo en el
  bucle de espera (0x2104, store 0x801C4A58), la misma firma que en la demo.
- Conclusion: la separacion en vivo/re-simulado es del runtime (psxrecomp), no
  de los mods del port. Firma comun: el ultimo chequeo de IRQ queda 73-93
  ciclos antes en las re-simulaciones; cuando solo diverge el SPU, el juego se
  cuelga despues en algo que espera sonido (menu de pausa).
- psxrecomp upstream tiene 158 commits nuevos (4714e2a, 8 dic), con cambios en
  el snapshot del CD (version de snapshot subida) y DMA de sectores. 12 de los
  14 parches aplican; 0007/0008 (OSD) chocan en gpu_gl_renderer.c y el
  recompilador cambio (puede pedir regenerar generated/).

### Paso siguiente: psxrecomp actualizado (rama `psxrecomp-actualizado`)

psxrecomp 1a7366d -> 4714e2a (158 commits, 8 dic): snapshot del CD con
version nueva, DMA de sectores, recompilador con cambios de control de flujo.
Los 14 parches aplican; 0007/0008 rehechos para el gpu_gl_renderer.c nuevo
(compilan). El asistente de primer arranque (ENABLE_SETUP_WIZARD /
CODEGEN_SETUP_SOURCES) quedo obsoleto arriba: se acepta pero no hace nada.
Hay que regenerar el C del juego (build.ps1 completo). Objetivo: repetir el
selfcheck y ver si desaparece la separacion en vivo/re-simulado.

### Resultado 11: selfcheck con psxrecomp actualizado (11 dic 2026)

Rama `psxrecomp-actualizado` (psxrecomp d5cab160 + parches 0001-0010), Fast
loading apagado, ~13 min en Arcade (46.900 cuadros, 6 peleas, menu de pausa,
repeticiones grabandose), OpenGL 4x, panel de 165 Hz:

- **73 de 73 ventanas PASS**, sin cuelgue (cierre normal de la ventana).
- **restore-drift solo en `aux` (SPU)**, 0-4 de 32 cuadros, siempre desde el
  primer cuadro tras cargar y luego vuelve a coincidir. **Ninguna ventana con
  cpu/ram/clk distintos** entre el cuadro en vivo y el re-simulado: la
  separacion de los resultados 4-10 desaparecio con el psxrecomp nuevo.
- `neto_sin_digests`: 3-5 ms en menus, 6-8,6 ms en pelea. El selfcheck
  presenta cada cuadro re-simulado (con espera de vsync), asi que no es el
  costo de un rollback real (resultado 8: ~2,2 ms sin presentar).
- Pendiente: que la diferencia transitoria del SPU no llegue a la logica del
  juego en red (la red compara digests sin `aux`, o se explica de donde sale).

Siguiente paso: el puente GekkoNet <-> runtime (`src/net/sfex_psx_bridge.c`),
primero con dos instancias en el mismo PC y luego en LAN.

## Riesgos conocidos

- **Determinismo de la imagen:** la VRAM entra en el estado. El renderer que
  avanza la simulacion debe ser igual en ambas maquinas. psxrecomp resuelve
  esto con el renderer software a 1x como fuente de verdad y OpenGL solo
  para mostrar en pantalla; hay que usar lo mismo.
- **Tamano del estado:** unos 3,6 MB por cuadro (RAM 2 MB, VRAM 1 MB,
  SPU 512 KB). Hay que medir el costo de guardar en el Acer (Iris Xe).
- **Cargas de CD:** el estado del lector de CD va en el snapshot; los dos
  jugadores deben tener el mismo dump (`[netplay]` en game.toml).
- **Personajes desbloqueables:** el contenido de la memory card debe ser
  igual en ambos lados (o forzar todo desbloqueado en red).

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

## Netplay de psxrecomp (desde el 11 dic 2026)

- `CMakeLists.txt`: `SFEX_NETPLAY` (ON) fija `PSX_NETPLAY=ON` y
  `RECOMP_NET_ROOT` antes de incluir `runtime.cmake`, y el titulo pasa
  `ENABLE_NETPLAY_IF_PRESENT`. El launcher muestra NETPLAY (`players = 2`).
- `game.toml [netplay]`: `require_cue = false` para aceptar tambien `.chd`;
  el disco se compara por `required_tracks` y `required_disc_fp` (tabla de
  pistas).
- Mods en una partida: sin `content_negotiation`, la partida corre el juego
  sin mods (unlock-all, retadores, Fast loading, paneles: todos apagados). Los
  personajes desbloqueados salen de las memory cards del anfitrion, que se
  envian a los invitados. Los paneles (historial, wins, medidor) son
  `vblank` y no corren en red: para tenerlos hay que pasarlos a
  `netplay = "host_only"`/`local_view` sin hooks de vblank (pendiente).
- Repeticiones del port: apagadas en red (`sfex_replay_vblank`), porque
  grabar y reproducir usan savestates.
- Primera prueba: LAN entre el PC principal (anfitrion) y el Acer, misma
  build portable y mismo dump.
