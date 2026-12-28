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

El juego en red (rollback, con [GekkoNet](https://github.com/HeatXD/GekkoNet)) está en pruebas:
**F1 > NETPLAY**, uno crea una sala y le manda el código de 6 letras al otro, en la misma casa o en otro
país. Sin cuenta ni abrir puertos. Ver
[NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md).

## Qué trae

**Como juego de PC**

- Al abrir el `.exe` se entra directo al juego, sin pantallas de carga. La primera vez pide el
  disco y copia los archivos; después la imagen ya no hace falta.
- El progreso se guarda y se carga solo, con una copia de respaldo. Se puede traer desde la memory card de
  un emulador (`.mcd`, `.mcr` o `.mcs`) y llevarlo de vuelta.
- Portable: guardados, ajustes y controles quedan en la misma carpeta.
- Reiniciar el juego es inmediato y no cierra la ventana.
- Estados guardados, con guardado y carga rápidos.

**Imagen**

- **Imagen completa, como en el arcade.** En PlayStation el juego no dibuja las 12 líneas de arriba y
  deja una franja negra. El port las dibuja. Y muestra la imagen con sus proporciones, sin estirarla a 4:3
  (quedaría un 5 % más alta). Viene siempre así.

![El mismo cuadro como en PlayStation, con la franja negra, y en el port](docs/capturas/comparativo.jpg)

*El mismo cuadro. La imagen de PlayStation está hecha con el port, a la resolución de la consola y sin esas líneas.*

- Ventana 16:9 con paneles laterales (historial de botones, personaje y victorias), o 4:3 clásica.
- Tres estilos listos: *Faithful* (como la consola), *Best* (suave y detallado) y *Modern*, el de fábrica
  (4x, 2D nítido y 3D estable).
- O cada ajuste por separado: resolución interna, corrección de texturas y vértices (PGXP), suavizado,
  filtros CRT y scanlines. Están en el menú F1, con el juego abierto.

![Menú F1, página de video](docs/capturas/menu.jpg)

**Controles**

- Baja latencia: los botones se leen justo antes de calcular cada cuadro.
- Cada jugador elige su dispositivo y sus botones. *Quick remap* asigna los seis golpes en orden y *Test
  controller* muestra en un panel arcade lo que recibe el juego.
- Se puede conectar y desconectar un control jugando; un aviso lo dice.

**Contenido**

- Todos los personajes y modos disponibles desde el inicio. Se puede apagar para desbloquearlos jugando.
- De la versión japonesa: la sangre, la voz del Tiger Genocide de Sagat y el escenario de Shadowgeist
  que la americana quitó.
- Del arcade: los clones de Shadowgeist en su Meteor Combo.
- Retadores secretos siempre, opcional: Shadowgeist, Kairi y Bison II aparecen sin cumplir sus condiciones.
- Director: cada grabación queda en su propio archivo, 7 por ranura. Ya no se llena la memory card.

**Entrenamiento**

- Medidor de cuadros con la ventaja al golpear y al bloquear (se enciende en el menú).
- Golpes, daño y porcentaje del último combo de cada jugador.
- Historial de botones con nombres de arcade (LP MP HP LK MK HK) o símbolos de PlayStation.
- Grabar al rival en Practice, hasta 60 segundos, y reproducirlo una vez o en bucle.
- Practice en cualquiera de los 19 escenarios.

![Medidor de cuadros en Practice](docs/capturas/medidor.jpg)

**Repeticiones**

- Graba solas las peleas de Arcade, Versus, Practice, Director y VS Bison II, y conserva las últimas 50. Parte
  apagado: menú F1 > REPLAYS > Save replays.
- Pausa, avance por cuadro, velocidad de 1/4x a 4x y salto de round.
- **TAKE OVER**: tomar el control de un jugador en plena repetición.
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
| F6 | Scanlines |
| F4 / F2 (L3 / R3) | En Practice: grabar al rival / reproducirlo |

La lista completa está en el menú, en ADVANCED > Hotkeys.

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
| `src/net/`, `tests/net/` | Base del juego en red y su prueba (en pausa) |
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
| [NETPLAY_GEKKONET.md](docs/NETPLAY_GEKKONET.md) | Diseño del juego en red |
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
- GekkoNet: BSD-2-Clause.
