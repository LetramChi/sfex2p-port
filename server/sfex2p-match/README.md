# sfex2p: the code server

Where two players find each other with a 6-letter code. It runs on Cloudflare Workers, free plan.
**The match does not go through here**: it gives each one the other's addresses, and the two games connect
directly over UDP.

It is the server of KOF XI United (`server/kofxi-match` in kofxi-dev), with the same code and another name: this
game does not depend on that one. Address: `https://sfex2p.versusfcl.workers.dev`. With `/v1/ping` at the end it has to
answer `ok=1`.

| File | What it is |
|---|---|
| `src/index.js` | The whole server: the door (`fetch`) and the room (`MatchRoom`, one Durable Object per code) |
| `wrangler.toml` | The name (it is the first part of the address) and the limits per house |
| `deploy.cmd` | Puts it on the internet |

## Putting it on the internet

With Node.js LTS installed (https://nodejs.org, the .msi), open **`deploy.cmd`**. It does this:

    npm ci                    the tools, in node_modules
    npx wrangler login        only if there is no session: the browser opens, Allow
    npx wrangler deploy       to the internet

Before publishing it shows the account in use and asks: it has to be **versusfcl**, not the KOF XI one. With `N` it closes that session, opens the login for another account and asks again.

It ends with the address. If it is a different one (another Cloudflare account has another subdomain), change `SERVER` in
`src/net/room/meet.c`. After a change in `src/index.js`: open `deploy.cmd` again; the address does not change.

The Cloudflare session and keys stay in the user's folder, not in the repository.

    npx wrangler whoami       which account
    npx wrangler tail         what it is being asked, live
    npx wrangler rollback     goes back to the previous version
    npx wrangler dev          on this PC, without an account: http://127.0.0.1:8787

**What uses it up with nobody playing** (a KOF XI United bug, 30 Dec 2026): with the chat connected and a host that
no longer asks, `alarm()` was scheduled in the past and repeated without a pause; it used up the whole day. No `setAlarm` may
be left in the past. Here, room and chat for 180 s without asking: 2 alarms (before, 6,008 in 85 s). And a request that changes
nothing is written every 25 s (`SAVE_MS`), not every time: in 95 s, 7 writes instead of 95.

## How much it is used

`https://sfex2p.versusfcl.workers.dev/stats`: per day (Chile time) and per version of the game, how many rooms were opened and
in how many a rival arrived. **Anyone who knows the address can see it.** It does not store names, codes or IPs. It does not
count fights, which do not go through here, or two players on the same network, who find each other without asking it.

## Another game

The account is `versusfcl`, separate from the KOF XI United one. For another game, copy this folder and in `wrangler.toml`
change `name` (it becomes `https://<name>.versusfcl.workers.dev`) and the two `namespace_id`, which count the limits and cannot
be repeated within the account. **Do not change the account's subdomain**: it changes everyone's address, and the games already
handed out stop finding rooms.

## How much it can take

The free plan gives 100,000 requests per day, and they belong **to the account**: the servers of one account share them.
A room open for 5 minutes is about 180 requests: about 550 rooms per day. If they run out, there are no
new codes until 00:00 UTC; matches in progress go on.

Each house can ask for 20 rooms or codes per minute, and 300 of everything else (`[[ratelimits]]` in `wrangler.toml`).

What it is asked and what it answers is at the top of `src/index.js`. `/v1/watch` and `/v1/hall` are for spectators and
chat: this game does not use them yet. While playing, the room asks once every 45 s: about 80 requests per hour.
