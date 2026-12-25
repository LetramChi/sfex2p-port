/* sfex2p-port: el progreso en archivos propios, sin memory card.
 *
 *   saves/progress.mcs        records, opciones, lo desbloqueado (SYSTEM)
 *   saves/director1..7.mcs    lo que se guarda en Director / Bonus (DATA1..7)
 *   saves/progress2.mcs, director8..14.mcs   lo mismo, en la ranura 2 del juego
 *   saves/<archivo>.bak       como estaba al abrir el juego por ultima vez
 *   saves/imported/           tarjetas y saves sueltos ya importados, intactos
 *   saves/backup/             lo que una importacion reemplazo
 *
 * .mcs es el formato comun de un save suelto de PS1: la entrada de directorio
 * (128 bytes) y sus bloques de 8 KB, los mismos bytes que en una tarjeta. Asi
 * el archivo se puede llevar a un emulador, o traer de el, copiandolo.
 *
 * El juego sigue viendo dos tarjetas: se arman en memoria con el progreso y al
 * guardar se escribe su archivo. Los de
 * Director no van en ellas, porque no caben mas de 2: los atiende
 * sfex_director.c con las funciones del final.
 *
 * Al abrir, toda tarjeta (.mcd / .mcr / .mc) o .mcs de otro nombre que haya en
 * saves/ con datos de este juego se importa y pasa a imported/. La primera vez
 * eso trae el card1.mcd de las versiones anteriores. Lo importado va siempre a
 * la ranura 1. */
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "host_osd.h"
#include "memcard.h"
#include "psx_path_utf8.h"
extern "C" {
#include "sfex_log.h"
#include "sfex_saves.h"
}
#include "sfex_file.h"

namespace fs = std::filesystem;
namespace {

constexpr size_t kFrame = 128, kBlock = 8192;
constexpr int kBlocks = 15;
using Bytes = std::vector<uint8_t>;

struct Known { const char *id, *file; int slot = 0; };
const Known kKnown[] = {
    {"BASLUS-01105SYSTEM", "progress.mcs"},
    {"BASLUS-01105DATA1", "director1.mcs"}, {"BASLUS-01105DATA2", "director2.mcs"},
    {"BASLUS-01105DATA3", "director3.mcs"}, {"BASLUS-01105DATA4", "director4.mcs"},
    {"BASLUS-01105DATA5", "director5.mcs"}, {"BASLUS-01105DATA6", "director6.mcs"},
    {"BASLUS-01105DATA7", "director7.mcs"},
    {"BASLUS-01105SYSTEM", "progress2.mcs", 1},
    {"BASLUS-01105DATA1", "director8.mcs", 1}, {"BASLUS-01105DATA2", "director9.mcs", 1},
    {"BASLUS-01105DATA3", "director10.mcs", 1}, {"BASLUS-01105DATA4", "director11.mcs", 1},
    {"BASLUS-01105DATA5", "director12.mcs", 1}, {"BASLUS-01105DATA6", "director13.mcs", 1},
    {"BASLUS-01105DATA7", "director14.mcs", 1},
};
const Known *const kProgress = &kKnown[0];
const Known *known(const std::string &id, int slot = 0) {
    for (const Known &k : kKnown) if (k.slot == slot && id == k.id) return &k;
    return nullptr;
}

fs::path g_dir;
std::map<const Known *, Bytes> g_synced; // .mcs como esta en el disco
std::set<const Known *> g_on_card;       // los que ademas estan en la tarjeta
bool g_direct;                           // Director fuera de la tarjeta
bool is_direct(const Known *k) { return g_direct && k && std::strcmp(k->id, kProgress->id) != 0; }
char g_note[96];
bool g_failed;
std::chrono::steady_clock::time_point g_began;
bool g_game_writes;                      // guardado desde la pantalla del juego

std::string lower(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}
std::string entry_id(const uint8_t *frame) {
    const char *p = reinterpret_cast<const char *>(frame) + 10;
    return std::string(p, strnlen(p, 20));
}
uint8_t frame_sum(const uint8_t *frame) {
    uint8_t x = 0;
    for (size_t i = 0; i + 1 < kFrame; ++i) x ^= frame[i];
    return x;
}
bool read_all(const fs::path &p, Bytes &out) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    if (ec || size > 4u * MEMCARD_SIZE) return false;
    std::ifstream f(p, std::ios::binary);
    out.resize((size_t)size);
    return f && (size == 0 || f.read(reinterpret_cast<char *>(out.data()), (std::streamsize)size));
}
bool write_all(const fs::path &p, const Bytes &b) {
    return sfex_write_file(psx_path::utf8(p).c_str(), b.data(), b.size()) != 0;
}

// Un .mcs entero: entrada de primer bloque, tamano que calza, datos "SC".
bool valid_mcs(const Bytes &b) {
    if (b.size() < kFrame + kBlock || (b.size() - kFrame) % kBlock ||
        (b.size() - kFrame) / kBlock > (size_t)kBlocks) return false;
    return b[0] == 0x51 && !entry_id(b.data()).empty() && b[kFrame] == 'S' && b[kFrame + 1] == 'C';
}
// La entrada queda normalizada: el siguiente bloque depende de cada tarjeta.
void normalize(Bytes &b) {
    const uint32_t size = (uint32_t)(b.size() - kFrame);
    b[0] = 0x51; b[1] = b[2] = b[3] = 0;
    for (int i = 0; i < 4; ++i) b[4 + (size_t)i] = (uint8_t)(size >> (8 * i));
    b[8] = b[9] = 0xFF;
    b[kFrame - 1] = frame_sum(b.data());
}

// Los saves de este juego que hay en una tarjeta. Una cadena a medio escribir
// se salta: aparecera entera en un guardado siguiente.
std::map<std::string, Bytes> card_files(const uint8_t *card) {
    std::map<std::string, Bytes> out;
    if (card[0] != 'M' || card[1] != 'C') return out;
    for (int first = 1; first <= kBlocks; ++first) {
        const uint8_t *dir = card + (size_t)first * kFrame;
        if (dir[0] != 0x51) continue;
        const std::string id = entry_id(dir);
        if (!known(id) || out.count(id)) continue;
        const uint32_t size = dir[4] | dir[5] << 8 | dir[6] << 16 | (uint32_t)dir[7] << 24;
        if (!size || size % kBlock || size / kBlock > (uint32_t)kBlocks) continue;
        Bytes b(dir, dir + kFrame);
        int block = first;
        uint32_t left = size / kBlock;
        for (; left && block >= 1 && block <= kBlocks; --left) {
            const uint8_t *data = card + (size_t)block * kBlock, *e = card + (size_t)block * kFrame;
            b.insert(b.end(), data, data + kBlock);
            const int next = e[8] | e[9] << 8;
            block = next == 0xFFFF ? 0 : next + 1;
        }
        if (left) continue;
        normalize(b);
        out[id] = std::move(b);
    }
    return out;
}
bool add_to_card(uint8_t *card, const Bytes &mcs) {
    const int need = (int)((mcs.size() - kFrame) / kBlock);
    std::vector<int> free;
    for (int b = 1; b <= kBlocks && (int)free.size() < need; ++b)
        if ((card[(size_t)b * kFrame] & 0xF0) == 0xA0) free.push_back(b);
    if ((int)free.size() < need) return false;
    for (int i = 0; i < need; ++i) {
        uint8_t *e = card + (size_t)free[(size_t)i] * kFrame;
        if (i == 0) std::memcpy(e, mcs.data(), kFrame);
        else std::memset(e, 0, kFrame);
        e[0] = i == 0 ? 0x51 : i == need - 1 ? 0x53 : 0x52;
        const int next = i == need - 1 ? 0xFFFF : free[(size_t)i + 1] - 1;
        e[8] = (uint8_t)next; e[9] = (uint8_t)(next >> 8);
        e[kFrame - 1] = frame_sum(e);
        std::memcpy(card + (size_t)free[(size_t)i] * kBlock, mcs.data() + kFrame + (size_t)i * kBlock, kBlock);
    }
    return true;
}

// Mueve sin pisar: "card1.mcd", "card1 (2).mcd"...
bool move_into(const fs::path &from, const char *folder) {
    std::error_code ec;
    const fs::path dir = g_dir / folder;
    fs::create_directories(dir, ec);
    for (int n = 1; n < 1000; ++n) {
        fs::path name = from.stem();
        if (n > 1) name += " (" + std::to_string(n) + ")";
        name += from.extension();
        if (fs::exists(dir / name, ec)) continue;
        fs::rename(from, dir / name, ec);
        return !ec;
    }
    return false;
}

// Guarda los saves importados. false: algo no se pudo escribir.
bool adopt(const std::map<std::string, Bytes> &files) {
    bool ok = true;
    std::error_code ec;
    for (const auto &[id, bytes] : files) {
        const fs::path to = g_dir / known(id)->file;
        Bytes now;
        if (fs::exists(to, ec)) {
            if (read_all(to, now) && now == bytes) continue;
            if (!move_into(to, "backup")) { ok = false; continue; }
        }
        if (!write_all(to, bytes)) ok = false;
    }
    return ok;
}

std::map<std::string, Bytes> read_source(const fs::path &p) {
    Bytes b;
    if (!read_all(p, b)) return {};
    if (b.size() >= MEMCARD_SIZE) return card_files(b.data());
    if (!valid_mcs(b) || !known(entry_id(b.data()))) return {};
    normalize(b);
    return {{entry_id(b.data()), b}};
}

void import_dropped() {
    std::error_code ec;
    std::vector<fs::path> found;
    for (fs::directory_iterator it(g_dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const std::string ext = lower(psx_path::utf8(it->path().extension()));
        const std::string name = lower(psx_path::utf8(it->path().filename()));
        bool own = false;
        for (const Known &k : kKnown) own = own || name == k.file;
        if (!own && (ext == ".mcd" || ext == ".mcr" || ext == ".mc" || ext == ".mcs"))
            found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());      // card1 antes que card2
    std::map<std::string, Bytes> all;
    std::vector<fs::path> used;
    for (const fs::path &p : found) {
        const auto files = read_source(p);
        if (files.empty()) continue;            // vacia o de otro juego: no se toca
        used.push_back(p);
        for (const auto &f : files) all.insert(f);
    }
    if (all.empty()) return;
    if (!adopt(all)) {
        sfex_logf("sfex: saves: no se pudo importar; la tarjeta queda donde estaba\n");
        return;
    }
    for (const fs::path &p : used) {
        const bool moved = move_into(p, "imported");
        sfex_logf("sfex: saves: importado %s%s\n", psx_path::utf8(p.filename()).c_str(),
                  moved ? "" : " (no se pudo mover)");
    }
    std::snprintf(g_note, sizeof g_note, "Save data imported");
}

bool any_own_file() {
    std::error_code ec;
    for (const Known &k : kKnown) if (!k.slot && fs::exists(g_dir / k.file, ec)) return true;
    return false;
}

void load(int slot, const char *dir, const char *const cards[2], uint8_t *image) {
    g_dir = fs::path(dir);
    for (const Known &k : kKnown)
        if (k.slot == slot) { g_synced.erase(&k); g_on_card.erase(&k); }
    if (!slot) {
        g_note[0] = 0;
        import_dropped();
    }
    // Una tarjeta elegida antes en el launcher, fuera de saves/: se copia una
    // vez y no se mueve.
    for (int i = 0; !slot && i < 2 && cards && !any_own_file(); ++i) {
        if (!cards[i] || !cards[i][0]) continue;
        const auto files = read_source(fs::path(cards[i]));
        if (files.empty() || !adopt(files)) continue;
        sfex_logf("sfex: saves: importado desde la tarjeta que estaba elegida (slot %d)\n", i + 1);
        std::snprintf(g_note, sizeof g_note, "Save data imported");
    }
    for (const Known &k : kKnown) {
        if (k.slot != slot) continue;
        const fs::path p = g_dir / k.file;
        std::error_code ec;
        if (!fs::exists(p, ec)) continue;
        Bytes b;
        if (!read_all(p, b) || !valid_mcs(b) || entry_id(b.data()) != k.id) {
            // No se pisa: queda en backup/ y se usa el .bak si esta entero.
            sfex_logf("sfex: saves: %s no es un save valido de este juego\n", k.file);
            fs::path bak = p; bak += ".bak";
            Bytes old;
            const bool good = read_all(bak, old) && valid_mcs(old) && entry_id(old.data()) == k.id;
            move_into(p, "backup");
            std::snprintf(g_note, sizeof g_note, good ? "Save data was damaged: backup restored"
                                                      : "Save data is damaged (moved to saves/backup)");
            if (!good || !write_all(p, old)) continue;
            b = old;
        }
        normalize(b);
        if (is_direct(&k)) { g_synced[&k] = b; continue; }
        if (!add_to_card(image, b)) {
            sfex_logf("sfex: saves: %s no cabe en la tarjeta\n", k.file);
            continue;
        }
        g_synced[&k] = b;
        g_on_card.insert(&k);
    }
}

int store(int slot, const uint8_t *image) {
    const auto now = card_files(image);
    int result = 0;
    for (const auto &[id, bytes] : now) {
        const Known *k = known(id, slot);
        const auto had = g_synced.find(k);
        if (had != g_synced.end() && had->second == bytes) continue;
        if (!write_all(g_dir / k->file, bytes)) { result = -1; continue; }
        g_synced[k] = bytes;
        g_on_card.insert(k);
        if (g_game_writes)
            sfex_logf("sfex: saves: %s guardado desde el juego en %d ms\n", k->file,
                      (int)std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - g_began).count());
    }
    g_game_writes = false;
    // El juego ya dijo "OK": si el disco falla, se avisa (y se reintenta).
    if (result && !g_failed) {
        host_osd_push("Could not write the save file", 5000);
        sfex_logf("sfex: saves: no se pudo escribir en la carpeta de saves\n");
    }
    g_failed = result != 0;
    // Borrado desde el juego: el archivo pasa a backup/. Solo si la entrada
    // esta borrada de verdad, no a medio escribir.
    for (auto it = g_synced.begin(); it != g_synced.end();) {
        if (it->first->slot != slot || !g_on_card.count(it->first)) { ++it; continue; }
        bool there = false;
        for (int b = 1; b <= kBlocks && !there; ++b) {
            const uint8_t *e = image + (size_t)b * kFrame;
            there = (e[0] & 0xF0) == 0x50 && entry_id(e) == it->first->id;
        }
        if (there || now.count(it->first->id)) { ++it; continue; }
        move_into(g_dir / it->first->file, "backup");
        g_on_card.erase(it->first);
        it = g_synced.erase(it);
    }
    return result;
}

void begin(int) {
    g_began = std::chrono::steady_clock::now();
    g_game_writes = true;
}

// --- las dos tarjetas que ve el juego ------------------------------------------
// Se escriben a disco cuando el juego deja de tocarlas por kSettle cuadros; si
// falla, se reintenta. Mientras se ve una repeticion son las de esa repeticion y
// nada se guarda.
constexpr int kSettle = 20, kRetry = 120;
struct Card { uint8_t data[MEMCARD_SIZE]; bool present, dirty; int wait, result; };
Card g_cards[2], g_mine[2];
bool g_replay;

void format(uint8_t *card) {
    std::memset(card, 0xFF, MEMCARD_SIZE);
    std::memset(card, 0, 64 * kFrame);
    card[0] = 'M'; card[1] = 'C';
    for (size_t f = 1; f <= 35; ++f) {
        uint8_t *e = card + f * kFrame;
        if (f <= 15) e[0] = 0xA0;                                   // bloque libre
        else std::memset(e, 0xFF, 4);                               // ningun sector malo
        e[8] = e[9] = 0xFF;
    }
    for (size_t f = 0; f <= 35; ++f) card[f * kFrame + kFrame - 1] = frame_sum(card + f * kFrame);
    std::memcpy(card + 63 * kFrame, card, kFrame);
}
Card *card(int i) { return i >= 0 && i < 2 && g_cards[i].present ? &g_cards[i] : nullptr; }

fs::path progress_file() { return g_dir / kProgress->file; }

}  // namespace

extern "C" void memcard_flush(int i) {
    Card *c = card(i);
    if (!c || !c->dirty || g_replay) return;
    c->wait = 0;
    c->result = store(i, c->data);
    c->dirty = c->result != 0;
}
extern "C" void memcard_flush_all(void) { memcard_flush(0); memcard_flush(1); }
extern "C" void memcard_flush_sector(int i) {
    Card *c = card(i);
    if (!c || g_replay) return;
    if (!c->wait) begin(i);
    c->wait = kSettle;
}
extern "C" void memcard_service(void) {
    for (int i = 0; i < 2 && !g_replay; ++i) {
        if (!g_cards[i].wait || --g_cards[i].wait) continue;
        memcard_flush(i);
        if (g_cards[i].dirty) g_cards[i].wait = kRetry;
    }
}
extern "C" int memcard_last_flush_result(int i) { return i >= 0 && i < 2 ? g_cards[i].result : -1; }
extern "C" int memcard_is_present(int i) { return card(i) != nullptr; }
extern "C" int memcard_read_sector(int i, int sector, uint8_t *out) {
    const Card *c = card(i);
    if (!c || sector < 0 || sector >= MEMCARD_SECTORS) return -1;
    std::memcpy(out, c->data + (size_t)sector * kFrame, kFrame);
    return 0;
}
extern "C" int memcard_write_sector(int i, int sector, const uint8_t *in) {
    Card *c = card(i);
    if (!c || sector < 0 || sector >= MEMCARD_SECTORS) return -1;
    std::memcpy(c->data + (size_t)sector * kFrame, in, kFrame);
    c->dirty = true;
    return 0;
}
extern "C" int memcard_export_raw(int i, uint8_t *out) {
    const Card *c = card(i);
    if (!c) return -1;
    std::memcpy(out, c->data, MEMCARD_SIZE);
    return 0;
}
// old1 / old2: tarjetas elegidas en versiones anteriores, para importarlas.
extern "C" void sfex_saves_open(const char *dir, const char *old1, const char *old2) {
    if (g_replay) return;
    memcard_flush_all();
    std::error_code ec;
    fs::create_directories(fs::path(dir), ec);
    const char *const old[2] = {old1, old2};
    for (int i = 0; i < 2; ++i) {
        g_cards[i] = Card{};
        format(g_cards[i].data);
        load(i, dir, old, g_cards[i].data);
        g_cards[i].present = true;
    }
}
extern "C" int memcard_replay_begin(const uint8_t *images, uint32_t mask) {
    if (!images || mask > 3u) return -1;
    if (!g_replay) {
        memcard_flush_all();
        std::memcpy(g_mine, g_cards, sizeof g_cards);
        g_replay = true;
    }
    for (int i = 0; i < 2; ++i) {
        g_cards[i] = Card{};
        g_cards[i].present = (mask >> i & 1u) != 0;
        if (g_cards[i].present) std::memcpy(g_cards[i].data, images + (size_t)i * MEMCARD_SIZE, MEMCARD_SIZE);
    }
    return 0;
}
extern "C" void memcard_replay_end(void) {
    if (!g_replay) return;
    std::memcpy(g_cards, g_mine, sizeof g_cards);
    g_replay = false;
}

extern "C" int sfex_saves_backup(void) {
    const auto it = g_synced.find(kProgress);
    if (it == g_synced.end()) return 0;
    fs::path bak = progress_file(); bak += ".bak";
    return write_all(bak, it->second);
}
extern "C" int sfex_saves_read_backup(uint8_t *data, uint32_t size) {
    fs::path bak = progress_file(); bak += ".bak";
    Bytes b;
    if (!read_all(bak, b) || !valid_mcs(b) || entry_id(b.data()) != kProgress->id ||
        size > b.size() - kFrame) return 0;
    std::memcpy(data, b.data() + kFrame, size);
    return 1;
}
extern "C" void sfex_saves_direct(int on) { g_direct = on != 0; }
extern "C" int sfex_saves_bound(void) { return !g_replay && g_cards[0].present; }
extern "C" int sfex_saves_is_direct(int slot, const char *id) { return is_direct(known(id, slot)); }
extern "C" uint32_t sfex_saves_size(int slot, const char *id) {
    const auto it = g_synced.find(known(id, slot));
    return it == g_synced.end() ? 0u : (uint32_t)(it->second.size() - kFrame);
}
extern "C" const uint8_t *sfex_saves_data(int slot, const char *id) {
    const auto it = g_synced.find(known(id, slot));
    return it == g_synced.end() ? nullptr : it->second.data() + kFrame;
}
// Vacio y solo en memoria: el archivo aparece con la primera escritura.
extern "C" int sfex_saves_create(int slot, const char *id, uint32_t blocks) {
    const Known *k = known(id, slot);
    if (!is_direct(k) || g_synced.count(k) || !blocks || blocks > (uint32_t)kBlocks) return 0;
    Bytes b(kFrame + blocks * kBlock, 0);
    std::memcpy(b.data() + 10, id, std::strlen(id));
    normalize(b);
    g_synced[k] = std::move(b);
    return 1;
}
extern "C" int sfex_saves_write(int slot, const char *id, uint32_t at, const uint8_t *data, uint32_t bytes) {
    const auto it = g_synced.find(known(id, slot));
    if (it == g_synced.end() || !is_direct(it->first)) return 0;
    const size_t size = it->second.size() - kFrame;
    if (bytes > size || at > size - bytes) return 0;
    Bytes next = it->second;
    std::memcpy(next.data() + kFrame + at, data, bytes);
    if (!write_all(g_dir / it->first->file, next)) {
        sfex_logf("sfex: saves: no se pudo escribir %s\n", it->first->file);
        std::error_code ec;                 // recien creado: que no quede en la lista
        if (!fs::exists(g_dir / it->first->file, ec)) g_synced.erase(it);
        return 0;
    }
    it->second = std::move(next);
    return 1;
}
extern "C" const char *sfex_saves_note(void) { return g_note; }
