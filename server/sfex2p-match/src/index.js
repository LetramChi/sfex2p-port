// sfex2p-match: where two players find each other by a code, to play by internet without a VPN.
//
// The match does not go through here. It only gives to each one the addresses the other has in his network and from
// internet (STUN); then both games connect directly by UDP. It knows nothing of the game: README.md.
//
// A request is application/x-www-form-urlencoded; an answer, lines of "key=value". No JSON is needed in the game.
//
//   GET  /v1/ping                                -> ok=1, seen=<public IP, as HTTP sees it>
//   POST /v1/host   name ver lan pub v6 nat      -> code token ttl seen
//   GET  /v1/poll?code=&token=                   -> state=waiting | state=matched + who joins
//   POST /v1/join   code name ver lan pub v6 nat -> state=ok + the host | error=...
//   POST /v1/close  code token                   -> ok=1
//   GET  /stats                                 -> a page: how many rooms in each day, and in how many somebody came
//   POST /v1/watch  code name ver lan pub v6 nat -> state=ok + the host | error=...
//
// To watch: in the match the host goes on asking /v1/poll, with live=1. The room is then "live", /v1/watch writes down each
// one who wants to see it, and the host's next poll has the list (watchers=N, w0=id|name|lan|pub|v6 ...).
//
// The hall, for those who watch (a WebSocket): GET /v1/hall?code=&token=&ver= the host's, GET /v1/hall?code=&name=&ver= who watches.
// What the host sends goes to one of them (its first byte, his number) or to all (0); what they send, to the host, with their number in front.
// Text is for the server itself, only from the host: X<number> he is taken out, S0 S1 nobody more may watch, or they may, P1 P0 they play, or not.
// It ends with 4001: taken out; 4002: the room is over; 4003: nobody may watch. While the host's is open the room is alive.
//
// Each code is a Durable Object (MatchRoom). If its host stops asking for ROOM_TTL_MS, it goes away by itself.

const PROTO = "2";
const CODE_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // without 0/O nor 1/I
const CODE_LEN = 6;
const ROOM_TTL_MS = 60_000;      // this long without a word of the host: the room is closed
const MATCHED_KEEP_MS = 120_000; // once they have met it is kept, for another try
const SAVE_MS = 25_000;          // a poll that changes nothing is written down only this often: far less than ROOM_TTL_MS
const MAX_BODY = 2048;
const WATCHER_KEEP_MS = 30_000;  // who watches is in the list for this long, and asks again
const MAX_WATCHERS = 16;         // in one room (the old way, /v1/watch)
const HALL_MOST = 8;             // in the hall of one
const SAYS_MS = 1_500;           // from one line of who watches to the next
const SAYS_LONG = 130;           // bytes

// ---------------------------------------------------------------------------------------
// Tools

function text(lines, status = 200) {
  const body = Object.entries(lines)
    .filter(([, v]) => v !== undefined && v !== null)
    .map(([k, v]) => `${k}=${v}`)
    .join("\n") + "\n";
  return new Response(body, {
    status,
    headers: { "content-type": "text/plain; charset=utf-8", "cache-control": "no-store" },
  });
}

const err = (code, status = 400) => text({ error: code }, status);

function clientIp(request) {
  return request.headers.get("cf-connecting-ip") || "";
}

// Who asks, for the limits: an IPv4 address, or the first half of an IPv6 one, that is of the same house
function whose(ip) {
  if (!ip.includes(":")) return ip;
  const [left, right] = ip.toLowerCase().split("::");
  const a = left ? left.split(":") : [], b = right ? right.split(":") : [];
  const all = right === undefined ? a : [...a, ...Array(Math.max(0, 8 - a.length - b.length)).fill("0"), ...b];
  return all.slice(0, 4).map((g) => g.replace(/^0+(?=.)/, "")).join(":");
}

// Too much in a minute from the same place? (wrangler.toml.) TRIES: a new room, or a code; ASKS: the rest, that goes on while a room is open
async function tooMany(env, path, ip) {
  const limit = path === "/v1/host" || path === "/v1/join" || path === "/v1/watch" || path === "/v1/hall" ? env.TRIES : env.ASKS;
  if (!limit || !(path.startsWith("/v1/") || path === "/stats")) return false;
  return !(await limit.limit({ key: whose(ip) })).success;
}

function normCode(raw) {
  const c = String(raw || "").toUpperCase().replace(/[^A-Z0-9]/g, "");
  if (c.length !== CODE_LEN) return "";
  for (const ch of c) if (!CODE_ALPHABET.includes(ch)) return "";
  return c;
}

function newCode() {
  const bytes = new Uint8Array(CODE_LEN);
  crypto.getRandomValues(bytes);
  let s = "";
  for (const b of bytes) s += CODE_ALPHABET[b & 31];
  return s;
}

function newToken() {
  const bytes = new Uint8Array(16);
  crypto.getRandomValues(bytes);
  return [...bytes].map((b) => b.toString(16).padStart(2, "0")).join("");
}

// What goes to the other player cannot break the lines.
function clean(v, max) {
  return String(v || "").replace(/[\r\n=]/g, " ").trim().slice(0, max);
}

// "ip:port,ip:port", IPv4. What is not that is thrown away.
function cleanEndpoints(v, maxCount) {
  const out = [];
  for (const part of String(v || "").split(",")) {
    const m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3}):(\d{1,5})$/.exec(part.trim());
    if (!m) continue;
    const octets = m.slice(1, 5).map(Number);
    const port = Number(m[5]);
    if (octets.some((o) => o > 255) || port < 1 || port > 65535) continue;
    out.push(`${octets.join(".")}:${port}`);
    if (out.length >= maxCount) break;
  }
  return out.join(",");
}

// "[v6]:port,[v6]:port", IPv6: hexadecimal and ':'. The game checks the rest.
function cleanEndpoints6(v, maxCount) {
  const out = [];
  for (const part of String(v || "").split(",")) {
    const m = /^\[([0-9a-fA-F:]{2,39})\]:(\d{1,5})$/.exec(part.trim());
    if (!m) continue;
    const port = Number(m[2]);
    if (port < 1 || port > 65535 || !m[1].includes(":")) continue;
    out.push(`[${m[1].toLowerCase()}]:${port}`);
    if (out.length >= maxCount) break;
  }
  return out.join(",");
}

function peerInfo(form, seen) {
  return {
    name: clean(form.get("name"), 24) || "PLAYER",
    ver: clean(form.get("ver"), 64),
    lan: cleanEndpoints(form.get("lan"), 4),
    pub: cleanEndpoints(form.get("pub"), 2),
    v6: cleanEndpoints6(form.get("v6"), 2),
    nat: clean(form.get("nat"), 16) || "unknown",
    seen: clean(seen, 45),
  };
}

async function readForm(request) {
  const len = Number(request.headers.get("content-length") || "0");
  if (len > MAX_BODY) return null;
  const body = await request.text();
  if (body.length > MAX_BODY) return null;
  return new URLSearchParams(body);
}

function say(ws, what) {
  try { ws.send(what); } catch { /* it has just gone */ }
}
function shut(ws, why) {
  try { ws.close(why, ""); } catch { /* it had gone */ }
}

// One more in today's numbers: nothing of who plays goes there. If it cannot be, the room does not know.
function count(env, ctx, what, ver) {
  if (!env.STATS) return;
  ctx.waitUntil(env.STATS.get(env.STATS.idFromName("all"))
    .fetch("https://stats/add", { method: "POST", body: JSON.stringify({ what, ver }) }).catch(() => {}));
}

function room(env, code) {
  return env.ROOMS.get(env.ROOMS.idFromName(code));
}

// ---------------------------------------------------------------------------------------
// The door: it checks each request and gives it to the room of its code.

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const seen = clientIp(request);

    if (await tooMany(env, url.pathname, seen)) return err("too_many", 429);

    if (url.pathname === "/v1/ping" && request.method === "GET") {
      return text({ ok: 1, proto: PROTO, seen });
    }

    if (url.pathname === "/stats" && request.method === "GET") {
      return env.STATS.get(env.STATS.idFromName("all")).fetch("https://stats/page");
    }

    if (url.pathname === "/v1/host" && request.method === "POST") {
      const form = await readForm(request);
      if (!form) return err("too_large", 413);
      const info = peerInfo(form, seen);
      if (!info.ver) return err("bad_request");
      // A new code; another one if it is in use.
      for (let attempt = 0; attempt < 5; attempt++) {
        const code = newCode();
        const token = newToken();
        const res = await room(env, code).fetch("https://room/create", {
          method: "POST",
          body: JSON.stringify({ code, token, host: info }),
        });
        if (res.status === 409) continue;
        if (!res.ok) return err("server", 500);
        count(env, ctx, "rooms", info.ver);
        return text({ code, token, ttl: ROOM_TTL_MS / 1000, seen, proto: PROTO });
      }
      return err("busy", 503);
    }

    if (url.pathname === "/v1/poll" && request.method === "GET") {
      const code = normCode(url.searchParams.get("code"));
      const token = url.searchParams.get("token") || "";
      if (!code || !token) return err("bad_request");
      const live = url.searchParams.get("live") === "1";
      const gone = (url.searchParams.get("gone") || "").slice(0, 200);
      return room(env, code).fetch("https://room/poll", {
        method: "POST",
        body: JSON.stringify({ token, live, gone }),
      });
    }

    if (url.pathname === "/v1/join" && request.method === "POST") {
      const form = await readForm(request);
      if (!form) return err("too_large", 413);
      const code = normCode(form.get("code"));
      if (!code) return err("not_found", 404);
      const info = peerInfo(form, seen);
      if (!info.ver) return err("bad_request");
      return room(env, code).fetch("https://room/join", {
        method: "POST",
        body: JSON.stringify({ guest: info }),
      });
    }

    if (url.pathname === "/v1/watch" && request.method === "POST") {
      const form = await readForm(request);
      if (!form) return err("too_large", 413);
      const code = normCode(form.get("code"));
      if (!code) return err("not_found", 404);
      const info = peerInfo(form, seen);
      if (!info.ver) return err("bad_request");
      return room(env, code).fetch("https://room/watch", {
        method: "POST",
        body: JSON.stringify({ watcher: info }),
      });
    }

    if (url.pathname === "/v1/hall" && request.method === "GET") {
      const code = normCode(url.searchParams.get("code"));
      if (!code) return err("not_found", 404);
      if ((request.headers.get("upgrade") || "").toLowerCase() !== "websocket") return err("bad_request", 426);
      const to = new URL("https://room/hall");
      to.searchParams.set("token", url.searchParams.get("token") || "");
      to.searchParams.set("name", clean(url.searchParams.get("name"), 24).replace(/[\t]/g, " "));
      to.searchParams.set("ver", clean(url.searchParams.get("ver"), 64));
      to.searchParams.set("seen", whose(seen));
      return room(env, code).fetch(new Request(to, request));
    }

    if (url.pathname === "/v1/close" && request.method === "POST") {
      const form = await readForm(request);
      if (!form) return err("too_large", 413);
      const code = normCode(form.get("code"));
      const token = form.get("token") || "";
      if (!code || !token) return err("bad_request");
      return room(env, code).fetch("https://room/close", {
        method: "POST",
        body: JSON.stringify({ token }),
      });
    }

    if (url.pathname === "/" && request.method === "GET") {
      return new Response("sfex2p\n", { headers: { "content-type": "text/plain" } });
    }
    return err("not_found", 404);
  },
};

// ---------------------------------------------------------------------------------------
// The room: one Durable Object for each code.

export class MatchRoom {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.state = null; // { code, token, host, guest, matchedAt, lastPoll, live, watchers }
    this.loaded = false;
    this.savedAt = 0;  // when what is written was
    ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair("p", "q"));     // "are you there?", without waking
  }

  async load() {
    if (!this.loaded) {
      this.state = (await this.ctx.storage.get("state")) || null;
      this.loaded = true;
      this.savedAt = this.state ? this.state.lastPoll : 0;
    }
    return this.state;
  }

  async save() {
    await this.ctx.storage.put("state", this.state);
    this.savedAt = Date.now();
  }

  // After a poll: each write counts for the plan, and most of them would only say "he goes on asking".
  async savePoll(changed, now) {
    if (changed || now - this.savedAt >= SAVE_MS) await this.save();
  }

  async wipe() {
    for (const ws of this.ctx.getWebSockets()) shut(ws, 4002);
    this.state = null;
    await this.ctx.storage.deleteAll();
    await this.ctx.storage.deleteAlarm();
  }

  expired(s, now) {
    if (!s) return true;
    if (this.ctx.getWebSockets("host").some((ws) => ws.readyState === 1)) return false;
    // Live (they play, and the host goes on asking): like one that waits.
    if (s.live) return now - s.lastPoll > ROOM_TTL_MS;
    if (s.matchedAt) return now - Math.max(s.matchedAt, s.lastPoll || 0) > MATCHED_KEEP_MS;
    return now - s.lastPoll > ROOM_TTL_MS;
  }

  due(s) {
    if (s.live) return s.lastPoll + ROOM_TTL_MS;
    if (s.matchedAt) return Math.max(s.matchedAt, s.lastPoll || 0) + MATCHED_KEEP_MS;
    return s.lastPoll + ROOM_TTL_MS;
  }

  // ---- the hall ----
  people() {
    return this.ctx.getWebSockets("watch").filter((ws) => ws.readyState === 1);
  }

  tellHost(without) {
    const list = this.people().filter((ws) => ws !== without).map((ws) => ws.deserializeAttachment());
    const words = new TextEncoder().encode(list.map((p) => `${p.id}\t${p.name}\n`).join(""));
    const all = new Uint8Array(words.length + 2);
    all[1] = 87; // W
    all.set(words, 2);
    for (const ws of this.ctx.getWebSockets("host")) say(ws, all);
  }

  async hall(url) {
    const now = Date.now();
    let s = await this.load();
    if (s && this.expired(s, now)) {
      await this.wipe();
      s = null;
    }
    if (!s) return err("not_found", 404);
    const token = url.searchParams.get("token");
    const pair = new WebSocketPair();
    if (token) {
      if (token !== s.token) return err("forbidden", 403);
      for (const ws of this.ctx.getWebSockets("host")) shut(ws, 4000);
      this.ctx.acceptWebSocket(pair[1], ["host"]);
      s.lastPoll = now;
      await this.save();
    } else {
      const seen = url.searchParams.get("seen") || "";
      if (url.searchParams.get("ver") !== s.host.ver) return err("version", 409);
      if ((s.removed || []).includes(seen)) return err("removed", 403);
      if (s.shut) return err("shut", 403);
      const here = this.people().map((ws) => ws.deserializeAttachment());
      if (here.length >= HALL_MOST) return err("busy", 409);
      let id = ((s.lastId || 0) % 250) + 1;
      while (here.some((p) => p.id === id)) id = (id % 250) + 1;
      s.lastId = id;
      await this.save();
      this.ctx.acceptWebSocket(pair[1], ["watch"]);
      pair[1].serializeAttachment({ id, name: url.searchParams.get("name") || "SPECTATOR", seen, said: 0 });
    }
    this.tellHost();
    await this.ctx.storage.setAlarm(now + ROOM_TTL_MS + 5_000);
    return new Response(null, { status: 101, webSocket: pair[0] });
  }

  async webSocketMessage(ws, msg) {
    const host = this.ctx.getTags(ws).includes("host");
    if (!host) {
      const p = ws.deserializeAttachment();
      const now = Date.now();
      if (typeof msg === "string" || msg.byteLength < 2 || msg.byteLength > SAYS_LONG || now - p.said < SAYS_MS) return;
      ws.serializeAttachment({ ...p, said: now });
      const all = new Uint8Array(msg.byteLength + 1);
      all[0] = p.id;
      all.set(new Uint8Array(msg), 1);
      for (const h of this.ctx.getWebSockets("host")) say(h, all);
      return;
    }
    if (typeof msg !== "string") {
      if (msg.byteLength < 2) return;
      const to = new Uint8Array(msg, 0, 1)[0];
      const what = msg.slice(1);
      for (const w of this.people()) if (!to || w.deserializeAttachment().id === to) say(w, what);
      return;
    }
    const s = await this.load();
    if (!s) return;
    if (msg[0] === "X") {
      for (const w of this.people()) {
        const p = w.deserializeAttachment();
        if (p.id !== Number(msg.slice(1))) continue;
        s.removed = [...(s.removed || []), p.seen].slice(-20);
        shut(w, 4001);
        this.tellHost(w);
      }
    } else if (msg === "S0" || msg === "S1") {
      s.shut = msg === "S0";
      if (s.shut) for (const w of this.people()) shut(w, 4003);
      if (s.shut) this.tellHost();
    } else if (msg === "P0" || msg === "P1") s.playing = msg === "P1";
    else return;
    await this.save();
  }

  async webSocketClose(ws) {
    shut(ws, 1000);
    if (!this.ctx.getTags(ws).includes("host")) return this.tellHost(ws);
    const s = await this.load();        // the host may be back: the room is kept for as long as one that waits
    if (!s) return;
    s.lastPoll = Date.now();
    await this.save();
  }

  async webSocketError(ws) {
    return this.webSocketClose(ws);
  }

  async fetch(request) {
    const path = new URL(request.url).pathname;
    if (path === "/hall") return this.hall(new URL(request.url));
    const msg = await request.json();
    const now = Date.now();
    let s = await this.load();
    if (s && this.expired(s, now)) {
      await this.wipe();
      s = null;
    }

    if (path === "/create") {
      if (s) return new Response("taken", { status: 409 });
      this.state = { code: msg.code, token: msg.token, host: msg.host, guest: null, matchedAt: 0, lastPoll: now };
      await this.save();
      await this.ctx.storage.setAlarm(now + ROOM_TTL_MS + 5_000);
      return new Response("ok");
    }

    if (path === "/poll") {
      if (!s) return err("expired", 410);
      if (msg.token !== s.token) return err("forbidden", 403);
      s.lastPoll = now;
      if (msg.live) {
        // They play: who has asked to watch lately.
        const were = (s.watchers || []).length, changed = !s.live;
        s.live = true;
        s.watchers = (s.watchers || []).filter((w) => now - w.at <= WATCHER_KEEP_MS);
        await this.savePoll(changed || s.watchers.length !== were, now);
        const out = { state: "live", watchers: s.watchers.length };
        s.watchers.forEach((w, i) => {
          out["w" + i] = [w.id, w.name, w.lan, w.pub, w.v6].join("|");
        });
        return text(out);
      }
      // Who came has left before the match: the room is open again. Only that one, for another may have come since.
      let left = false;
      if (msg.gone && s.guest && msg.gone === [s.guest.lan, s.guest.pub, s.guest.v6].map((x) => String(x || "").slice(0, 60)).join("|")) {
        s.guest = null;
        s.matchedAt = 0;
        left = true;
      }
      await this.savePoll(left, now);
      if (!s.guest) return text({ state: "waiting", ttl: ROOM_TTL_MS / 1000 });
      const g = s.guest;
      return text({ state: "matched", name: g.name, ver: g.ver, lan: g.lan, pub: g.pub, v6: g.v6, nat: g.nat, seen: g.seen });
    }

    if (path === "/join") {
      if (!s) return err("not_found", 404);
      if (s.live || s.playing) return err("busy", 409);  // they play already
      const g = msg.guest;
      if (g.ver !== s.host.ver) return text({ error: "version", ver: s.host.ver }, 409);
      // A second one can only be the same one again (from the same IP).
      if (s.guest && s.guest.seen !== g.seen) return err("busy", 409);
      if (!s.guest) count(this.env, this.ctx, "met", s.host.ver);
      s.guest = g;
      if (!s.matchedAt) s.matchedAt = now;
      await this.save();
      await this.ctx.storage.setAlarm(now + MATCHED_KEEP_MS + 5_000);
      const h = s.host;
      return text({ state: "ok", name: h.name, ver: h.ver, lan: h.lan, pub: h.pub, v6: h.v6, nat: h.nat, seen: h.seen });
    }

    if (path === "/watch") {
      if (!s) return err("not_found", 404);
      const w = msg.watcher;
      if (w.ver !== s.host.ver) return text({ error: "version", ver: s.host.ver }, 409);
      if (!s.live) return err("not_started", 409);
      s.watchers = (s.watchers || []).filter((x) => now - x.at <= WATCHER_KEEP_MS && !(x.seen === w.seen && x.pub === w.pub && x.lan === w.lan));
      if (s.watchers.length >= MAX_WATCHERS) return err("busy", 409);
      const id = newToken().slice(0, 8);
      s.watchers.push({ id, name: w.name.replace(/\|/g, "/"), lan: w.lan, pub: w.pub, v6: w.v6, seen: w.seen, at: now });
      await this.save();
      const h = s.host;
      return text({ state: "ok", id, name: h.name, ver: h.ver, lan: h.lan, pub: h.pub, v6: h.v6, nat: h.nat });
    }

    if (path === "/close") {
      if (s && msg.token === s.token) await this.wipe();
      return text({ ok: 1 });
    }

    return err("not_found", 404);
  }

  async alarm() {
    const s = await this.load();
    const now = Date.now();
    if (!s || this.expired(s, now)) {
      await this.wipe();
      return;
    }
    // It is alive: to be seen again when its time comes. Never in the past: with the hall open and a host that does not ask, due() is, and
    // the alarm would run again and again without a pause (each time is a request: it used up a whole day of the free plan).
    await this.ctx.storage.setAlarm(Math.max(this.due(s) + 5_000, now + ROOM_TTL_MS));
  }
}

// ---------------------------------------------------------------------------------------
// The numbers: one Durable Object. For each day (of Chile) and version, how many rooms were opened and in how many a rival came.
// No name, code nor address. It does not know of fights: those do not go through here. Of rooms of one network by their own code, neither.

const STATS_DAYS = 90;           // what the page shows

export class Stats {
  constructor(ctx) {
    this.ctx = ctx;
  }

  async fetch(request) {
    if (new URL(request.url).pathname === "/add") {
      const { what, ver } = await request.json();
      const day = new Intl.DateTimeFormat("en-CA", { timeZone: "America/Santiago" }).format(new Date());
      const key = `${day}|${clean(ver, 64)}`;
      const n = (await this.ctx.storage.get(key)) || { rooms: 0, met: 0 };
      n[what === "met" ? "met" : "rooms"]++;
      await this.ctx.storage.put(key, n);
      return new Response("ok");
    }
    const all = await this.ctx.storage.list({ reverse: true, limit: 2000 });
    const days = new Map(), vers = new Map();
    const add = (map, key, n) => {
      const was = map.get(key) || { rooms: 0, met: 0 };
      map.set(key, { rooms: was.rooms + n.rooms, met: was.met + n.met });
    };
    for (const [key, n] of all) {
      const at = key.indexOf("|");
      add(days, key.slice(0, at), n);
      add(vers, key.slice(at + 1), n);
    }
    const safe = (s) => s.replace(/[&<>"]/g, (c) => `&#${c.charCodeAt(0)};`);
    const table = (title, map, most) => `<h2>${title}</h2><table><tr><th></th><th>Rooms</th><th>With a rival</th></tr>` +
      [...map].slice(0, most).map(([k, n]) => `<tr><td>${safe(k)}</td><td>${n.rooms}</td><td>${n.met}</td></tr>`).join("") + "</table>";
    const page = `<!DOCTYPE html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="robots" content="noindex"><title>SFEX2 Plus netplay</title>
<style>body{background:#120d1a;color:#e2e5ec;font:16px/1.5 system-ui,sans-serif;max-width:560px;margin:auto;padding:24px 16px}h1{color:#ffa046;font-size:24px}h2{font-size:17px;margin-top:28px}
table{width:100%;border-collapse:collapse}th,td{padding:6px 4px;border-bottom:1px solid #322442;text-align:right}th:first-child,td:first-child{text-align:left}th{color:#9a96aa;font-weight:400}p{color:#9a96aa}</style>
<h1>SFEX2 Plus netplay</h1>${all.size ? table("By day", days, STATS_DAYS) + table("By version", vers, 30) : "<p>No rooms yet.</p>"}
<p>Rooms opened by internet, and how many had a rival. Days are of Chile. No names, codes nor addresses are kept.</p></html>`;
    return new Response(page, { headers: { "content-type": "text/html; charset=utf-8", "cache-control": "no-store" } });
  }
}
