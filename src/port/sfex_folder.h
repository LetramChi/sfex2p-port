/* sfex2p-port: el disco como una carpeta con sus archivos (data/).
 *
 *   disc.map        donde va cada cosa (texto; se escribe al final)
 *   disc.bin        los sectores que no son de ningun archivo, enteros (2352 bytes)
 *   files/<nombre>  los archivos del disco, con sus nombres
 *
 * Cada sector se puede rehacer bit por bit, asi que da lo mismo jugar desde la carpeta o
 * desde la imagen. disc.map, una cosa por linea:
 *
 *   psx-disc-folder 1
 *   disc <sectores> <sha256 de la imagen> <bytes de la imagen> <su fecha>
 *   file <d|x> <lba> <sectores> <bytes> <subcabecera> <la del ultimo> <nombre>
 *   raw <lba> <sectores> <primer sector en disc.bin>
 *   end
 *
 * d: datos (se calculan la cabecera y los codigos de error). x: 2336 bytes por sector, todo
 * lo que sigue a la cabecera (musica y voces). Un raw gana sobre un archivo: tiene tambien
 * los sectores que esas reglas no reproducen. */
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace PS1 {

namespace cd {
constexpr uint32_t kRaw = 2352, kUser = 2048, kXa = 2336;

inline uint8_t bcd(uint32_t v) { return (uint8_t)((v / 10) * 16 + v % 10); }

// Sync and header: mode 2, at lba.
inline void header(uint32_t lba, uint8_t* s) {
    s[0] = 0; std::memset(s + 1, 0xFF, 10); s[11] = 0;
    const uint32_t a = lba + 150;
    s[12] = bcd(a / 4500); s[13] = bcd(a / 75 % 60); s[14] = bcd(a % 75); s[15] = 2;
}

inline uint32_t edc(const uint8_t* p, size_t n) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int b = 0; b < 8; ++b) v = (v >> 1) ^ ((v & 1) ? 0xD8018001u : 0);
            t[i] = v;
        }
        return t;
    }();
    uint32_t v = 0;
    while (n--) v = (v >> 8) ^ table[(v ^ *p++) & 0xFF];
    return v;
}

// P or Q parity over `s` (from the header, which form 1 counts as zero).
inline void parity(const uint8_t* s, uint32_t major, uint32_t minor,
                   uint32_t major_step, uint32_t minor_step, uint8_t* out) {
    struct Tables { uint8_t f[256], b[256]; };
    static const Tables t = [] {
        Tables r{};
        for (uint32_t i = 0; i < 256; ++i) {
            const uint32_t j = (i << 1) ^ ((i & 0x80) ? 0x11D : 0);
            r.f[i] = (uint8_t)j;
            r.b[i ^ (uint8_t)j] = (uint8_t)i;
        }
        return r;
    }();
    const uint32_t size = major * minor;
    for (uint32_t m = 0; m < major; ++m) {
        uint32_t index = (m >> 1) * major_step + (m & 1);
        uint8_t a = 0, b = 0;
        for (uint32_t n = 0; n < minor; ++n) {
            const uint8_t v = index < 4 ? 0 : s[index];
            index += minor_step;
            if (index >= size) index -= size;
            a ^= v; b ^= v;
            a = t.f[a];
        }
        a = t.b[t.f[a] ^ b];
        out[m] = a;
        out[m + major] = (uint8_t)(a ^ b);
    }
}

// Fills everything of a mode 2 form 1 sector but its 2048 bytes (at s + 24).
inline void finish_form1(uint32_t lba, uint32_t subheader, uint8_t* s) {
    header(lba, s);
    for (int i = 0; i < 4; ++i)
        s[16 + i] = s[20 + i] = (uint8_t)(subheader >> (24 - 8 * i));
    const uint32_t e = edc(s + 16, 8 + kUser);
    for (int i = 0; i < 4; ++i) s[2072 + i] = (uint8_t)(e >> (8 * i));
    parity(s + 12, 86, 24, 2, 86, s + 2076);
    parity(s + 12, 52, 43, 86, 88, s + 2248);
}
}  // namespace cd

class DiscFolder {
public:
    struct File {
        char kind = 'd';
        uint32_t lba = 0, sectors = 0, bytes = 0, sub = 0, last_sub = 0;
        std::string name;                       // "DIR/NAME.EXT", as on the disc
    };
    struct Run { uint32_t lba = 0, sectors = 0, at = 0; };

    uint32_t sectors = 0;
    std::string sha256, source_mtime;
    uint64_t source_bytes = 0;
    std::vector<File> files;                    // by lba, never overlapping
    std::vector<Run> runs;                      // by lba, never overlapping

    static bool is_map(const std::filesystem::path& p) {
        std::string e = p.extension().string();
        for (char& c : e) c = (char)std::tolower((unsigned char)c);
        return e == ".map";
    }
    // Names go to the host's file system: nothing but plain relative ones.
    static bool safe_name(const std::string& n) {
        if (n.empty() || n.size() > 120 || n.front() == '/' || n.back() == '/' ||
            n.find("..") != std::string::npos || n.find("//") != std::string::npos)
            return false;
        for (unsigned char c : n)
            if (!std::isalnum(c) && c != '_' && c != '-' && c != '.' && c != '/') return false;
        return true;
    }

    // Reads the map and checks that every file is there with its size.
    bool open(const std::filesystem::path& map) {
        close();
        std::ifstream in(map, std::ios::binary);
        std::string line;
        if (!std::getline(in, line) || line != "psx-disc-folder 1") return false;
        bool ended = false;
        uint32_t raw_total = 0;
        while (!ended && std::getline(in, line)) {
            std::istringstream s(line);
            std::string word;
            s >> word;
            if (word == "disc") {
                s >> sectors >> sha256 >> source_bytes >> source_mtime;
            } else if (word == "file") {
                File f;
                s >> f.kind >> f.lba >> f.sectors >> f.bytes >> std::hex >> f.sub >> f.last_sub
                  >> std::dec >> f.name;
                if (!s || !safe_name(f.name) || (f.kind != 'd' && f.kind != 'x') || !f.sectors ||
                    (uint64_t)f.lba + f.sectors > sectors ||
                    (uint64_t)f.sectors * cd::kUser < f.bytes ||
                    (!files.empty() && f.lba < files.back().lba + files.back().sectors))
                    return close(), false;
                files.push_back(f);
            } else if (word == "raw") {
                Run r;
                s >> r.lba >> r.sectors >> r.at;
                if (!s || !r.sectors || (uint64_t)r.lba + r.sectors > sectors || r.at != raw_total ||
                    (!runs.empty() && r.lba < runs.back().lba + runs.back().sectors))
                    return close(), false;
                raw_total += r.sectors;
                runs.push_back(r);
            } else if (word == "end") {
                ended = true;
            } else {
                return close(), false;
            }
            if (!s) return close(), false;
        }
        if (!ended || !sectors) return close(), false;
        root_ = map.parent_path();
        std::error_code ec;
        for (const File& f : files)
            if (std::filesystem::file_size(path_of(f), ec) != stored_bytes(f) || ec)
                return close(), false;
        if (std::filesystem::file_size(root_ / "disc.bin", ec) != (uint64_t)raw_total * cd::kRaw || ec)
            return close(), false;
        raw_.open(root_ / "disc.bin", std::ios::binary);
        if (!raw_.is_open()) return close(), false;
        return true;
    }
    void close() {
        sectors = 0; sha256.clear(); source_mtime.clear(); source_bytes = 0;
        files.clear(); runs.clear();
        if (raw_.is_open()) raw_.close();
        for (Slot& s : slots_) { s.file = -1; if (s.in.is_open()) s.in.close(); }
    }

    static uint64_t stored_bytes(const File& f) {
        return f.kind == 'x' ? (uint64_t)f.sectors * cd::kXa : f.bytes;
    }
    std::filesystem::path path_of(const File& f) const { return root_ / "files" / f.name; }

    bool read_raw(uint32_t lba, uint8_t* out) {
        if (lba >= sectors) return false;
        if (const Run* r = covering(runs, lba))
            return read_at(raw_, (uint64_t)(r->at + (lba - r->lba)) * cd::kRaw, out, cd::kRaw);
        const File* f = covering(files, lba);
        if (!f) return false;
        std::ifstream* in = stream(*f);
        if (!in) return false;
        const uint32_t n = lba - f->lba;
        if (f->kind == 'x') {
            cd::header(lba, out);
            return read_at(*in, (uint64_t)n * cd::kXa, out + 16, cd::kXa);
        }
        if (!read_data(*f, *in, n, out + 24)) return false;
        cd::finish_form1(lba, n + 1 == f->sectors ? f->last_sub : f->sub, out);
        return true;
    }
    bool read_user(uint32_t lba, uint8_t* out) {
        if (lba >= sectors) return false;
        if (!covering(runs, lba)) {
            const File* f = covering(files, lba);
            if (f && f->kind == 'd') {
                std::ifstream* in = stream(*f);
                return in && read_data(*f, *in, lba - f->lba, out);
            }
        }
        uint8_t raw[cd::kRaw];
        if (!read_raw(lba, raw)) return false;
        std::memcpy(out, raw + (raw[15] == 1 ? 16 : 24), cd::kUser);
        return true;
    }
    const File* find(std::string name) const {
        for (char& c : name) c = c == '\\' ? '/' : (char)std::toupper((unsigned char)c);
        for (const File& f : files) {
            if (f.name.size() != name.size()) continue;
            size_t i = 0;
            while (i < name.size() && (char)std::toupper((unsigned char)f.name[i]) == name[i]) ++i;
            if (i == name.size()) return &f;
        }
        return nullptr;
    }

private:
    struct Slot { int file = -1; uint32_t used = 0; std::ifstream in; };

    template <class T> static const T* covering(const std::vector<T>& v, uint32_t lba) {
        auto it = std::upper_bound(v.begin(), v.end(), lba,
                                   [](uint32_t l, const T& e) { return l < e.lba; });
        if (it == v.begin()) return nullptr;
        --it;
        return lba - it->lba < it->sectors ? &*it : nullptr;
    }
    static bool read_at(std::ifstream& in, uint64_t at, uint8_t* out, size_t n) {
        in.clear();
        in.seekg((std::streamoff)at);
        return in.good() && in.read((char*)out, (std::streamsize)n).gcount() == (std::streamsize)n;
    }
    static bool read_data(const File& f, std::ifstream& in, uint32_t n, uint8_t* out) {
        const uint64_t at = (uint64_t)n * cd::kUser;
        const size_t have = at >= f.bytes ? 0 : (size_t)std::min<uint64_t>(cd::kUser, f.bytes - at);
        std::memset(out + have, 0, cd::kUser - have);
        return !have || read_at(in, at, out, have);
    }
    // A few open files: the game alternates between music and data.
    std::ifstream* stream(const File& f) {
        const int index = (int)(&f - files.data());
        Slot* old = &slots_[0];
        for (Slot& s : slots_) {
            if (s.file == index) { s.used = ++clock_; return &s.in; }
            if (s.used < old->used) old = &s;
        }
        if (old->in.is_open()) old->in.close();
        old->in.clear();
        old->file = -1;
        old->in.open(path_of(f), std::ios::binary);
        if (!old->in.is_open()) return nullptr;
        old->file = index;
        old->used = ++clock_;
        return &old->in;
    }

    std::filesystem::path root_;
    std::ifstream raw_;
    std::array<Slot, 4> slots_;
    uint32_t clock_ = 0;
};

}  // namespace PS1
