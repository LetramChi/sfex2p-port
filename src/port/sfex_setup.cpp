/* sfex2p-port: the start without a launcher (docs/NATIVE.md).
 *
 * sfex_host.cpp calls sfex_setup_run() before each session. With the files in data/ it answers at once and nothing is seen.
 * If not:
 *
 *   - it knows the disc image: it copies it to data/ and shows the progress;
 *   - it does not know it, or it is from another game: it asks for it (button, or drop it on the window);
 *   - the copy cannot be made: it says why and lets you play from the image.
 *
 * It works with mouse, keyboard or controller. The window is its own and closes before
 * the game opens its own. */
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "font8x8_basic.h"
#include "sfex_data.h"
#include "sfex_image.h"
#include "sfex_panel.h"
#include "sfex_setup.h"
extern "C" {
#include "sfex_log.h"
}

namespace fs = std::filesystem;
namespace {

/* --- drawing ---------------------------------------------------------------- */
struct Color { uint8_t r, g, b; };
constexpr Color kPanel{20, 14, 30}, kLine{190, 40, 44}, kTitle{240, 150, 60}, kText{236, 236, 240},
    kDim{150, 146, 165}, kBad{255, 120, 100}, kButton{44, 34, 60}, kTrack{40, 32, 54};

struct Canvas {
    int w = 0, h = 0, s = 1;
    std::vector<uint8_t> art, px;
    void size(int nw, int nh) {
        if (nw == w && nh == h) return;
        w = nw; h = nh; s = std::max(1, std::min(h / 290, w / 560));
        art.assign((size_t)w * h * 4, 255);
        sfex_panel_builtin_art(art.data(), w, h);
    }
    void rect(int x, int y, int rw, int rh, Color c) {
        const int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
        for (int j = std::max(0, y); j < y1; ++j)
            for (int i = std::max(0, x); i < x1; ++i) {
                uint8_t* p = &px[((size_t)j * w + i) * 4];
                p[0] = c.r; p[1] = c.g; p[2] = c.b;
            }
    }
    void text(int x, int y, const std::string& t, Color c, int k = 1) {
        const int z = s * k;
        for (unsigned char ch : t) {
            if (ch >= 128) ch = '?';
            for (int r = 0; r < 8; ++r)
                for (int b = 0; b < 8; ++b)
                    if (font8x8_basic[ch][r] & (1u << b)) rect(x + b * z, y + r * z, z, z, c);
            x += 8 * z;
        }
    }
};

std::vector<std::string> wrap(const std::string& t, size_t width) {
    std::vector<std::string> out;
    std::string line, word;
    auto flush_word = [&] {
        while (word.size() > width) {              /* a long path */
            if (!line.empty()) { out.push_back(line); line.clear(); }
            out.push_back(word.substr(0, width));
            word.erase(0, width);
        }
        if (!line.empty() && line.size() + 1 + word.size() > width) { out.push_back(line); line.clear(); }
        if (!word.empty()) line += (line.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : t) {
        if (c == '\n') { flush_word(); out.push_back(line); line.clear(); }
        else if (c == ' ') flush_word();
        else word += c;
    }
    flush_word();
    if (!line.empty()) out.push_back(line);
    return out;
}

/* --- file picker: it answers from another thread ----------------------------- */
struct Picked {
    std::mutex lock;
    bool open = false, answered = false;
    std::string path, error;
} g_picked;

void SDLCALL on_picked(void*, const char* const* files, int) {
    std::lock_guard<std::mutex> g(g_picked.lock);
    g_picked.answered = true;
    g_picked.path = files && files[0] ? files[0] : "";
    if (!files) g_picked.error = "No file window here. Drop the disc image on this window.";
}

enum class Page { Ask, Copy, Failed };
enum class Act { Choose, Retry, Image, Ask, Keep, Cancel, Quit };
struct Button { Act act; const char* label; SDL_FRect box; };

class Setup {
public:
    explicit Setup(const SfexFirstRun& ask) : ask_(ask), image_(ask.disc) {}

    fs::path run() {
        if (image_known()) {
            const std::string why = sfex_image_check(image_);
            if (why.empty()) copy();
            else choose(why);
        } else {
            choose("");
        }
        if (!open()) {
            sfex_logf("sfex: first time: no window (%s)\n", SDL_GetError());
            sfex_data_cancel();
            return image_known() ? image_ : fs::path{};
        }
        while (!over_) {
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e, 30)) do event(e); while (SDL_PollEvent(&e));
            step();
            if (!over_) draw();
        }
        close();
        return result_;
    }

private:
    bool image_known() const { return sfex_data_image_here(image_); }

    /* --- steps ------------------------------------------------------------- */
    void choose(const std::string& error) { page_ = Page::Ask; error_ = error; focus_ = 0; }
    void copy() {
        page_ = Page::Copy; error_.clear(); focus_ = 0;
        sfex_data_start(ask_.saves, image_);
    }
    void finish(const fs::path& p) { result_ = p; over_ = true; }
    void take(const std::string& utf8) {
        fs::path p = fs::u8path(utf8);
        const std::string why = sfex_image_check(p);
        sfex_logf("sfex: first time: %s\n", why.empty() ? "disc accepted" : why.c_str());
        if (!why.empty()) return choose(why);
        image_ = p;
        ask_.remember(p);
        copy();
    }
    void act(Act a) {
        switch (a) {
        case Act::Choose: {
            {
                std::lock_guard<std::mutex> g(g_picked.lock);
                if (g_picked.open) return;
                g_picked.open = true; g_picked.answered = false;
                g_picked.path.clear(); g_picked.error.clear();
            }
            static const SDL_DialogFileFilter kFilters[] = {
                {"Disc image (.cue .bin .chd)", "cue;bin;chd;img;iso"}, {"All files", "*"}};
            SDL_ShowOpenFileDialog(on_picked, nullptr, window_, kFilters, 2, nullptr, false);
            break;
        }
        case Act::Retry: copy(); break;
        case Act::Image: finish(image_); break;
        case Act::Ask: asked_ = true; focus_ = 0; break;
        case Act::Keep: asked_ = false; focus_ = 0; break;
        case Act::Cancel: sfex_data_cancel(); finish({}); break;
        case Act::Quit: finish({}); break;
        }
    }
    void step() {
        std::string path;
        {
            std::lock_guard<std::mutex> g(g_picked.lock);
            if (g_picked.open && g_picked.answered) {
                g_picked.open = false;
                path = g_picked.path;
                if (!g_picked.error.empty()) error_ = g_picked.error;
            }
        }
        if (!path.empty() && page_ != Page::Copy) take(path);
        if (page_ != Page::Copy || over_) return;
        const SfexDataCopy c = sfex_data_poll();
        permille_ = c.permille;
        if (!c.done) return;
        if (c.error.empty()) {
            const fs::path map = sfex_data_ready(ask_.saves, image_);
            finish(map.empty() ? image_ : map);
        } else {
            page_ = Page::Failed; error_ = c.error; focus_ = 0;
        }
    }

    /* --- window ------------------------------------------------------------- */
    bool open() {
        SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "permonitorv2");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return false;
        /* The size the game's window will have (16:9, three quarters of the height). */
        int w = 1280, h = 720;
        const SDL_DisplayID d = SDL_GetPrimaryDisplay();
        SDL_Rect u;
        if (const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(d)) {
            h = std::max(480, m->h * 3 / 4 / 8 * 8);
            w = h * 16 / 9;
        }
        if (SDL_GetDisplayUsableBounds(d, &u) && u.w > 0) {
            if (w > u.w * 95 / 100) { w = u.w * 95 / 100; h = w * 9 / 16; }
            if (h > u.h - 48) { h = u.h - 48; w = h * 16 / 9; }
        }
        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (ask_.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
        window_ = SDL_CreateWindow(ask_.title.c_str(), w, h, flags);
        renderer_ = window_ ? SDL_CreateRenderer(window_, nullptr) : nullptr;
        if (!renderer_) { close(); return false; }
        int n = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
            for (int i = 0; i < n; ++i) add_pad(ids[i]);
            SDL_free(ids);
        }
        return true;
    }
    void close() {
        for (SDL_Gamepad* p : pads_) SDL_CloseGamepad(p);
        pads_.clear();
        if (texture_) SDL_DestroyTexture(texture_);
        if (renderer_) SDL_DestroyRenderer(renderer_);
        if (window_) SDL_DestroyWindow(window_);
        texture_ = nullptr; renderer_ = nullptr; window_ = nullptr;
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);   /* nothing goes to the game */
    }
    void add_pad(SDL_JoystickID id) {
        if (SDL_GetGamepadFromID(id)) return;
        if (SDL_Gamepad* p = SDL_OpenGamepad(id)) pads_.push_back(p);
    }

    std::vector<Button> buttons() const {
        switch (page_) {
        case Page::Ask: return {{Act::Choose, "CHOOSE DISC IMAGE", {}}, {Act::Quit, "QUIT", {}}};
        case Page::Copy:             /* one key too many must not stop it */
            if (asked_) return {{Act::Keep, "KEEP COPYING", {}}, {Act::Cancel, "STOP AND QUIT", {}}};
            return {{Act::Ask, "CANCEL", {}}};
        default: return {{Act::Retry, "TRY AGAIN", {}}, {Act::Image, "PLAY FROM THE DISC IMAGE", {}},
                         {Act::Choose, "CHOOSE ANOTHER", {}}, {Act::Quit, "QUIT", {}}};
        }
    }
    void event(const SDL_Event& e) {
        if (over_) return;
        const int n = (int)shown_.size();
        auto move = [&](int by) { if (n) focus_ = (focus_ + by + n) % n; };
        auto press = [&] { if (focus_ >= 0 && focus_ < n) act(shown_[(size_t)focus_].act); };
        auto leave = [&] { act(page_ == Page::Copy ? Act::Cancel : Act::Quit); };
        auto at = [&](float x, float y) {
            const float z = SDL_GetWindowPixelDensity(window_);
            for (int i = 0; i < n; ++i) {
                const SDL_FRect& b = shown_[(size_t)i].box;
                if (x * z >= b.x && x * z < b.x + b.w && y * z >= b.y && y * z < b.y + b.h) return i;
            }
            return -1;
        };
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: leave(); break;
        case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat) break;
            switch (e.key.key) {
            case SDLK_UP: case SDLK_LEFT: move(-1); break;
            case SDLK_DOWN: case SDLK_RIGHT: case SDLK_TAB: move(1); break;
            case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
                if (!(e.key.mod & SDL_KMOD_ALT)) press();
                break;
            case SDLK_ESCAPE:
                if (page_ == Page::Copy) act(asked_ ? Act::Keep : Act::Ask);
                else leave();
                break;
            default: break;
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED: add_pad(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: case SDL_GAMEPAD_BUTTON_DPAD_LEFT: move(-1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: move(1); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: press(); break;
            default: break;
            }
            break;
        case SDL_EVENT_MOUSE_MOTION: {
            const int i = at(e.motion.x, e.motion.y);
            if (i >= 0) focus_ = i;
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const int i = at(e.button.x, e.button.y);
            if (i >= 0 && e.button.button == SDL_BUTTON_LEFT) { focus_ = i; press(); }
            break;
        }
        case SDL_EVENT_DROP_FILE:
            if (e.drop.data && page_ != Page::Copy) take(e.drop.data);
            break;
        default: break;
        }
    }

    void draw() {
        int w = 0, h = 0;
        SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
        if (w < 16 || h < 16) return;
        if (w != c_.w || h != c_.h) {
            c_.size(w, h);
            if (texture_) SDL_DestroyTexture(texture_);
            texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
        }
        c_.px = c_.art;
        const int s = c_.s, bw = 520 * s, bh = 236 * s, x = (w - bw) / 2, y = (h - bh) / 2;
        const int left = x + 20 * s, chars = (bw - 40 * s) / (8 * s);
        c_.rect(x, y, bw, bh, kPanel);
        c_.rect(x, y, bw, 2 * s, kLine);
        c_.text(left, y + 14 * s, "SFEX2 PLUS", kTitle);
        c_.text(left + 88 * s, y + 14 * s, "SETUP", kText);
        c_.rect(left, y + 30 * s, bw - 40 * s, s, kTrack);

        int ty = y + 44 * s;
        auto say = [&](const std::string& t, Color c, int most = 6) {
            for (const std::string& l : wrap(t, (size_t)chars)) {
                if (most-- <= 0) break;
                c_.text(left, ty, l, c);
                ty += 12 * s;
            }
            ty += 8 * s;
        };
        if (page_ == Page::Ask) {
            say("Choose your disc image of Street Fighter EX2 Plus, USA version (SLUS-01105): "
                ".cue, .bin or .chd.", kText);
            say("The game files are copied to the data folder once. After that the disc image is "
                "no longer needed.", kDim);
            say("You can also drop the file on this window.", kDim);
            if (!error_.empty()) say(error_, kBad, 4);
        } else if (page_ == Page::Copy) {
            say("Preparing the game files. This happens only once.", kText);
            say(shown_path(), kDim, 3);
            const int track = bw - 40 * s, by = ty + 8 * s;
            c_.rect(left, by, track, 14 * s, kTrack);
            c_.rect(left, by, (int)((int64_t)track * permille_ / 1000), 14 * s, kLine);
            ty = by + 24 * s;
            say((permille_ < 500 ? "Copying... " : "Checking the copy... ") +
                std::to_string(permille_ / 10) + "%", kText);
        } else {
            say("The game files could not be prepared:", kText);
            std::string e = error_;
            if (!e.empty()) e[0] = (char)std::toupper((unsigned char)e[0]);
            say(e + ".", kBad, 4);
            say("You can still play from the disc image; the copy is tried again next time.", kDim);
        }

        shown_ = buttons();
        focus_ = std::min(focus_, (int)shown_.size() - 1);
        int bx = left, by = y + bh - 34 * s;
        if (page_ == Page::Failed) by -= 26 * s;        /* two rows */
        for (size_t i = 0; i < shown_.size(); ++i) {
            Button& b = shown_[i];
            const int n = (int)std::strlen(b.label), wide = (n * 8 + 20) * s;
            if (bx + wide > x + bw - 20 * s) { bx = left; by += 26 * s; }
            b.box = {(float)bx, (float)by, (float)wide, (float)(20 * s)};
            c_.rect(bx, by, wide, 20 * s, (int)i == focus_ ? kLine : kButton);
            c_.text(bx + 10 * s, by + 6 * s, b.label, kText);
            bx += wide + 8 * s;
        }
        SDL_UpdateTexture(texture_, nullptr, c_.px.data(), w * 4);
        SDL_RenderClear(renderer_);
        SDL_RenderTexture(renderer_, texture_, nullptr, nullptr);
        SDL_RenderPresent(renderer_);
    }
    std::string shown_path() const {          /* whole: it may come remembered */
        fs::path p = image_;
        const auto u = p.make_preferred().u8string();
        /* The letters here have no accents: each one goes without it. */
        static const char kPlain[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
        std::string t = "From: ";
        for (size_t i = 0; i < u.size(); ++i) {
            const unsigned char c = (unsigned char)u[i], next = i + 1 < u.size() ? (unsigned char)u[i + 1] : 0;
            if (c == 0xC3 && next >= 0x80) { t += kPlain[next - 0x80]; ++i; }
            else if (c < 0x80) t += (char)c;
            else if (c >= 0xC0) t += '?';         /* another letter: one mark for all its bytes */
        }
        return t;
    }

    const SfexFirstRun& ask_;
    fs::path image_, result_;
    Page page_ = Page::Ask;
    std::string error_;
    int focus_ = 0, permille_ = 0;
    bool over_ = false, asked_ = false;
    std::vector<Button> shown_;
    std::vector<SDL_Gamepad*> pads_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    Canvas c_;
};

}  // namespace

fs::path sfex_setup_run(const SfexFirstRun& ask) {
    /* A remembered disc.map is data/'s: it is good if the files are still there. */
    const bool kept = PS1::DiscFolder::is_map(ask.disc);
    fs::path map = sfex_data_ready(ask.saves, kept ? fs::path{} : ask.disc);
    if (map.empty() && sfex_data_image_here(ask.disc)) {
        /* The remembered image is from another game, but the files are already here. */
        if (!sfex_image_check(ask.disc).empty()) map = sfex_data_ready(ask.saves, {});
    }
    return map.empty() ? Setup(ask).run() : map;
}
