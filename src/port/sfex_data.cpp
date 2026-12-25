/* sfex2p-port: el juego en archivos propios, sin el disco (docs/NATIVO.md, etapa 2).
 *
 *   data/files/...   los archivos del juego, con los nombres que tienen en el disco
 *   data/disc.bin    lo que no es de ningun archivo (indice del disco, relleno)
 *   data/disc.map    donde va cada cosa; se escribe al final
 *
 * La copia se hace en la pantalla de primera vez (sfex_setup.cpp), que muestra
 * el avance. Con el launcher (F1 > LAUNCHER) parte en segundo plano apenas acepta
 * la imagen; si no termina antes de Play, esa vez se juega desde la imagen.
 * Al terminar se relee todo y se compara con la imagen: solo si es identico,
 * sector por sector, se escribe disc.map. Desde ahi se usa la carpeta y la imagen
 * ya no hace falta. Sin disc.map (se cerro antes, falta espacio) no pasa nada: se
 * empieza de nuevo la proxima vez.
 * El lector es disc_folder.h (patch 0021); aqui esta lo que la escribe. */
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "disc_path.h"
#include "host_osd.h"
#include "iso_reader.h"
#include "psx_sha256.h"
#include "psx_sha256_file.h"
#include "sfex_data.h"
extern "C" {
#include "sfex_log.h"
}

namespace fs = std::filesystem;
namespace cd = PS1::cd;
using PS1::DiscFolder;
namespace {

std::string stamp(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    return ec ? "0" : std::to_string((long long)t.time_since_epoch().count());
}

std::string hex(const uint8_t* d) {
    char t[65];
    for (int i = 0; i < 32; ++i) std::snprintf(t + i * 2, 3, "%02x", d[i]);
    return t;
}

/* --- copia ---------------------------------------------------------------- */
class Copy {
public:
    Copy(fs::path root, fs::path image, const std::atomic<bool>& stop, const std::atomic<bool>& gentle)
        : root_(std::move(root)), image_(std::move(image)), stop_(stop), gentle_(gentle) {}

    /* Avance: 0..500 copiando, 500..1000 comprobando. */
    std::atomic<int>* progress = nullptr;

    /* "" = lista; si no, por que no. */
    std::string run() {
        const auto r = PSXRecompV4::resolve_disc_path(image_);
        if (!disc_.Open(r.mount.string())) return "the disc image does not open";
        if (disc_.TrackCount() != 1 || disc_.TrackIsAudio(1)) return "not a single data track";
        out_.sectors = disc_.GetSectorCount();
        std::error_code ec;
        out_.source_bytes = fs::file_size(r.data, ec);
        out_.source_mtime = stamp(r.data);

        /* Lo de una copia anterior: primero el indice, para que nadie la use. */
        fs::remove(root_ / "disc.map", ec);
        fs::remove(root_ / "new.map", ec);
        fs::remove(root_ / "disc.bin", ec);
        fs::remove_all(root_ / "files", ec);
        fs::create_directories(root_ / "files", ec);
        if (ec) return "cannot create the folder";
        const auto space = fs::space(root_, ec);
        const uint64_t need = (uint64_t)out_.sectors * cd::kRaw + (64u << 20);
        if (!ec && space.available < need)
            return "not enough disk space: " + std::to_string(need >> 20) + " MB needed, " +
                   std::to_string(space.available >> 20) + " MB free";

        plan();
        raw_.open(root_ / "disc.bin", std::ios::binary | std::ios::trunc);
        if (!raw_.is_open()) return "cannot write";
        psx_sha256_init(&hash_);
        uint32_t lba = 0;
        for (DiscFolder::File& f : out_.files) {
            if (!raw_until(lba, f.lba) || !copy_file(f)) return failure();
            lba = f.lba + f.sectors;
        }
        if (!raw_until(lba, out_.sectors)) return failure();
        raw_.close();
        if (raw_.fail()) return "cannot write";
        uint8_t digest[32];
        psx_sha256_final(&hash_, digest);
        out_.sha256 = hex(digest);

        /* La prueba: la carpeta, leida como la leera el juego. */
        if (!write_map(root_ / "new.map")) return "cannot write";
        {
            PS1::ISOReader check;
            if (!check.Open((root_ / "new.map").string())) return "the copy does not open";
            psx_sha256_init(&hash_);
            uint8_t s[cd::kRaw];
            for (uint32_t i = 0; i < out_.sectors; ++i) {
                if (!check.ReadRawSector(i, s)) return "the copy cannot be read";
                psx_sha256_update(&hash_, s, sizeof s);
                if (!breathe(i)) return "closed before finishing";
                tick(i, 500);
            }
            psx_sha256_final(&hash_, digest);
        }
        if (hex(digest) != out_.sha256) return "the copy is not identical";
        fs::rename(root_ / "new.map", root_ / "disc.map", ec);
        return ec ? "cannot write" : "";
    }
    std::string summary() const {
        uint32_t xa = 0, raw = 0;
        for (const auto& f : out_.files) xa += f.kind == 'x';
        for (const auto& r : out_.runs) raw += r.sectors;
        return std::to_string(out_.files.size()) + " archivos (" + std::to_string(xa) +
               " con cabeceras), " + std::to_string(raw) + " de " +
               std::to_string(out_.sectors) + " sectores en disc.bin";
    }

private:
    std::string failure() const {
        return stop_ ? "closed before finishing" : "cannot read the disc or write the copy";
    }
    void tick(uint32_t lba, int base) {
        if (progress && lba % 256 == 0) *progress = base + (int)((uint64_t)lba * 500 / out_.sectors);
    }
    /* Mientras se juega: cede el disco duro cada 2 MB. */
    bool breathe(uint32_t lba) {
        if (gentle_ && lba % 1024 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(4));
        return !stop_;
    }
    void add(const PS1::ISOFileEntry& e, const std::string& name, std::map<uint32_t, DiscFolder::File>& m) {
        DiscFolder::File f;
        f.lba = e.lba; f.bytes = e.size; f.name = name;
        f.sectors = (uint32_t)(((uint64_t)e.size + cd::kUser - 1) / cd::kUser);
        if (!f.sectors || !DiscFolder::safe_name(name) || (uint64_t)f.lba + f.sectors > out_.sectors) return;
        m.emplace(f.lba, f);
    }
    /* Los archivos por orden en el disco. Uno que se monta sobre otro queda sin
     * archivo propio: sus sectores van a disc.bin o al del otro. */
    void plan() {
        std::map<uint32_t, DiscFolder::File> m;
        for (const auto& e : disc_.ListFiles("")) {
            if (!e.is_directory) { add(e, e.name, m); continue; }
            for (const auto& s : disc_.ListFiles(e.name))
                if (!s.is_directory) add(s, e.name + "/" + s.name, m);
        }
        uint32_t end = 0;
        for (auto& [lba, f] : m) {
            if (lba < end) continue;
            end = lba + f.sectors;
            out_.files.push_back(f);
        }
    }
    bool read(uint32_t lba, uint8_t* s) { return breathe(lba) && disc_.ReadRawSector(lba, s); }
    bool keep_raw(uint32_t lba, const uint8_t* s) {
        if (!out_.runs.empty() && out_.runs.back().lba + out_.runs.back().sectors == lba)
            out_.runs.back().sectors++;
        else
            out_.runs.push_back({lba, 1, raw_count_});
        raw_count_++;
        return (bool)raw_.write((const char*)s, cd::kRaw);
    }
    bool raw_until(uint32_t from, uint32_t to) {
        uint8_t s[cd::kRaw];
        for (uint32_t i = from; i < to; ++i) {
            if (!read(i, s) || !keep_raw(i, s)) return false;
            tick(i, 0);
            psx_sha256_update(&hash_, s, sizeof s);
        }
        return true;
    }
    static uint32_t sub(const uint8_t* s) {
        return (uint32_t)s[16] << 24 | (uint32_t)s[17] << 16 | (uint32_t)s[18] << 8 | s[19];
    }
    static bool form1(const DiscFolder::File& f, uint32_t n, const uint8_t* s) {
        uint8_t t[cd::kRaw];
        const uint64_t at = (uint64_t)n * cd::kUser;
        const size_t have = at >= f.bytes ? 0 : (size_t)std::min<uint64_t>(cd::kUser, f.bytes - at);
        std::memcpy(t + 24, s + 24, have);
        std::memset(t + 24 + have, 0, cd::kUser - have);
        cd::finish_form1(f.lba + n, n + 1 == f.sectors ? f.last_sub : f.sub, t);
        return std::memcmp(t, s, cd::kRaw) == 0;
    }
    bool copy_file(DiscFolder::File& f) {
        /* Datos corrientes o sectores con cabecera propia (musica y voces): lo
         * dicen algunos sectores repartidos. Los que igual no calcen van a disc.bin. */
        uint8_t s[cd::kRaw];
        if (!read(f.lba + f.sectors - 1, s)) return false;
        f.last_sub = sub(s);
        if (!read(f.lba, s)) return false;
        f.sub = f.sectors > 1 ? sub(s) : f.last_sub;
        uint32_t good = 0, seen = 0;
        for (uint32_t n = 0; n < f.sectors; n += f.sectors / 32 + 1, ++seen) {
            if (!read(f.lba + n, s)) return false;
            good += form1(f, n, s);
        }
        f.kind = good * 4 >= seen * 3 ? 'd' : 'x';

        const fs::path to = root_ / "files" / f.name;
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        std::vector<char> buffer(1u << 20);
        std::ofstream out;
        out.rdbuf()->pubsetbuf(buffer.data(), (std::streamsize)buffer.size());
        out.open(to, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        for (uint32_t n = 0; n < f.sectors; ++n) {
            const uint32_t lba = f.lba + n;
            if (!read(lba, s)) return false;
            tick(lba, 0);
            psx_sha256_update(&hash_, s, sizeof s);
            bool ok;
            if (f.kind == 'd') {
                ok = form1(f, n, s);
                const uint64_t left = f.bytes - (uint64_t)n * cd::kUser;
                out.write((const char*)s + 24, (std::streamsize)std::min<uint64_t>(cd::kUser, left));
            } else {
                uint8_t h[16];
                uint8_t t[cd::kRaw];
                cd::header(lba, t);
                std::memcpy(h, t, 16);
                ok = std::memcmp(h, s, 16) == 0;
                out.write((const char*)s + 16, cd::kXa);
            }
            if (!out || (!ok && !keep_raw(lba, s))) return false;
        }
        out.close();
        return !out.fail();
    }
    bool write_map(const fs::path& p) {
        std::ofstream o(p, std::ios::binary | std::ios::trunc);
        o << "psx-disc-folder 1\ndisc " << out_.sectors << ' ' << out_.sha256 << ' '
          << out_.source_bytes << ' ' << out_.source_mtime << '\n';
        for (const auto& f : out_.files)
            o << "file " << f.kind << ' ' << f.lba << ' ' << f.sectors << ' ' << f.bytes << ' '
              << std::hex << f.sub << ' ' << f.last_sub << std::dec << ' ' << f.name << '\n';
        for (const auto& r : out_.runs)
            o << "raw " << r.lba << ' ' << r.sectors << ' ' << r.at << '\n';
        o << "end\n";
        o.close();
        return !o.fail();
    }

    fs::path root_, image_;
    const std::atomic<bool>& stop_;
    const std::atomic<bool>& gentle_;
    PS1::ISOReader disc_;
    DiscFolder out_;
    std::ofstream raw_;
    uint32_t raw_count_ = 0;
    psx_sha256_ctx hash_{};
};

/* --- hilo ----------------------------------------------------------------- */
struct Worker {
    std::thread thread;
    std::atomic<bool> stop{false}, done{false};
    std::atomic<bool> gentle{false};               /* ya se esta jugando */
    std::atomic<int> progress{0};
    bool told = false;
    fs::path from;
    std::mutex lock;
    std::string error, summary;
    double seconds = 0;
    ~Worker() { stop = true; if (thread.joinable()) thread.join(); }

    /* Una vez por imagen; elegir otra en el launcher corta la que iba. */
    void start(const fs::path& root, const fs::path& image, bool wait) {
        if (from == image) return;
        if (thread.joinable()) { stop = true; thread.join(); }
        from = image;
        stop = done = told = false;
        progress = 0;
        sfex_logf("sfex: se copia el juego a data/\n");
        thread = std::thread([this, root, image, wait] {
            /* sin launcher: que el arranque termine tranquilo */
            for (int i = 0; wait && i < 50 && !stop; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto t0 = std::chrono::steady_clock::now();
            std::string e, s;
            try {
                Copy c(root, image, stop, gentle);
                c.progress = &progress;
                e = stop ? "closed before finishing" : c.run();
                s = c.summary();
            } catch (const std::exception& x) { e = x.what(); }
            std::lock_guard<std::mutex> g(lock);
            error = e; summary = s;
            seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            done = true;
        });
    }
} g_worker;

/* La imagen esta completa: un .cue sin su .bin se resuelve a si mismo. */
bool present(const fs::path& image) {
    if (image.empty()) return false;
    const auto r = PSXRecompV4::resolve_disc_path(image);
    std::error_code ec;
    return fs::exists(r.data, ec) && (r.data != r.mount || r.data.extension() != ".cue");
}

/* La carpeta sirve y sale de esta imagen (si la imagen esta). */
bool ready(const fs::path& map, const fs::path& image) {
    DiscFolder f;
    if (!f.open(map)) return false;
    if (!present(image)) return true;
    std::error_code ec;
    const fs::path data = PSXRecompV4::resolve_disc_path(image).data;
    const auto bytes = fs::file_size(data, ec);
    return !ec && bytes == f.source_bytes && stamp(data) == f.source_mtime;
}

/* data/ va al lado de saves/. */
fs::path root_of(const fs::path& saves) {
    fs::path dir = saves.lexically_normal();
    if (dir.filename().empty()) dir = dir.parent_path();       /* "saves/" */
    return dir.parent_path() / "data";
}

/* psxrecomp pregunta que disco usar (DiscFolderAsk en disc_path.h). La copia
 * parte cuando el launcher acepta el disco, o al jugar si no hubo launcher. */
using Ask = PSXRecompV4::DiscFolderAsk;
fs::path choose(const fs::path& saves, const fs::path& image, Ask ask) {
    const bool booting = ask == Ask::Boot;
    if (booting) g_worker.gentle = true;
    if (DiscFolder::is_map(image)) {
        if (booting) sfex_logf("sfex: datos del juego desde data/ (sin el disco)\n");
        return image;
    }
    const fs::path root = root_of(saves), map = root / "disc.map";
    const bool here = present(image);
    if (!here || ask != Ask::Look) {
        if (ready(map, image)) {
            if (booting) sfex_logf("sfex: datos del juego desde data/ (sin el disco)\n");
            return map;
        }
        if (booting) sfex_logf("sfex: datos del juego desde la imagen\n");
        if (here) g_worker.start(root, image, booting);
    }
    return image;
}

struct Register {
    Register() { PSXRecompV4::set_disc_folder_provider(choose); }
} g_register;

}  // namespace

/* --- para la pantalla de primera vez (sfex_setup.cpp) --------------------- */
fs::path sfex_data_ready(const fs::path& saves, const fs::path& image) {
    const fs::path map = root_of(saves) / "disc.map";
    return ready(map, image) ? map : fs::path{};
}
bool sfex_data_image_here(const fs::path& image) { return !DiscFolder::is_map(image) && present(image); }
void sfex_data_start(const fs::path& saves, const fs::path& image) {
    g_worker.from.clear();                          /* otra vez, aunque sea la misma */
    g_worker.gentle = false;
    g_worker.start(root_of(saves), image, false);
}
SfexDataCopy sfex_data_poll() {
    SfexDataCopy c;
    c.permille = g_worker.progress;
    c.done = g_worker.done;
    if (c.done) {
        std::lock_guard<std::mutex> g(g_worker.lock);
        c.error = g_worker.error;
        if (!g_worker.told) {
            if (c.error.empty())
                sfex_logf("sfex: data/ lista e identica al disco en %.1f s: %s\n", g_worker.seconds,
                          g_worker.summary.c_str());
            else
                sfex_logf("sfex: data/ no se pudo crear: %s\n", c.error.c_str());
        }
        g_worker.told = true;
    }
    return c;
}
void sfex_data_cancel() {
    g_worker.stop = true;
    if (g_worker.thread.joinable()) g_worker.thread.join();
}

extern "C" void sfex_data_vblank(void) {
    g_worker.gentle = true;
    if (g_worker.told || !g_worker.done) return;
    g_worker.told = true;
    std::lock_guard<std::mutex> g(g_worker.lock);
    if (g_worker.error.empty()) {
        sfex_logf("sfex: data/ lista e identica al disco en %.1f s: %s\n", g_worker.seconds,
                  g_worker.summary.c_str());
        host_osd_push("Game files ready: the disc image is no longer needed", 5000);
    } else {
        sfex_logf("sfex: data/ no se pudo crear: %s\n", g_worker.error.c_str());
    }
}

/* Banco de pruebas: la copia sin juego. */
extern "C" int sfex_data_copy_now(const char* root, const char* image) {
    static const std::atomic<bool> never{false};
    Copy c(root, image, never, never);
    const std::string e = c.run();
    std::printf("%s | %s\n", e.empty() ? "ok" : e.c_str(), c.summary().c_str());
    return e.empty();
}

/* La suma de un archivo entero (el disco, cuando se juega desde su imagen). */
PsxFileHashResult psx_sha256_file(const std::filesystem::path& path, uint8_t out[32]) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return PsxFileHashResult::OpenError;
    std::ifstream in(path, std::ios::binary);
    if (!in) return PsxFileHashResult::OpenError;
    std::vector<char> part(1u << 20);
    psx_sha256_ctx sum;
    psx_sha256_init(&sum);
    while (in.read(part.data(), (std::streamsize)part.size()) || in.gcount())
        psx_sha256_update(&sum, reinterpret_cast<const uint8_t*>(part.data()), (size_t)in.gcount());
    if (in.bad()) return PsxFileHashResult::ReadError;
    psx_sha256_final(&sum, out);
    return PsxFileHashResult::Ok;
}
