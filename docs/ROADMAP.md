# Hoja de ruta

Plan detallado del siguiente bloque de trabajo: [PLAN_TRABAJO.md](PLAN_TRABAJO.md).

## Fase 1 - Base jugable
- [x] Proyecto sobre psxrecomp upstream (`1a7366d`, 5 dic 2026)
- [x] game.toml para SLUS-01105 (OpenBIOS por defecto, SCPH-1001 opcional; control digital, vsync off)
- [x] Scripts de build (build.ps1 / build.sh) e identidad del disco
- [x] Primera generacion y compilacion con el disco (Windows, MSYS2, 5 dic 2026)
- [x] Probar: arranque, peleas, Reset -> Mode Select, cargas entre peleas y sonido (5 dic 2026, todo OK)
- [ ] Crecer seeds/overlays segun lo que reporte el runtime

## Fase 2 - Netplay GekkoNet
- [x] Adaptador GekkoNet + prueba con juego falso (dos procesos, rollback)
- [ ] Backend GekkoNet de la fachada psx_netplay_* (puente real)
- [ ] Prueba en LAN entre los dos PCs
- [ ] Codigos de partida (worker de Cloudflare de KOF XI), anfitrion = P1
- [ ] Modo arcade estilo Fightcade, delay ajustable, aviso de desconexion (12 s)
- [ ] Espectadores y repeticiones

## Fase 3 - Capa de KOF XI
- [x] Menu F10 completo (opciones del launcher y mods, cambios en vivo) - 7 dic 2026
- [x] Menu F10, segunda pasada: sin "OPEN", aviso de reinicio, preset de imagen, pagina de atajos - 7 dic 2026
- [x] Ventana 16:9 con overlay y paneles laterales (nombre, victorias, historial)
- [x] Historial de botones y linea de combo (golpes + dano) en la franja inferior
- [x] Victorias por sesion (versus / arcade, CPU incluida, modo EXTRA)
- [x] Retadores secretos siempre (Shadowgeist, Kairi, Bison II) - opcion de mods
- [x] Medidor de cuadros estilo KOF XI (verificado con la planilla, Excel, combos Maniac)
- [ ] Visor de hitboxes (requiere mapa de RAM del motor de pelea)

## Fase 4 - Imagen
- [x] Resolucion interna alta, PGXP, filtro stable, audio 60 ms
- [-] Widescreen en la pelea: descartado (7 dic 2026)

## Mas adelante
- [ ] Juego de PC sin psxrecomp, por etapas: [NATIVO.md](NATIVO.md)
- [ ] Decompilacion matching por partes (splat + maspsx), reemplazando
      funciones con GUEST_IMPLEMENTATIONS
- [ ] Version arcade ZN-2 en el mismo exe, con selector consola/arcade como mvc2-naomi-dc (ver PLAN_TRABAJO.md, Bloque 4)
