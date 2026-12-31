# Street Fighter EX2 Plus: port nativo para PC

**Street Fighter EX2 Plus** (PlayStation, USA, `SLUS-01105`) como juego de PC. No es un
emulador: el código del disco se traduce a C y se compila, y el video, el sonido, los controles
y los guardados son del port.

**Necesitas tu propio disco.** Este repo no trae archivos del juego, y no hace falta una BIOS de PlayStation.

![Pelea en la ventana 16:9, con el historial de botones a los lados](docs/capturas/pelea.jpg)

| Sistema | Estado |
|---|---|
| Windows 10 / 11 (64 bits) | Es la versión que se juega y se entrega a los testers |
| Linux | Compila y se usa para las pruebas de desarrollo; no hay paquete |
| macOS | Sin probar |

**Lo principal:** [juego en red](#juego-en-red) con un código de 6 letras · [imagen completa y nítida](#imagen) ·
[medidor de cuadros](#entrenamiento) · [repeticiones](#repeticiones) · [contenido japonés y del arcade](#contenido) ·
sin pantallas de carga

## Qué trae

### Juego en red

Dos personas en la misma casa o en países distintos, con rollback
([GekkoNet](https://github.com/HeatXD/GekkoNet)). Sin cuenta y sin abrir puertos. **Está en pruebas.**

1. Uno abre **F1 > NETPLAY > Create a room**. El código de 6 letras queda copiado: se lo manda al otro.
2. El otro elige **Join with a code** y lo escribe o lo pega.
3. El menú va diciendo qué falta y **se abre solo cuando llega el rival** (en plena pelea avisa, y se abre al terminar).
   P1 tiene que pasar una vez por MODE SELECT. Cuando los dos eligen **READY**, la partida empieza en MODE SELECT, con el juego
   tal como lo tiene P1. P1 elige el modo.
4. P1 puede elegir un set en **Match set**: FT3, FT5 o FT10. Cuentan las peleas de VERSUS, el panel muestra cuánto
   falta y, al completarlo, los dos vuelven a la sala con el resultado.
5. Al salir de la partida los dos vuelven a la sala, listos para otra, sin crear otro código.

![A la izquierda, la sala con su código; a la derecha, con el rival ya listo](docs/capturas/salas.jpg)

- El retraso de los botones se ajusta solo según el ping, o se fija a mano.
- Los paneles muestran el nombre y los botones de los dos jugadores en los dos PC.
- F3 muestra los FPS, el ping, el retraso y el rollback.
- Los dos necesitan la misma versión del port. No hay que abrir puertos: con un router
  estricto el juego busca cómo pasar. Si los dos lo son y ninguno abre el puerto, no conecta, y lo avisa.

![La misma pelea en red, vista por P1 y por P2](docs/capturas/enlinea.jpg)

*La misma pelea en los dos lados.* Cómo funciona: [NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md).

### Como juego de PC

- Al abrir el `.exe` se entra directo al juego, sin pantallas de carga. La primera vez pide el
  disco y copia los archivos; después la imagen ya no hace falta.
- El progreso se guarda y se carga solo, con una copia de respaldo. Se puede traer desde la memory card de
  un emulador (`.mcd`, `.mcr` o `.mcs`) y llevarlo de vuelta.
- Portable: guardados, ajustes y controles quedan en la misma carpeta.
- Reiniciar el juego es inmediato y no cierra la ventana.
- Estados guardados, con guardado y carga rápidos.

### Imagen

- **Imagen completa, como en el arcade.** En PlayStation el juego no dibuja las 12 líneas de arriba y
  deja una franja negra. El port las dibuja. Y muestra la imagen con sus proporciones, sin estirarla a 4:3
  (quedaría un 5 % más alta). Viene siempre así.

![El mismo cuadro como en PlayStation, con la franja negra, y en el port](docs/capturas/comparativo.jpg)

*El mismo cuadro. La imagen de PlayStation está hecha con el port, a la resolución de la consola y sin esas líneas.*

- Ventana 16:9 con paneles laterales (historial de botones, personaje y victorias), o 4:3 clásica.
- Tres estilos listos: *Faithful* (como la consola), *Best* (suave y detallado) y *Modern*, el de fábrica
  (4x, 2D nítido y 3D estable).
- O cada ajuste por separado: resolución interna, corrección del 3D (PGXP), suavizado,
  scanlines y televisor CRT. Están en el menú F1 y se aplican al momento, sin reiniciar.
- En notebooks con dos tarjetas de video se elige cuál usar (*Graphics card*: Auto, Integrated o Dedicated).

![El mismo cuadro con Faithful, Best, Modern y el filtro CRT con scanlines](docs/capturas/estilos.jpg)

*El mismo cuadro en los tres estilos, y Modern con filtro CRT y scanlines.*

![Menú F1, página de video](docs/capturas/menu.jpg)

### Controles

- Baja latencia: los botones se leen justo antes de calcular cada cuadro y la imagen se muestra apenas está lista.
  Medido en un notebook, 2,4 ms desde que se lee el control hasta que el port entrega la imagen (no incluye el
  control, el propio juego ni la pantalla).
- Cada jugador elige su dispositivo y sus botones. *Quick remap* asigna los seis golpes en orden y *Test
  controller* muestra en un panel arcade lo que recibe el juego.
- Se puede conectar y desconectar un control jugando; un aviso lo dice.

![A la izquierda, Test controller; a la derecha, la lista de repeticiones](docs/capturas/menus.jpg)

### Contenido

- Todos los personajes y modos disponibles desde el inicio. Se puede apagar para desbloquearlos jugando.

![Selección de personajes, con todos disponibles](docs/capturas/personajes.jpg)

- De la versión japonesa: la sangre, la voz del Tiger Genocide de Sagat y el escenario de Shadowgeist
  que la americana quitó.
- Del arcade: los clones de Shadowgeist en su Meteor Combo.
- Retadores secretos siempre, opcional: Shadowgeist, Kairi y Bison II aparecen sin cumplir sus condiciones.
- Director: cada grabación queda en su propio archivo, 7 por ranura. Ya no se llena la memory card.

![Pelea contra Bison II](docs/capturas/bison2.jpg)

### Entrenamiento

- Medidor de cuadros (se enciende en el menú): arranque, cuadros activos, recuperación y total de cada golpe, los
  de varios impactos por partes, como `3(4)2`, y la ventaja: celeste a favor, roja en contra. Sirve también al ver
  una repetición cuadro a cuadro y con el rival grabado.
- Golpes, daño y porcentaje del último combo de cada jugador.
- Historial de botones con nombres de arcade (LP MP HP LK MK HK) o símbolos de PlayStation.
- Grabar al rival en Practice, hasta 60 segundos, y reproducirlo una vez o en bucle.
- Practice en cualquiera de los 19 escenarios.

![Medidor de cuadros en Practice](docs/capturas/medidor.jpg)

### Repeticiones

- Graba solas las peleas de Arcade, Versus, Practice, Director y VS Bison II, y conserva las últimas 50. Parte
  apagado: menú F1 > REPLAYS > Save replays.
- **Rebobinar**: mantén izquierda y la pelea retrocede, hasta el inicio si quieres. Un toque es un cuadro atrás.
- Pausa, avance por cuadro, velocidad de 1/4x a 4x y salto de round.
- **TAKE OVER**: tomar el control de un jugador en plena repetición. L3 o F8 vuelve a ese momento para intentarlo
  de nuevo, las veces que quieras.
- Se pueden compartir con otros jugadores que tengan la misma versión.

## Jugar

Con el paquete para testers (`SFEX2Plus-...-windows-x64.zip`):

1. Descomprime la carpeta donde quieras.
2. Abre `Street_Fighter_EX2_Plus.exe`.
3. Elige tu disco: `.cue` con su `.bin`, o `.chd`. Se copian unos 420 MB una sola vez.

El manual completo va dentro del paquete: [LEEME.txt](packaging/LEEME.txt) (español) y
[README.txt](packaging/README.txt) (inglés).

### Teclas

| Tecla | Qué hace |
|---|---|
| F1, o SELECT + START en el control | Menú: opciones, controles, repeticiones, reiniciar y salir |
| Esc | Salir (pregunta antes) |
| F11 o Alt+Enter | Pantalla completa |
| F5 / Shift+F5 / F7 | Guardar estado / cargarlo / ver los estados |
| Tab / F9 | Avance rápido: mantener / dejar puesto |
| F3 | FPS; en red, también ping, retraso y rollback |
| F6 | Filtro de pantalla (scanlines o CRT) |
| F8 (L3) | Tras un TAKE OVER: volver al momento en que tomaste el control |
| F4 / F2 (L3 / R3) | En Practice: grabar al rival / reproducirlo |

La lista completa está en el menú, en SYSTEM > Keyboard shortcuts.

Teclado de fábrica del jugador 1; se cambia en el menú, en CONTROLS:

| Flechas | Z | A | W | X | S | R | Enter | Shift derecho |
|---|---|---|---|---|---|---|---|---|
| Moverse | LP | MP | HP | LK | MK | HK | START | SELECT |

## Compilar

En Windows, con [MSYS2](https://www.msys2.org) instalado en `C:\msys64`, desde PowerShell en la
carpeta del repo:

```powershell
.\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
```

En Linux: `./build.sh "/ruta/Street Fighter EX2 Plus (USA).cue"`.

Para compilar hace falta el `.cue` con sus `.bin`; el `.chd` sirve solo para jugar. El ejecutable queda en
`build-release/` y el paquete para testers en `dist/`. La primera vez tarda varios minutos.
Pasos, opciones y problemas comunes: [docs/COMPILAR.md](docs/COMPILAR.md).

## Cómo está hecho

El punto de partida fue [psxrecomp](https://github.com/mstan/psxrecomp), que traduce juegos de PS1 a C.
Hoy solo se usa para eso: traducir el juego desde tu disco, una vez, al compilar. Todo lo que corre es del
port: el núcleo que reemplaza a la BIOS, la memoria y los tiempos, el cálculo 3D, el dibujo, el sonido, la
lectura del disco, los controles, los guardados, las repeticiones y las opciones. Algunas partes empezaron
como código de psxrecomp y conservan su licencia. El recorrido está en [docs/NATIVO.md](docs/NATIVO.md).

| Carpeta | Qué tiene |
|---|---|
| `src/port/` | El port |
| `src/game/` | Lo que incluye el código traducido |
| `src/menu/` | El menú F1 y los archivos de controles |
| `src/net/` | El juego en red: salas por código, conexión cifrada y rollback |
| `server/` | El servidor de códigos (Cloudflare) |
| `aot/`, `seeds/`, `symbols.toml`, `game.toml` | Lo que necesita el traductor |
| `assets/` | El ícono |
| `patches/` | Un cambio propio al traductor |
| `packaging/` | Textos del paquete para testers |
| `tools/` | Paquete, imágenes, pruebas e investigación del juego |
| `psxrecomp/`, `third_party/` | Submódulos: el traductor y GekkoNet |

`python tools/imagenes/extraer.py` saca todas las imágenes de tu disco, clasificadas, y arma
`imagenes/index.html` para verlas en el navegador.

**Documentos**

| Documento | De qué trata |
|---|---|
| [NATIVO.md](docs/NATIVO.md) | El camino hacia un juego sin psxrecomp: qué se hizo, paso a paso |
| [ROADMAP.md](docs/ROADMAP.md) | Qué sigue |
| [COMPILAR.md](docs/COMPILAR.md) | Compilar y armar el paquete |
| [MENU.md](docs/MENU.md) | Menú, teclas y opciones |
| [NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md) | Juego en red: cómo se usa, cómo funciona y cómo se prueba |
| [US_VS_JP.md](docs/US_VS_JP.md) | Diferencias entre las versiones americana y japonesa |
| [RAM_MAP.md](docs/RAM_MAP.md) | Mapa de la memoria del juego |
| [MANTENIMIENTO.md](docs/MANTENIMIENTO.md) | Submódulos y parches |

## Si algo falla

Avisa contando qué estabas haciendo, y adjunta estos archivos de la
carpeta del juego: `sfex_port.log` y `sfex_port.old.log`. Si el juego se cerró solo, también
`sfex_crash.txt`; si se quedó pegado, `sfex_freeze.txt`.

## Licencias

- Street Fighter EX2 Plus es de Capcom y Arika. Este proyecto no tiene relación con ellos.
- psxrecomp: PolyForm Noncommercial 1.0.0 con [permisos adicionales](https://github.com/mstan/psxrecomp/blob/master/PERMISSIONS.md).
  **El port tiene que ser gratis.** `src/port/sfex_host.cpp` nació de su `main.cpp` y lleva la misma licencia.
- `src/menu` (de recomp-ui) e imgui: MIT, con su licencia al lado.
- `src/net/room` (salas por código): AGPL-3.0; viene de KOF XI United, de los mismos autores.
- GekkoNet: BSD-2-Clause. Monocypher (cifrado del juego en red): BSD-2-Clause o CC0.
