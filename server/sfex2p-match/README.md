# sfex2p: el servidor de códigos

Donde dos jugadores se encuentran con un código de 6 letras. Corre en Cloudflare Workers, plan gratis.
**La partida no pasa por aquí**: le da a cada uno las direcciones del otro, y los dos juegos se conectan
directo por UDP.

Es el servidor de KOF XI United (`server/kofxi-match` de kofxi-dev), con el mismo código y otro nombre: este
juego no depende de aquel. Dirección: `https://sfex2p.versusfcl.workers.dev`. Con `/v1/ping` al final tiene que
responder `ok=1`.

| Archivo | Qué es |
|---|---|
| `src/index.js` | Todo el servidor: la puerta (`fetch`) y la sala (`MatchRoom`, un Durable Object por código) |
| `wrangler.toml` | El nombre (es la primera parte de la dirección) y los límites por casa |
| `deploy.cmd` | Lo pone en internet |

## Ponerlo en internet

Con Node.js LTS instalado (https://nodejs.org, el .msi), abrir **`deploy.cmd`**. Hace esto:

    npm ci                    las herramientas, en node_modules
    npx wrangler login        solo si no hay sesion: se abre el navegador, Allow
    npx wrangler deploy       a internet

Antes de publicar muestra la cuenta abierta y pregunta: tiene que ser la de **versusfcl**, no la de KOF XI. Con `N` cierra esa sesión, abre el ingreso con otra cuenta y vuelve a preguntar.

Termina con la dirección. Si es otra (otra cuenta de Cloudflare tiene otro subdominio), se cambia `SERVER` en
`src/net/room/meet.c`. Un cambio en `src/index.js`: abrir `deploy.cmd` de nuevo; la dirección no cambia.

La sesión y las claves de Cloudflare quedan en la carpeta del usuario, no en el repositorio.

    npx wrangler whoami       que cuenta
    npx wrangler tail         lo que le piden, en vivo
    npx wrangler rollback     vuelve a la version anterior
    npx wrangler dev          en este PC, sin cuenta: http://127.0.0.1:8787

**Qué lo gasta sin que nadie juegue** (falla de KOF XI United, 30 dic 2026): con el chat conectado y un anfitrión que ya
no consulta, `alarm()` se programaba en el pasado y se repetía sin pausa; gastó el día entero. Ningún `setAlarm` puede
quedar en el pasado. Aquí, sala y chat 180 s sin consultar: 2 alarmas (antes, 6.008 en 85 s). Y una consulta que no cambia
nada se escribe cada 25 s (`SAVE_MS`), no cada vez: en 95 s, 7 escrituras en vez de 95.

## Cuánto se usa

`https://sfex2p.versusfcl.workers.dev/stats`: por día (de Chile) y por versión del juego, cuántas salas se abrieron y
en cuántas llegó un rival. **La puede ver cualquiera que sepa la dirección.** No guarda nombres, códigos ni IP. No
cuenta peleas, que no pasan por aquí, ni a dos jugadores de la misma red, que se encuentran sin preguntarle.

## Otro juego

La cuenta es `versusfcl`, aparte de la de KOF XI United. Para otro juego se copia esta carpeta y en `wrangler.toml` se
cambia `name` (queda `https://<name>.versusfcl.workers.dev`) y los dos `namespace_id`, que cuentan los límites y no se
pueden repetir en la cuenta. **No cambiar el subdominio de la cuenta**: cambia la dirección de todos, y los juegos ya
repartidos dejan de encontrar salas.

## Cuánto aguanta

El plan gratis da 100.000 pedidos al día, y son **de la cuenta**: los servidores de una misma cuenta se los reparten.
Una sala abierta 5 minutos son unos 180 pedidos: unas 550 salas al día. Si se acaban, no hay
códigos nuevos hasta las 00:00 UTC; las partidas en curso siguen.

Cada casa puede pedir 20 salas o códigos por minuto, y 300 de lo demás (`[[ratelimits]]` en `wrangler.toml`).

Lo que se le pide y contesta está al principio de `src/index.js`. `/v1/watch` y `/v1/hall` son para espectadores y
chat: este juego todavía no los usa. Mientras se juega, la sala pide una vez cada 45 s: unos 80 pedidos por hora.
