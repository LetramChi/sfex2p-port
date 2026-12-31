/* sfex2p-port: the game's disc. It has a single track, of data (the music is files),
 * so an image is a row of 2352-byte sectors: a .bin, the .bin named by a
 * .cue, or the same compressed in a .chd (libchdr). Or data/ (sfex_folder.h). */
#include "sfex_image.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include <libchdr/cdrom.h>
#include <libchdr/chd.h>

#include "sfex_hash.h"

namespace fs = std::filesystem;
namespace {

constexpr uint32_t kRaw = 2352, kData = 2048;
constexpr char kProgram[] = "SLUS_011.05";
constexpr char kNotADisc[] = "This file is not a PlayStation disc image.";

bool has_extension(const fs::path& p, const char* want) {
    std::string e = p.extension().string();
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e == want;
}
uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

struct Cue { fs::path file; int tracks = 0; bool readable = false; };
/* All that matters is which file it names and how many tracks it says there are. */
Cue read_cue(const fs::path& path) {
    Cue cue;
    std::ifstream in(path, std::ios::binary);
    std::string line;
    cue.readable = in.is_open();
    while (std::getline(in, line)) {
        const size_t at = line.find_first_not_of(" \t\xEF\xBB\xBF");
        if (at == std::string::npos) continue;
        std::string word = line.substr(at, 5);
        for (char& c : word) c = (char)std::toupper((unsigned char)c);
        if (word == "TRACK") cue.tracks++;
        if (word != "FILE " || !cue.file.empty()) continue;
        size_t from = line.find('"', at), to = line.rfind('"');
        if (from == std::string::npos || to <= from) {          /* without quotes: up to the type */
            from = at + 4;
            to = line.find_last_not_of(" \t\r");
            to = line.find_last_of(" \t", to);
        }
        if (to == std::string::npos || to <= from) continue;
        std::string name = line.substr(from + 1, to - from - 1);
        std::replace(name.begin(), name.end(), '\\', '/');
        std::error_code ec;
        const fs::path dir = path.parent_path();
        for (const fs::path& p : {dir / name, dir / fs::path(name).filename()})
            if (cue.file.empty() && fs::is_regular_file(p, ec)) cue.file = p;
    }
    /* The .bin renamed along with the .cue, which still says the old name. */
    for (const char* e : {".bin", ".img"}) {
        std::error_code ec;
        fs::path p = path;
        p.replace_extension(e);
        if (cue.file.empty() && fs::is_regular_file(p, ec)) cue.file = p;
    }
    return cue;
}

}  // namespace

/* --- .chd ------------------------------------------------------------------------------ */
struct SfexImage::Chd {
    chd_file* file = nullptr;
    std::vector<uint8_t> hunk;
    uint32_t held = UINT32_MAX, per_hunk = 0;
    ~Chd() { if (file) chd_close(file); }

    std::string open(const fs::path& path, uint32_t& sectors) {
        if (chd_open(path.string().c_str(), CHD_OPEN_READ, nullptr, &file) != CHDERR_NONE)
            return "This .chd cannot be opened.";
        const chd_header* const h = chd_get_header(file);
        if (!h || !h->hunkbytes || h->hunkbytes % CD_FRAME_SIZE || h->hunkbytes > 16u << 20) return kNotADisc;
        hunk.resize(h->hunkbytes);
        per_hunk = h->hunkbytes / CD_FRAME_SIZE;
        char text[256] = "", type[64] = "", sub[64] = "";
        uint32_t len = 0;
        int number = 0, frames = 0;
        const auto track = [&](uint32_t i) {
            return chd_get_metadata(file, CDROM_TRACK_METADATA2_TAG, i, text, sizeof text - 1, &len, nullptr, nullptr) == CHDERR_NONE ||
                   chd_get_metadata(file, CDROM_TRACK_METADATA_TAG, i, text, sizeof text - 1, &len, nullptr, nullptr) == CHDERR_NONE;
        };
        if (!track(0) || std::sscanf(text, "TRACK:%d TYPE:%63s SUBTYPE:%63s FRAMES:%d", &number, type, sub, &frames) != 4 ||
            frames <= 0 || !std::strcmp(type, "AUDIO") || track(1)) return kNotADisc;
        sectors = (uint32_t)frames;
        return "";
    }
    bool read(uint32_t lba, uint8_t* out) {
        if (held != lba / per_hunk) {
            held = UINT32_MAX;
            if (chd_read(file, lba / per_hunk, hunk.data()) != CHDERR_NONE) return false;
            held = lba / per_hunk;
        }
        std::memcpy(out, hunk.data() + (size_t)(lba % per_hunk) * CD_FRAME_SIZE, kRaw);
        return true;
    }
};

/* --- sectors --------------------------------------------------------------------------- */
SfexImage::SfexImage() = default;
SfexImage::~SfexImage() = default;
void SfexImage::close() {
    folder_.close();
    chd_.reset();
    if (bin_.is_open()) bin_.close();
    bin_.clear();
    sectors_ = 0;
}
std::string SfexImage::open(const fs::path& path) {
    close();
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return "The disc image is not there.";
    if (PS1::DiscFolder::is_map(path)) {
        if (!folder_.open(path)) return "The game files in the data folder are incomplete.";
        sectors_ = folder_.sectors;
        return "";
    }
    if (has_extension(path, ".chd")) {
        chd_ = std::make_unique<Chd>();
        uint32_t n = 0;
        const std::string why = chd_->open(path, n);
        if (!why.empty()) { close(); return why; }
        sectors_ = n;
        return "";
    }
    fs::path data = path;
    if (has_extension(path, ".cue")) {
        const Cue cue = read_cue(path);
        if (!cue.readable) return "The .cue file cannot be read.";
        if (cue.tracks > 1) return "This disc image has more than one track: it is not Street Fighter EX2 Plus.";
        if (cue.file.empty()) return "The .bin file of this .cue is missing: both have to be in the same folder.";
        data = cue.file;
    }
    static const uint8_t sync[12] = {0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0};
    uint8_t head[12] = {};
    const uint64_t size = fs::file_size(data, ec);
    bin_.open(data, std::ios::binary);
    if (ec || !bin_.is_open() || !bin_.read((char*)head, sizeof head)) { close(); return "The disc image cannot be read."; }
    if (std::memcmp(head, sync, sizeof sync)) {
        /* The .iso files with 2048 bytes per sector lost the music and the voices when they were copied. */
        uint8_t id[6] = {};
        bin_.seekg(16 * kData);
        bin_.read((char*)id, sizeof id);
        close();
        return std::memcmp(id + 1, "CD001", 5) ? kNotADisc
            : "This image has no music or voices (2048 bytes per sector). Use a .bin / .cue or .chd copy of the disc.";
    }
    sectors_ = (uint32_t)std::min<uint64_t>(size / kRaw, UINT32_MAX);
    return "";
}
bool SfexImage::raw(uint32_t lba, uint8_t* out) {
    if (lba >= sectors_) return false;
    if (chd_) return chd_->read(lba, out);
    if (!bin_.is_open()) return folder_.read_raw(lba, out);
    bin_.clear();
    bin_.seekg((std::streamoff)lba * kRaw);
    return (bool)bin_.read((char*)out, kRaw);
}
bool SfexImage::data(uint32_t lba, uint8_t* out) {
    uint8_t s[kRaw];
    if (!raw(lba, s) || (s[15] != 1 && (s[15] != 2 || (s[18] & 0x20u)))) return false;
    std::memcpy(out, s + (s[15] == 1 ? 16 : 24), kData);
    return true;
}

/* --- files ----------------------------------------------------------------------------- */
std::vector<SfexImage::File> SfexImage::list(const std::string& folder) {
    std::vector<File> out;
    uint8_t s[kData];
    File dir;
    if (folder.empty()) {
        if (!data(16, s) || std::memcmp(s + 1, "CD001", 5)) return out;
        dir.lba = le32(s + 158);
        dir.bytes = le32(s + 166);
    } else if (!find(folder, dir) || !dir.folder) {
        return out;
    }
    for (uint32_t i = 0, n = std::min((dir.bytes + kData - 1) / kData, 1024u); i < n; ++i) {
        if (!data(dir.lba + i, s)) break;
        for (uint32_t p = 0; p + 33u < kData && s[p] >= 34 && p + s[p] <= kData; p += s[p]) {
            const uint8_t* const e = s + p;
            if (e[32] > e[0] - 33) break;
            File f;
            f.name.assign((const char*)e + 33, e[32]);
            f.name = f.name.substr(0, f.name.find(';'));
            f.lba = le32(e + 2);
            f.bytes = le32(e + 10);
            f.folder = (e[25] & 2) != 0;
            if (f.name.size() > 1 || (!f.name.empty() && f.name[0] > 1)) out.push_back(f);     /* neither "." nor ".." */
        }
    }
    return out;
}
bool SfexImage::find(const std::string& path, File& out) {
    std::string want = path;
    for (char& c : want) c = c == '\\' ? '/' : (char)std::toupper((unsigned char)c);
    want.erase(0, want.find_first_not_of('/'));
    const size_t slash = want.rfind('/');
    const std::string name = want.substr(slash == std::string::npos ? 0 : slash + 1);
    if (name.empty()) return false;
    for (const File& f : list(slash == std::string::npos ? "" : want.substr(0, slash)))
        if (f.name == name) { out = f; return true; }
    return false;
}
bool SfexImage::read(const File& f, uint8_t* out) {
    uint8_t s[kData];
    for (uint32_t at = 0; at < f.bytes; at += kData) {
        if (!data(f.lba + at / kData, s)) return false;
        std::memcpy(out + at, s, std::min(kData, f.bytes - at));
    }
    return true;
}

/* --- questions ------------------------------------------------------------------------- */
fs::path sfex_image_data(const fs::path& path) { return has_extension(path, ".cue") ? read_cue(path).file : path; }

std::string sfex_image_check(const fs::path& path) {
    SfexImage image;
    SfexImage::File f;
    const std::string why = image.open(path);
    if (!why.empty()) return why;
    if (image.list().empty()) return kNotADisc;
    return image.find(kProgram, f) ? "" : "This is another disc. The game needs Street Fighter EX2 Plus, USA version (SLUS-01105).";
}
bool sfex_image_sha256(const fs::path& path, uint8_t out[32]) {
    SfexImage image;
    if (PS1::DiscFolder::is_map(path)) {
        /* The folder keeps the image's checksum, checked when it was created. */
        PS1::DiscFolder folder;
        if (!folder.open(path) || folder.sha256.size() != 64) return false;
        for (int i = 0; i < 32; ++i) out[i] = (uint8_t)std::stoul(folder.sha256.substr((size_t)i * 2, 2), nullptr, 16);
        return true;
    }
    if (!image.open(path).empty()) return false;
    psx_sha256_ctx sum;
    psx_sha256_init(&sum);
    uint8_t s[kRaw];
    for (uint32_t i = 0; i < image.sectors(); ++i) {
        if (!image.raw(i, s)) return false;
        psx_sha256_update(&sum, s, sizeof s);
    }
    psx_sha256_final(&sum, out);
    return true;
}
