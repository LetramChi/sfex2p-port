# Hacia un juego de PC sin psxrecomp

Meta de LetramChi (22 dic 2026): lo mas cercano a un juego de PC, o del todo, sin
psxrecomp. De a una etapa, con el juego funcionando al final de cada una.

| Etapa | Que cambia | Estado |
|---|---|---|
| 1. Save propio | Progreso en archivos, sin memory card | Probada por LetramChi: importa la tarjeta, un archivo por cada Director |
| 2. Datos extraidos | El primer inicio saca los archivos del disco a data/ | Hecha; probada en el juego en Linux (con y sin la imagen); y por LetramChi: musica, voces, repeticiones y arranque sin disco |
| 3. Carga directa | Leer esos archivos sin simular el lector de CD | Hecha: archivos y musica |
| 4. Sin BIOS | Las funciones de BIOS que el juego usa, reescritas en C | Hecha; LetramChi en Windows: arranque, sonido y guardado de Director bien |
| 5. Codigo compilado | Todo el juego en C desde el inicio, overlays incluidos | Hecha; LetramChi en Windows: Director, clones y memory card bien |
| 6. Controles, sonido y video propios | Reemplazar la consola imitada; el video es lo mas dificil | Hecha (25 dic 2026): el ejecutable no usa nada de psxrecomp. Falta que LetramChi pruebe las ultimas tres entregas en Windows |
| 7. Decompilacion | C legible, matching; 999 funciones conocidas en el ejecutable | |

Desde la 6 no queda psxrecomp en el juego (si en la generacion del codigo,
hasta la 7). Netplay: el de psxrecomp depende de su consola; GekkoNet encaja
mejor con esta meta. LetramChi (23 dic 2026): primero el juego sin
psxrecomp; el netplay se analiza cuando eso este listo. Licencia: PolyForm Noncommercial mientras quede codigo suyo.

## Etapa 1: save propio (src/port/sfex_saves.cpp)

- `saves/progress.mcs` (BASLUS-01105SYSTEM) y `saves/director1..7.mcs`
  (BASLUS-01105DATA1..7, de Director y Bonus). `.mcs` = entrada de directorio de
  128 bytes + bloques de 8 KB: el formato comun de un save suelto de PS1.
- El juego sigue viendo dos tarjetas, armadas en memoria al abrir; al guardar se
  escribe solo el archivo que cambio.
- Ranura 2 (23 dic 2026): `saves/progress2.mcs` y `saves/director8..14.mcs`. Por
  dentro llevan los mismos nombres que los de la 1 (el juego usa "bu10:" en vez de
  "bu00:"). Lo automatico es siempre la 1; la 2 se guarda y se carga a mano. Con el
  progreso de la 2 cargado, el guardado automatico se detiene (aviso "Slot 2 loaded:
  auto save is off") para no pisar el de la 1, hasta cargar o guardar en la 1 o
  reabrir. Lo que se importa va a la 1.
- Borrar un `directorN.mcs` con el juego cerrado deja ese espacio en NO DATA; los
  demas no se mueven. No se renombran para cambiarlos de espacio: el numero tambien
  va por dentro.
- Al abrir, las tarjetas `.mcd` / `.mcr` / `.mc` y los `.mcs` de otro nombre que
  haya en saves/ con datos de este juego se importan y pasan, intactos, a
  saves/imported/. Lo reemplazado queda en saves/backup/. Asi migra tambien el
  card1.mcd anterior. Una tarjeta elegida en el launcher fuera de saves/ se
  copia solo si aun no hay progreso, y no se mueve.
- Volver a una version anterior del port: copiar saves/imported/card1.mcd a
  saves/ (con el progreso de ese momento).
- Director (src/port/sfex_director.c): cada guardado ocupa 5 bloques y una
  tarjeta tiene 15, asi que en ella solo cabian 2 de los 7 de cada ranura. No van en la tarjeta:
  el port responde firstfile (existe o no) / open / lseek / read / write / close para BASLUS-01105DATA1..7
  y la cuenta de espacio del juego (menos de 11 bloques usados) siempre da. Son
  los primeros archivos que no pasaron por la BIOS. En red y en una
  repeticion responde el nucleo (etapa 4), sobre la tarjeta. A un emulador caben 2 por tarjeta.
- Guardar el progreso desde el juego (MEMORY CARD): el juego escribe 64 sectores
  o mas; el archivo se escribe una vez, cuando termina (memcard_service, 20
  cuadros quietos), y mientras tanto corre a la velocidad de Fast loading (x8).
  El log dice cuanto tardo ("guardado desde el juego en N ms"). Probado por
  LetramChi antes de este cambio: mas de 6 segundos.
- Archivo invalido: pasa a saves/backup/ y se usa el .bak.

## Etapa 2: datos extraidos (src/port/sfex_data.cpp, patch 0021)

- `data/` queda al lado de `saves/`: `files/` (los 384 archivos con su nombre),
  `disc.bin` (sectores que no son de ningun archivo) y `disc.map` (el indice, en
  texto). Unos 420 MB, casi todo la musica y las voces (STR/*.XA).
- La copia parte en segundo plano apenas el launcher acepta el disco, sin
  esperar Play (idea de LetramChi); sin launcher, en la pantalla de primera vez. Si
  termina antes de Play ya se usa; si no, esa vez se juega desde la imagen y
  sigue copiando mas lento. Elegir otro disco corta la copia y empieza otra. Al final se relee todo y se compara con la imagen (SHA-256);
  `disc.map` se escribe solo si es identico.
- Si se cierra antes, falta espacio o falta un archivo de `data/`, no hay indice
  valido: se sigue con la imagen y se copia de nuevo. Sin imagen, se pide.
- Si la imagen esta y cambio (tamano o fecha), se copia otra vez.
- Cada sector se reconstruye bit a bit (cabecera, EDC y ECC se calculan), asi que
  mods, repeticiones y netplay ven el mismo disco: se puede jugar con alguien
  que use .cue/.bin o .chd. Con `--disc` o al entrar a una partida en red se usa
  la imagen pedida.
- `data/` es contenido del juego: ni al repo ni a la version portable.
- El juego sigue leyendo por el lector de CD imitado: eso es la etapa 3.
- Editar un archivo de `data/` cambia el juego, pero ya no es el mismo disco: las
  repeticiones y el netplay con otros dejan de calzar.
- Banco (22 dic 2026): disco armado con los 379 archivos de US en su lugar y XA
  inventado; igual en Linux y en Windows (wine).

### Sin launcher (pedido de LetramChi; 23 dic 2026)

El .exe entra directo al juego (src/port/sfex_setup.cpp, patch 0024). Si faltan
los archivos de `data/`, antes sale una pantalla propia que:

- pide la imagen del disco (boton, o soltarla en la ventana) si no la conoce, y
  dice por que no sirve la elegida;
- copia mostrando el avance, comprueba y entra al juego. Cancelar cierra;
- si no se puede copiar (sin espacio, disco raro), dice por que y deja jugar
  desde la imagen.

Se maneja con mouse, teclado o control. Con `--no-launcher` o `--disc` (pruebas,
RESTART GAME) no sale. El launcher sigue en F1 > LAUNCHER y con `--launcher`; la
opcion guardada "Skip launcher" ya no cuenta. Le quedan solo: Renderer (OpenGL o
Software) y el juego en red (hasta GekkoNet).

Al volver del launcher a una partida, los paneles tapaban el juego: sfex_hud_gl.c
seguia usando las texturas de la ventana anterior. Corregido.

## Limpieza: lo que se quito de psxrecomp (22 dic 2026)

CMakeLists.txt (SFEX_SLIM_OUT) saca del build 14 archivos que este juego no usa
y src/port/sfex_slim.c responde lo minimo que otros les piden: servidor de
depuracion e historiales, compilador de overlays, realidad virtual, video de PS1
(MDEC) y su version HD, texturas HD y traduccion de textos.

- psxrecomp armaba el port en modo desarrollo: anotaba cada escritura de memoria
  del juego en historiales de cientos de MB. Ahora PSX_HAS_TCP_DEBUG y
  PSX_HAS_DIAGNOSTIC_RINGS van en 0. En pelea, en Linux: de 748 a 344 MB.
- MDEC: ni el ejecutable ni los overlays tocan 0x1F801820/4. Su seccion en
  savestates y repeticiones se conserva byte por byte: un estado de la version
  anterior abre y sigue.
- Una configuracion guardada que nombre los paquetes quitados se ignora sin error.
- Codigo interpretado en una pelea de Arcade: 1,2 % de las instrucciones (dato
  para la etapa 5).
- Quedan para despues: netplay y lobby (al pasar a GekkoNet), launcher y
  el sistema de mods.
- Pruebas sin el disco original: tools/prueba/README.md.

### Segunda limpieza (23 dic 2026)

- Otros 26 archivos fuera (6.300 lineas): captura de overlays, trazas de
  desarrollo que quedaban, ordenes por archivo, mouse, volante JogCon, 8 MB de RAM y restos de realidad virtual.
  Los reemplazos van en sfex_slim.c.
- Enhanced audio (segundo mezclador): LetramChi la saco el mismo dia.
- Vulkan (5.400 lineas) con PSX_ENABLE_VULKAN=OFF. Quedan OpenGL y software; una
  configuracion guardada con Vulkan abre en OpenGL.
- Rebobinar durante el juego (F8), con PSX_REWIND=OFF y el patch 0023, que lo deja
  apagado aunque estuviera guardado como activo. El codigo de psx_rewind.c sigue:
  de ahi cuelga la medicion de sfex_netbench.c, que se usara para GekkoNet.
  Retroceder dentro de una repeticion es otra cosa y sigue.
- La identidad de ejecucion no cambia: savestates y repeticiones siguen abriendo.
- Los archivos del launcher para otras consolas salen junto con el launcher: su
  codigo usa mas de 30 funciones de ellos.

## Etapa 3: sin lector de CD (src/port/sfex_cd.c, patch 0022)

- Todo lo que el juego hace con el CD pasa por su rutina 0x80144F98, una vez por
  cuadro. Esta hecha de nuevo en C: copia los archivos de una vez a la RAM y
  decodifica la musica y las voces (XA), que entran al SPU por donde entraban.
- El lector simulado queda solo para un archivo que no se pudiera copiar (respaldo,
  no visto).
- Antes, en red y al grabar o ver una repeticion se cargaba con los tiempos del
  lector. Ahora es directo siempre.
- Nada se guarda fuera de la RAM del juego. Una marca de 4 bytes (MARK) dice que
  el port lleva el CD; un estado que no la trae se adopta.
  Un savestate anterior, en cambio, se adopta: la musica sigue donde iba.
- **No tocar `spu.c` ni `cdrom.c` de psxrecomp**: forman parte de la "identidad de
  ejecucion" (Street_Fighter_EX2_Plus.execution.json). Si cambian, todos los
  savestates y repeticiones anteriores dejan de abrir. Lo mismo gte.cpp, pgxp.cpp y
  las demas de esa lista. Por eso el patch 0022 va en iso_reader_c.cpp. `spu.c` ya no
  se compila (etapa 6), pero la identidad se sigue calculando con el archivo
  (igual `cdrom.c`, `sio.c` y `gpu.c`).
- Comprobado (22 dic 2026): decodificador igual al de psxrecomp en 16.000 sectores;
  la rutina contra la original en un emulador (tools/prueba/cd_contra_original.py),
  108.600 cuadros: iguales salvo que el final de la pista se nota un cuadro antes, y
  pausar justo en ese final, que repite un segundo.

## Etapa 4: sin BIOS (src/port/sfex_kernel.c, patch 0025; 23 dic 2026)

- El port ya no trae OpenBIOS ni acepta la de Sony. El nucleo propio lee
  SLUS_011.05 de `data/`, lo pone en la RAM y salta a su inicio: el juego esta en
  pantalla en un cuarto de segundo (antes, varios).
- Responde lo que el juego pide: interrupciones, hilos, eventos, controles (leidos en cada
  VBlank por el puerto serie simulado) y memory card (contra memcard.c, con el aviso en el
  VBlank siguiente). Se hizo mirando el codigo de OpenBIOS (MIT, licencia en licenses/).
- Todo su estado vive en la RAM del juego (0x500-0x7FFF), asi que savestates,
  repeticiones y rollback lo guardan sin nada extra.
- Una llamada que no conoce se anota una vez en el log ("sfex: nucleo: llamada ...
  sin hacer") y devuelve 0. En las pruebas no salio ninguna.
- sfex_kernel_dispatch.c es el despachador que psxrecomp genera para una BIOS, sin
  la tabla de la BIOS. **Al actualizar psxrecomp hay que compararlo con el nuevo**
  (recompiler, generacion del dispatch de OpenBIOS).
- **Si cambia el comportamiento del nucleo, subir SFEX_KERNEL_ID** (el 0x53464B31 de
  sfex_kernel.h): sfex_kernel.c no entra en la identidad de ejecucion, y ese numero
  es lo que evita abrir un estado o una repeticion hechos con otro nucleo.
- La identidad de ejecucion cambio: los savestates y repeticiones anteriores no
  abren. El progreso y los Director si. Los estados van ahora en saves/states/
  (los viejos quedan, sin tocar, en saves/openbios/ o saves/scph1001/).
- Salen: la fila BIOS del launcher, `-Bios` de build.ps1 y la carpeta bios/.

## Etapa 5: todo el codigo compilado (aot/overlays.json; 23 dic 2026)

- El ejecutable del juego ya se traducia a C; los 86 modulos que carga del disco
  (personajes, menus, escenarios, Director...) se interpretaban. Ahora
  `psxrecomp_cli.py generate` los lee del disco y los traduce tambien
  (tools/aot_overlay_pipeline.py, `static`), y van dentro del .exe.
- aot/overlays.json dice cada archivo y donde se carga, siempre fijo: jugador 1
  0x8002C000, jugador 2 0x8006C000, ARCADE / DEMO / MENU / RECORD 0x80100000, escenarios y
  pantallas 0x80118000, CARD 0x80120000, BONUSLD 0x800AC800. `excluded_ranges` son
  tablas de datos al final (y al principio de PL18_1), con su suma.
- Interpretado en una pelea de Arcade: de 4,9 % a 156 instrucciones de 1.900
  millones. En las mismas pruebas avanza cerca de 25 % mas en igual tiempo.
- Costo: unos 535 MB en generated/, el .exe pasa de 23 a 82 MB (zip: +20 MB) y la
  primera compilacion tarda mas.
- **Un enganche del port en una funcion de estos modulos debe estar en game.toml,
  mod_function_entry_funcs**; interpretada bastaba con registrarlo.
- **Si el port cambia codigo del juego en memoria, esa version tambien hay que traducirla**:
  va en aot/overlays.json, `prepared_files` (metodo `patched_image`, patch 0029), con las
  palabras cambiadas o el desplazamiento. Hoy son dos casos: Camera Edit con 19 escenarios
  (sfex_jp_stage.c) y los 9 escenarios animados de Practice, movidos a 0x800C8000
  (sfex_practice_stage.c). Sin eso el juego se detiene con "unknown code address".
- La identidad de ejecucion no cambia: los estados de la etapa 4 abren. Sus
  repeticiones se ven, y en la probada la RAM termina igual, pero avisan "out of
  sync": la comprobacion incluye datos internos (ciclos, cache, codigo interpretado).
- Desde un .chd no se generan (la herramienta lee .cue): build.sh no lo acepta. Para jugar si sirve.
- 24 dic 2026: un informe de LetramChi mostro 1,7 millones de instrucciones interpretadas en
  14 puntos. Eran casos de `switch` a los que tambien se llega de corrido desde el caso
  anterior: el traductor los pasa por alto. tools/prueba/entradas_modulos.py los busca en
  las tablas de los 87 modulos: 199, mas 5 funciones chicas al final (formatear la tarjeta)
  y ST00.OVL (16 bytes). Van en aot/overlays.json (`dispatch_entries`, `entries`). En las
  pruebas, 0 instrucciones interpretadas. El ejecutable del juego no tenia faltantes.
- Una repeticion anterior a esto termina igual, pero la cache simulada difiere un momento:
  el veredicto ya no mira esa parte si la memoria y el ciclo final calzan.
- Lo que falta para no depender de psxrecomp al correr es la etapa 6.

## Etapa 6: controles, sonido y video (en curso)

### Controles en un hilo aparte (src/port/sfex_pads.cpp; 23 dic 2026)

- Problema: al conectar o desconectar un control el juego se congelaba unos segundos.
  SDL busca, abre y lee los controles dentro de SDL_PollEvent, en el hilo que dibuja, y
  Windows vuelve a recorrer todos los dispositivos. Misma causa y mismo arreglo que en
  Hyper SFA MAX y KOF XI: es transversal a los ports.
- Un hilo propio hace todo eso cada 1 ms y guarda una copia (botones, ejes, nombre,
  GUID); el juego y el menu F1 leen la copia. La vibracion se le pide al hilo.
- Sin parches: CMakeLists.txt antepone sfex_pads.h a main.cpp, imgui_impl_sdl3.cpp y
  psx_menu_controls.cpp, y ahi los nombres de SDL pasan a las funciones sfex_pads_*. Si
  psxrecomp empieza a usar otra funcion de controles de SDL, agregarla a esa lista.
- Mientras Windows busca (mas de 200 ms) los botones cuentan como sueltos, para que no
  quede uno apretado; el teclado sigue funcionando.
- El hilo arranca con el primer cuadro y para al cerrar la ventana del juego: el
  launcher y la pantalla de instalacion usan SDL directo.
- sfex_port.log: "control conectado / desconectado" y "Windows tardo N ms en revisar los
  controles".
- Prueba con un control virtual y busquedas forzadas de 2 y 1,5 s: antes el juego se
  detenia 2081 y 1543 ms; ahora no se detiene.

### Controles sin puerto serie (src/port/sfex_input.c; 23 dic 2026)

- Reemplaza sio.c de psxrecomp (3.700 lineas: puerto, multitap, mouse, pistola, JogCon
  y protocolo de la memory card) por 260. El nucleo copia botones y palancas directo a
  la memoria del juego en cada VBlank (read_pads en sfex_kernel.c).
- El juego no usaba el puerto: su unico acceso es escribir un 0 al iniciar.
- El juego no maneja vibracion, ni antes ni ahora: lee los controles con la funcion
  simple de la BIOS, que no la activa.
- La seccion de controles de un savestate conserva tamano y lugares (655 bytes), asi que los
  estados anteriores abren y KERNEL_ID no cambia. Una repeticion de la etapa 5
  termina con 0 paginas de RAM distintas, con el aviso "out of sync" (los
  tiempos internos cambian). Una nueva queda en sincronia.
- Al actualizar psxrecomp: si agrega funciones sio_*, el enlazado avisa cuales faltan.

### Sonido: mezclador propio (src/port/sfex_sound.c; 23 dic 2026)

- Reemplaza spu.c de psxrecomp (2.250 lineas, el chip completo). Medido en Arcade,
  Practice, Barrel, Bison II y Director: el juego usa 24 voces ADPCM con tono, volumen
  y envolvente, mas la musica (sfex_cd.c). Nunca pide reverberacion, ruido, modulacion,
  barridos, captura ni interrupciones.
- Si alguna pantalla pidiera algo de eso, sfex_port.log dice "el juego pidio un efecto
  de sonido que no esta": avisar y agregarlo.
- Prueba: tools/prueba/sonido/comparar.c pasa por el mezclador lo que el juego pidio
  (grabado con spu.c, con sus tiempos) y compara el resultado: 172 s, 12,3 millones de
  valores, 0 distintos.
- Los estados anteriores abren (mismo formato, en cero lo que no existe). Una repeticion
  anterior termina con 0 paginas de RAM distintas y aviso "out of sync".
- Las voces y bancos de sonido para mods de psxrecomp no estan: ningun mod del port los usa.

### Lector de CD (src/port/sfex_disc.c; 23 dic 2026)

- Reemplaza cdrom.c de psxrecomp (4.100 lineas). Los archivos y la musica ya eran del
  port (sfex_cd.c): el juego solo saluda al lector al iniciar (CdInit) y espera sus
  avisos. sfex_disc.c los da y deja montada la imagen o data/ para leer.
- Si un archivo no se puede leer ya no hay lector al que recurrir: se reintenta en cada
  cuadro y queda en sfex_port.log ("carga: no se pudo leer el sector").
- Pendiente: 1 de cada varias repeticiones nuevas avisa "out of sync" desde el cuadro 0
  (parte "core") aunque termina con 0 paginas distintas. Visto 1 vez en 4 grabaciones;
  no se sabe si ya pasaba antes. Buscar que dato no viaja en el estado (interrupts,
  timers, i-cache o bitmap de paginas).

### Video, parte 1: las ordenes de dibujo (src/port/sfex_gpu.c; 23 dic 2026)

- Reemplaza gpu.c de psxrecomp (9.100 lineas). El juego usa 20 ordenes de dibujo mas
  copias, envios de textura y ajustes; no lee de vuelta la memoria de video ni usa 24
  bits (si lo hiciera queda en sfex_port.log). Una funcion atiende todos los poligonos y
  otra todos los rectangulos. PGXP sigue igual.
- Las filas de arriba reveladas y las paginas enteras (parches propios de gpu.c) ahora
  viven aqui.
- sfex_gpu_none.c: 165 funciones de pantalla ancha y peliculas que psxrecomp aun
  consulta; responden "sin cambios". Se va con la base.
- Prueba: tools/prueba/video/armar.sh enlaza un ejecutable con los dos modulos, que
  corren a la vez y comparan cada llamada, cada respuesta y el estado en cada cuadro:
  11 millones de comparaciones (Arcade, Practice, bonus, Bison II, Director, menus;
  software y OpenGL), 0 distintas. Un error puesto a proposito aparece.
- Los estados anteriores abren.

### Video, parte 2: el dibujo con OpenGL (src/port/sfex_gl*.c; 23 dic 2026)

- Reemplaza gpu_gl_renderer.c (12.400 lineas) y otros seis fuentes de psxrecomp
  (hilos de dibujo, escenas intermedias, lotes) con 2.500 lineas:
  - sfex_gl.c: la memoria de video en la GPU, a la resolucion interna. Un solo formato
    de vertice y un solo programa para lo que tiene textura y lo que no, asi que van en
    el mismo lote. Un poligono que resta con textura va solo.
  - sfex_gl_present.c: la ventana (proporcion, paneles, scanlines, FXAA, bloom, textos,
    capturas, ultima imagen repetida en pausas).
  - sfex_gl_none.c: lo que main.cpp todavia pregunta (estereo, realidad virtual, cuadros
    inventados, pantalla ancha, otro hilo); se va con la base.
- Se quitaron del menu Render thread, Present thread y Automatic resolution. Eran para
  juegos mucho mas pesados. Un cuadro tarda entre 10 y 50 % menos en la maquina de
  pruebas, que dibuja por CPU.
- Internal resolution vuelve a andar en F1 (estaba gris: el menu buscaba un paquete que
  psxrecomp ya no trae). Cambia en vivo, sin reiniciar, y tiene "Match display".
- La resolucion maxima es la que entre en una textura de la placa (16x en una de
  16384). psxrecomp seguia mas arriba con una ventana aparte.
- Prueba: tools/prueba/video/cinta.c graba lo que el juego pide dibujar y lo repite en
  dos ejecutables; comparar.py compara cada imagen y la memoria de video. 90 cuadros de
  45 momentos (logos, menus, seleccion, Arcade, Practice, bonus, Bison II) con 24
  combinaciones de opciones: la imagen del juego es identica, salvo:
  - bloom: antes brillaban tambien los textos opacos de los menus, y no debian;
  - los paneles laterales, con la ventana mas chica que la resolucion interna, salian
    suavizados por un ajuste que quedaba puesto del cuadro anterior (hasta 18 de 255);
  - "seam fix" de PGXP (apagado y oculto): 27 puntos en 47 millones.
  Tambien identica con prueba de mascara y transparencias puestas al azar, que el juego
  no usa.
- Las repeticiones y los estados anteriores siguen igual.

Lo que sigue del video:

- gpu_sw_renderer.c (2.100 lineas, dibujo por CPU: queda para cuando no hay OpenGL y
  para la partida en red) y gpu_render.c (reparte entre los dos). Van con la base del
  programa, cuando se decida si el dibujo por CPU se queda.

### Base del programa, paso 1: segunda limpieza (23 dic 2026)

Medido con gcov (arranque, Arcade, Practice, bonus, seleccion, menus, guardar y cargar
estado, con OpenGL): de las 55.800 lineas con instrucciones que quedaban de psxrecomp
se ejecutan 12.400. No entraron en la medicion el launcher, ver una repeticion ni la red.

- Salen del build 26 archivos: Vulkan, dibujar en otro hilo, la segunda pasada de la
  escena, resolucion automatica, distancia de dibujo, texturas/textos/archivos de mods,
  capturas de prueba y medidores. Lo que el resto les pide esta en sfex_slim_more.c.
- Se quedan a proposito: crash_trace.c y freeze_heartbeat.c (informes si el juego se cae
  o se cuelga; el 25 dic los reemplazo sfex_crash.c), program_set_lock.c (que dos
  copias no escriban las mismas partidas guardadas).
- La identidad de ejecucion no cambia: estados y repeticiones siguen abriendo.

Orden de lo que sigue: 2) interior de la consola (memoria, GTE, DMA, interrupciones,
tiempos); 3) estados y repeticiones; 4) ventana, opciones, mods, launcher y arranque.

### Sin el juego en red de psxrecomp (23 dic 2026)

- Salen psx_netplay*.c, las salas, recomp-net, rbengine y libjuice: 17 archivos y tres
  bibliotecas. Lo que el resto pregunta esta en sfex_slim_net.c ("no hay partida"). El
  launcher ya no muestra NETPLAY. El que viene es con GekkoNet.
- La identidad de estados y repeticiones queda fija en src/port/sfex_execution.h. Antes
  la calculaba psxrecomp con sus fuentes: al apagar la red cambiaba y los estados viejos
  no abrian. Tocar gte.cpp y los demas de aquella lista ya no la cambia; lo que manda
  ahora es que el resultado sea el mismo.
- Antes de subir algo que saque archivos, compilar tambien para Windows (tools/prueba/README.md). El
  dibujo nuevo se subio sin hacerlo y no enlazaba.
- Quedan de psxrecomp en el ejecutable 107 archivos de runtime/src (79.900 lineas, con
  mucho que no se usa) y las bibliotecas "shared-cores".

### Base del programa, paso 2: interior de la consola (terminado el 24 dic 2026)

**Calculo 3D (src/port/sfex_gte.c; 24 dic 2026)**

- Reemplaza gte.cpp de psxrecomp (2.900 lineas) con unas 480. El juego usa 10 de las 22
  operaciones del GTE, en 17 variantes (contadas en el codigo generado). Si apareciera
  otra, sfex_port.log dice "3D: operacion ... que no estaba prevista".
- PGXP sigue igual, con su respaldo por posicion en pantalla: este build no lleva los
  avisos por instruccion (PSX_PGXP=1), asi que ese respaldo se usa.
- Prueba: tools/prueba/gte/comparar.sh pasa los mismos registros y operaciones al azar
  por los dos y compara los 64 registros y cada aviso a PGXP: 300 millones de pasos, 0
  distintos. Un error puesto a proposito aparece antes de los 2.000 pasos.
- Una pelea grabada con la version anterior queda en sincronia, con los mismos ciclos.

**Envio de datos y relojes (src/port/sfex_dma.c, sfex_timers.c; 24 dic 2026)**

- Reemplazan dma.c, dma_gpu_ll.c y timers.c (2.400 lineas) con unas 510. De los siete
  canales el juego usa tres: dibujo, sonido y la tabla de orden. Otro pedido queda en
  sfex_port.log ("dma: pedido que no estaba previsto") y se da por terminado.
- La lista de cada cuadro se lee directo de la memoria; antes se copiaba entera primero.
- Mismo formato en los estados (los lugares de los videos y del lector, en cero).
- Prueba: tools/prueba/dma/comparar.sh, pedidos al azar por los dos: 40 millones de
  pasos, 0 distintos en registros, estados, plazos, memoria y avisos.

**Interrupciones, tiempos e hilos (src/port/sfex_irq.c, sfex_time.c, sfex_threads.c;
24 dic 2026)**

- Reemplazan interrupts.c, psx_cycles.c, traps.c y psx_fiber.c (5.800 lineas) con unas
  840. sfex_time.c lleva el reloj y pone al dia los dispositivos en el ciclo de cada
  aviso; sfex_irq.c interrumpe al juego en cada fin de cuadro; sfex_threads.c pasa el
  turno entre los hilos del juego, y con el mismo camino carga estados y reinicia.
- El juego usa un solo recorrido: un aviso por cuadro, nunca uno dentro de otro. Si uno
  volviera a otro lugar, sfex_port.log dice "aviso atendido en ... vuelve a ...". Delante de un
  comando del GTE el aviso espera al bloque siguiente: el sistema vuelve despues del comando, a la
  mitad de un bloque, y el juego se cerraba (31 dic 2026, en el menu CONTINUE de Versus). Un
  SYSCALL o BREAK sin quien lo atienda detiene el juego con su direccion.
- Los estados llevan los mismos datos: los viejos abren.
- Prueba: aca no hay comparador al azar, porque el resultado depende del juego entero.
  Lo que se compara es una pelea grabada con la version anterior: 1.745 cuadros en
  sincronia, los 30 controles de memoria iguales y el mismo ciclo final (4.220.052.480).
  Ademas: estados viejos, reinicio desde el menu y una pelea nueva grabada y repetida.

**Memoria (src/port/sfex_memory.c; 24 dic 2026)**

- Reemplaza memory.c y kernel_patch_ranges.c (3.160 lineas) con unas 480: los 2 MB, el
  1 KB rapido, el reparto a los dispositivos y la vigilancia del codigo (si alguien
  escribe encima del programa, esa parte ya no corre traducida).
- Fuera: BIOS en archivo, 8 MB, memoria aparte para mods, aislar la cache, modos de
  prueba y arreglos de otros juegos. Un acceso que nadie esperaba queda en sfex_port.log
  ("memoria: ... no estaba prevista", con el PC); en las pruebas no aparecio ninguno.
- Prueba: tools/prueba/memoria/comparar.sh, accesos y consultas al azar por los dos: 100
  millones de pasos, 0 distintos en datos, ciclos, avisos, paginas y pedidos a los
  dispositivos. Peleas vieja y nueva en sincronia, con el mismo ciclo final.
- La velocidad no cambia de forma medible.

**Sin interprete ni cargador (src/port/sfex_code.c; 24 dic 2026)**

- Salen dirty_ram_interp.c, overlay_loader.c y siete archivos que dependian de ellos
  (11.350 lineas); quedan 168, la mayoria respuestas a lo que main.cpp y los informes de
  cierre preguntan. Todo lo que corre es C compilado: no hay con que interpretar.
- Que funcion va: el programa, o el modulo que este cargado en esa direccion. Eso se
  comprueba una vez con la suma de sus bytes y se recuerda hasta que alguien escriba
  encima de ese codigo (antes, hasta que cambiara cualquier variable de la misma pagina).
- Una direccion sin traducir cierra el juego diciendo cual ("unknown code address"). Antes
  de publicar un cambio de modulos: tools/prueba/entradas_modulos.py, "faltan 0".
- Pruebas: cuatro peleas (tres grabadas con versiones que interpretaban) en sincronia y con
  el mismo ciclo final, estados viejos, reinicio, los 9 escenarios de Practice y Camera
  Edit (carrusel 1, 19, 18 y pelea en el 10).

### Base del programa, paso 3: estados y repeticiones (24 dic 2026)

**Savestates (src/port/sfex_state.c)**

- Reemplaza boot_state.c, savestate.c, mod_snapshot.c, psx_rewind.c y gpu_vram_dirty.c
  (4.700 lineas) con unas 690. El archivo .pst es el mismo, bloque por bloque.
- El archivo se revisa entero antes de aplicar nada; danado o de otra version se rechaza y
  la partida sigue. Al abrir ya no se mira la firma del traductor (basta con la identidad de
  sfex_execution.h, el numero del nucleo y el juego).
- Prueba: un ejecutable con los dos codigos juntos guardo y cargo en el mismo instante:
  bytes identicos, comprimidos y sin comprimir, en cinco estados viejos y cuatro nuevos.
- sfex_netbench.c (SFEX_NET_BENCH=1) vuelve a medir: habia quedado sin su gancho al cambiar
  las interrupciones. Guardar en memoria: 0,8 ms, 3,6 MB (maquina de pruebas).

**Repeticiones (src/port/sfex_record.c)**

- Reemplaza replay_session.c, replay_file.c, replay_identity.c, replay_frontend.cpp,
  replay_checkpoint.cpp, replay_input_scope.c, replay_recording_policy.c, mod_builtin_replay.c
  y netplay_state_digest.c (2.780 lineas) con unas 740. sfex_replay.c (cuando grabar, nombres, visor) no cambia.
- Mismo archivo .psxrpl: las viejas se ven, y las nuevas se abren con la version anterior.
- Grabando, cada segundo se calculaba la firma de los 2 MB de memoria, aunque solo se usa la
  ultima. Ahora se guarda una copia y la firma se calcula al terminar. Tampoco se lee el .exe
  completo para anotar su firma en la primera grabacion.
- Sale el aviso "Replay from a different build": se comprueba al final, que es lo que importa.
- Sale el paquete Playable Replays (grabar desde el arranque); el port tiene las suyas.
- Pruebas: cinco peleas en sincronia; ocho archivos danados o de otro juego, rechazados con su
  motivo; TAKE OVER de P1 y P2; cargar un estado mientras graba deja guardado lo jugado.

**Teclas del port**: desde el 14 dic (Loading... desde el primer cuadro) el menu F1 se quedaba con
las teclas: Esc, los atajos del visor y F2 / F4 de Practice no llegaban. sfex_hooks_ensure
las toma de nuevo en cada cuadro.

### Base del programa, paso 4: ventana, opciones, mods, launcher y arranque

**Parte 1: sin launcher (24 dic 2026)**

- Sale el submodulo recomp-ui (90.000 lineas) y sus parches. Del menu F1 quedan unas 7.000
  en src/menu/ (panel, opciones, controles; licencia MIT al lado) y la biblioteca imgui en
  src/third_party/imgui/.
- main.cpp de psxrecomp sale del build. Su lugar lo toma src/port/sfex_host.cpp: el mismo
  codigo sin el launcher, las salas en red, Vulkan, depuracion ni funciones que nadie
  llama. 25.654 -> 16.450 lineas. Sigue siendo codigo de psxrecomp, ahora en el port y
  recortable; no es todavia una version propia.
- En el menu F1 sale LAUNCHER. El .exe siempre entra directo al juego y pide el disco solo si
  faltan los archivos de data/. `--launcher` se ignora; `--no-launcher` sigue valiendo.
- Lo que solo se cambiaba en el launcher: las teclas de atajos van en config.ini ([KeyMap]) y el
  dibujo por software en settings.toml (`renderer = "software"`) o con `--renderer software`.
- El paquete ya no lleva las letras e imagenes del launcher (assets/).

**Parte 2: sfex_host.cpp a menos de 10.000 lineas (24 dic 2026)**

- 16.450 -> 9.920 lineas. Salen: el juego en red de psxrecomp, varios discos, consolas de otras
  regiones y placas arcade, eleccion de BIOS (el sistema es del port), pantalla ancha interna
  (la imagen es siempre 4:3), raton, pistola y volante, resolucion automatica, dibujo en otro hilo,
  precarga de modulos, medidores y unas 80 variables de entorno PSX_* de prueba. Siguen
  PSX_HEADLESS, PSX_HIDDEN_WINDOW y PSX_GAME_MODE.
- Se hizo con el arbol de Clang: se marca lo que en este port tiene respuesta fija ("hay partida en
  red" -> no) y se borran las ramas que no pueden correr; despues, las funciones sin uso
  segun el enlazador.
- Salen tambien 11 archivos de psxrecomp y unas 700 respuestas "apagadas" de src/port
  (sfex_slim*.c, sfex_gpu_none.c, sfex_gl_none.c) que ya nadie pregunta.
- Salen los mods de fabrica Fast Loading, CD Speed y Bezel: desde que el juego lee de data/
  no aceleraban nada. El catalogo queda solo con sfex.port.
- Pruebas contra el ejecutable anterior: tres repeticiones en sincronia, estados viejos, menu
  F1 igual en todas sus paginas, remapeo, reinicio, primer arranque, Esc, visor y TAKE OVER.

**Parte 3: las opciones son del port (24 dic 2026)**

- `src/port/sfex_options.cpp` (unas 750 lineas) reemplaza el sistema de mods de psxrecomp:
  mod_runtime, mod_packages, iso_reader_c, legacy_player_settings, los reemplazos de funciones,
  los "sitios inmediatos" y la biblioteca recomp-mod-core, unas 13.500 lineas que servian para
  instalar, comprobar y mezclar paquetes. Aqui habia uno solo, el nuestro.
- La lista de opciones, con sus textos, esta en ese archivo (`features()`). Ya no hay
  `mods/preloaded` ni `mods/bundled`, y el paquete para testers no los lleva.
- Lo elegido sigue en `mods/state.toml`, con el mismo formato: nadie pierde sus opciones. Un valor
  que no existe se ignora; antes el juego no arrancaba.
- El orden en que se activan las funciones es el de la lista y no hay que cambiarlo: las
  repeticiones grabadas dependen de el.
- Salen las funciones Fast loading y Fast CD drive, que ya no hacian nada, y las conversiones de
  ajustes de versiones de principios de diciembre.
- Pruebas contra el ejecutable anterior: cuatro repeticiones en sincronia, estados viejos, todas las
  paginas de F1 iguales pixel a pixel, mismas opciones guardadas partiendo de las de fabrica y de
  otras cambiadas, y cambios en vivo.

**Parte 4: los ajustes son del port (24 dic 2026)**

- `src/port/sfex_settings.cpp` (unas 350 lineas) reemplaza config_loader, host_enhancements y las
  paginas de ajustes del launcher de psxrecomp, unas 6.500 lineas. Una sola tabla dice cada ajuste,
  su valor de fabrica, que valores acepta y como se muestra en F1.
- **El juego ya no lee game.toml.** Queda solo para traducir el codigo del disco, y el paquete no
  lo lleva. Tampoco game_options.toml, que estaba vacio. Sale la opcion `--game`.
- `settings.toml` sigue igual para el jugador: se leen los archivos de antes y al guardar quedan solo
  las claves que se usan. Una linea mala se salta; antes se descartaba el archivo entero. Se escribe
  aparte y se cambia de una vez, asi un corte al guardar no lo deja a medias.
- La carpeta de disc/ y saves/ se decide como antes (`game_root`): la del ejecutable en el paquete, la
  raiz del repositorio al desarrollar.
- sfex_host.cpp baja a unas 8.800 lineas: salen la eleccion de idioma, varios discos, supersample,
  resolucion automatica y las filas de aspecto de paquetes que no existen.
- game.toml conserva por ahora lo que nadie lee: cambiarlo obliga a traducir todos los modulos otra
  vez. Se recorta en el orden final.
- Pruebas contra el ejecutable anterior: settings.toml viejo con todo cambiado (mismo registro, mismas
  paginas, mismos valores guardados), repeticiones, estados, primer arranque.

**Parte 5: los informes de fallo son del port (25 dic 2026)**

- `src/port/sfex_crash.c` (unas 370 lineas) reemplaza crash_trace, freeze_heartbeat, freeze_dump_policy,
  starvation_ring, start_refusal y execution_counts, unas 3.250 lineas. Con esto termina el paso 4.
- **Jugando no se escribe nada en el disco.** Antes, en Windows, psx_freeze_heartbeat.json se escribia de
  nuevo 10 veces por segundo, y al cerrar se armaba siempre psx_last_run_report.json.
- Si el juego se cae queda `sfex_crash.txt`; si no avanza por 6 segundos, `sfex_freeze.txt`, que se borra
  si despues sigue. Son texto corto: que paso, version, cuadro, registros del juego, los ultimos
  mensajes y las llamadas del programa. No llevan la carpeta del jugador.
- Las llamadas van como `archivo+posicion`. Para ponerles nombre hace falta el .map de ese mismo build:
  la base del .exe es 0x140000000, asi que se busca 0x140000000 + posicion.
- El motivo de un cierre normal y el de un arranque que no pudo seguir van a sfex_port.log.
- Sale PSX_EXECUTION_COUNTS: el codigo traducido sumaba instrucciones en unos 190.000 lugares, solo para
  ese informe. El ejecutable baja 2 MB; en velocidad no se nota.
- Pruebas: caida, desborde de pila, abort, error interno, cuelgue que sigue, cuelgue que no, y pausa, en
  Linux y en Windows con wine. El desborde de pila solo en Linux: wine no lo avisa a los programas.
- Quedan de psxrecomp, sin contar bibliotecas, 48 archivos y unas 13.200 lineas (eran 53 y 16.300). Sigue el paso 5, el orden final.

**Paso 5, orden final: lo que se ve (25 dic 2026)**

- Icono propio (`assets/icon.svg` y `.ico`), dentro del .exe; ya no hay un PNG suelto. En otros sistemas lo
  pone `src/port/sfex_icon.cpp`.
- Sin el nombre de psxrecomp: titulo de ventana, encabezados de keybinds.ini e input.ini, mensajes de
  sfex_host.cpp. `sfex_keybinds.c` es el psx_keybinds.c de psxrecomp con el texto cambiado.
- El paquete baja de 21 a 14 archivos: fuera el icono, psx_game_version.txt y las licencias de
  bibliotecas que el .exe no lleva.
- Se queda a proposito licenses/psxrecomp-LICENSE y PERMISSIONS: su licencia lo pide mientras haya codigo suyo.

**Paso 5: instrucciones de compilacion propias (25 dic 2026)**

- `CMakeLists.txt` (210 lineas) ya no usa runtime.cmake de psxrecomp (3.300, mas 30 archivos de cmake). Lista
  lo que se compila; antes se partia de todo lo de psxrecomp y se quitaba (SFEX_SLIM_OUT).
- De las diez bibliotecas internas de psxrecomp quedan 8 archivos sueltos, los que el ejecutable usaba.
  Salen libwebp, OpenSSL y las demas. El .exe ya no necesita ninguna DLL aparte.
- Salen codegen_setup.c/.h y tools/prueba/win_simbolos.py, que servian para lo anterior.
- Las definiciones del compilador son las mismas que cambian el resultado: estados y repeticiones siguen
  abriendo.

### Paso 5: los archivos que quedaban, primer lote (25 dic 2026)
- De 53 archivos de psxrecomp quedan 17. Salen 36 (unas 4.400 lineas) y sfex_host.cpp baja otras 1.700.
- Nuevos: `sfex_clock.c` (esperar el cuadro siguiente, contador de cuadros mostrados) y `sfex_hash.c`
  (SHA-256 y CRC-32: habia tres copias de la primera). Lo demas entro en archivos que ya estaban: el
  comienzo del juego y llamar a sus funciones en sfex_kernel_dispatch.c; la memoria de instrucciones y el
  paso de la pantalla en sfex_time.c; escribir en su memoria y comparar el programa en sfex_memory.c.
- Ya no hay "BIOS elegida": el nucleo es uno, sin registro ni respaldo.
- Controles: siempre digitales (el juego ignora los analogicos). Antes un control puesto en "analog" perdia
  la palanca, y uno reconocido como volante se presentaba como JogCon. El filtro de botones del port
  (`sfex_pad_filter`) y el dummy de Practice (`sfex_training_p2`) se llaman directo, sin registro de mods.
- Salen: el menu de respaldo sin OpenGL (3 ajustes; ahora un aviso), Ctrl+C para "reinsertar" el disco,
  boton Analog, vibracion de volantes, y la entrada de prueba por red.
- El titulo con FPS ahora cuenta tambien los cuadros mostrados con OpenGL (daba 0).

### Paso 5: sonido, guardado, avisos y teclas (25 dic 2026)
- De 17 archivos de psxrecomp quedan 8.
- `sfex_audio.c`: la reserva entre el juego y el parlante. Mismo metodo que antes; en una comparacion de
  14,7 millones de muestras (reserva vacia y desbordada incluidas) no hubo ninguna distinta.
- `sfex_saves.cpp` tiene ahora las dos tarjetas en memoria: ya no pasa por memcard.c ni hay "carpeta" que
  registrar. `sfex_file.c` escribe un archivo entero o nada (al lado, al disco, y recien ahi reemplaza).
- `sfex_osd.c`: avisos, barra de volumen y visor de estados (F7). `sfex_hotkeys.c`: [KeyMap] de config.ini.
  `sfex_overlay.c`: pausa, camara lenta, quien dibuja encima y reabrir el ejecutable.
- Salen de config.ini las acciones que no hacian nada: AnalogMode, OpenLauncher, MouseCapture, CaptureMark
  y Rewind. Si estan escritas, se ignoran.
- Salen de settings.toml memcard.enable1 / enable2: las ranuras estan siempre (los .mcs las llenan).

### Paso 5: el disco (25 dic 2026)
- De 8 archivos de psxrecomp quedan 4, todos de dibujo: gpu_render, gpu_sw_renderer, pgxp, pgxp_session.
- `sfex_image.cpp` lee el disco: .bin, .cue (y su .bin, aunque lo hayan renombrado junto con el .cue), .chd o
  data/. `sfex_folder.h` es el formato de data/ (antes en el patch 0021). Comparado con el lector anterior
  en .cue, .chd y data/: los 190.104 sectores, los 384 archivos y la firma son iguales.
- `sfex_data_choose` y `sfex_setup_run` se llaman directo, sin registro de proveedores.
- Un disco que no sirve se rechaza siempre y dice por que. Antes, uno sin indice se probaba igual, y un .iso de
  2048 bytes por sector (que no tiene musica ni voces) se aceptaba.
- Salen: juegos de varios discos, .sbi, pistas de audio, .car / .iso, y la region PAL / JP.

### Paso 5: el dibujo (25 dic 2026)
- **Ya no se compila ningun archivo de fuente de psxrecomp.** Salen los cuatro que quedaban (5.100 lineas).
- `sfex_draw.h` es la lista de lo que sabe hacer quien dibuja; la cumplen `sfex_gl.c` (OpenGL) y `sfex_soft.c`
  (CPU, para cuando no hay OpenGL). sfex_gpu.c los llama directo.
- `sfex_soft.c` da los mismos pixeles que gpu_sw_renderer.c en las cuatro escalas (tools/prueba/dibujo.c:
  40.000 ordenes al azar por escala). No filtra texturas: en este juego tampoco lo hacia.
- `sfex_exact.c`: la opcion PGXP. pgxp.cpp seguia los registros de la CPU; este juego guarda sus vertices
  directo del chip, asi que basta con recordar esa copia. 10 millones de pasos al azar sin diferencias
  (tools/prueba/exacto). Con PGXP activo, la imagen de tres repeticiones (dos con OpenGL, una por CPU) es
  igual pixel por pixel en los cuadros comparados.
- En la presentacion salen las peliculas de 24 bits, la pantalla ancha propia de psxrecomp y las vistas por
  jugador en red. Salen tambien mas de 120 funciones de relleno que solo pedian los archivos que ya no estan;
  lo que queda esta en `sfex_slim.c`.

### Paso 5: las cabeceras (25 dic 2026)
- **El ejecutable ya no usa nada de psxrecomp al compilar**: ni fuentes, ni cabeceras, ni bibliotecas. De unas
  117 cabeceras se pasa a 15 nuevas y cortas en `src/port/`, solo con lo que este juego usa.
- `src/game/` tiene los tres nombres que pide el codigo traducido; los tres llevan a `src/port/sfex_cpu.h`:
  la CPU, leer y escribir memoria, sumar tiempo. Sin depurador ni modos que aca no se usaban, el ejecutable
  de Linux baja de 101 a 80 MB (con sus simbolos).
- libchdr viene en `src/third_party/libchdr`. psxrecomp queda como herramienta: traduce el disco a C, y nada mas.
- De 29 parches queda uno, el del traductor, y `game.toml` solo tiene lo que el traductor lee. Con eso los 375
  archivos C salen iguales, byte por byte.
- El paquete baja a 12 archivos (sale la licencia de toml11, que ya no se usa).
- Sale la pistola (GunCon) de keybinds.ini. Si un archivo la tiene escrita, se ignora.
- Comprobado contra la version anterior: imagen igual pixel por pixel en cinco cuadros de dos repeticiones
  (OpenGL y por CPU), y tres repeticiones que terminan en el mismo ciclo.

### Paso 5: limpieza de lo que el juego no usa (25 dic 2026)
- `sfex_host.cpp` baja de 5.567 a unas 4.000 lineas. Salen la red de psxrecomp, saltar videos, la pantalla
  ancha interna, mouse, pistola, rebobinado, las medidas de rendimiento y la prueba de OpenGL sin ventana.
- Sale `recomp_launcher.h` (3.400 lineas: la interfaz del launcher, con lobby, cuentas y catalogo de mods).
  El menu F1 usaba 15 datos de ella: quedan en `src/menu/menu_data.h`.
- El contrato entre el menu y el programa (`PsxMenuHost`) pierde los cambios de disco y las versiones.
- Los ajustes de video son cuatro (pantalla completa, quien dibuja, resolucion, vsync) y se aplican en
  `video_apply`.
- Sale el modo del control de settings.toml (`controller.pN_mode`): siempre fue digital. Si esta escrito,
  se ignora.
- Salen las capturas PNG que pedia el depurador de psxrecomp (`sfex_png.c`).

### Arranque

En cada apertura psxrecomp volvia a leer los 447 MB de data/ para calcular su firma
(3,7 s en la maquina de pruebas). Ahora se usa la firma que ya trae disc.map,
comprobada al crear la copia; al abrir se revisa el tamano de cada archivo. Desde un
.cue no cambia nada.
