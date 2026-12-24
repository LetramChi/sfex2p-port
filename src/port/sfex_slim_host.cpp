/* sfex2p-port: mouse, volante JogCon y archivos de otros discos, que este juego no usa (ver sfex_slim.c). */
#include <cstdint>

#include "../../psxrecomp/runtime/src/local_mouse_sdl.h"
#include "mod_media.h"
#include "mod_plugins.h"
#include "psx_jogcon_ffb_sdl.h"

void psx_local_mouse_clear() {}
bool psx_local_mouse_installed() { return false; }
void psx_local_mouse_reset() {}
void psx_local_mouse_begin(SDL_Window*, bool) {}
bool psx_local_mouse_event(const SDL_Event&) { return false; }
void psx_local_mouse_pad(bool, bool, uint16_t, uint8_t&, uint8_t&) {}

extern "C" {
int psx_mod_set_local_mouse_policy(const PSXModMousePolicy*) { return 0; }
int psx_mod_set_local_mouse_persistent_capture(int) { return 0; }
int psx_mod_set_local_mouse_capture_across_transitions(int) { return 0; }

int  psx_jogcon_haptic_open(PsxJogconHaptic*, void*) { return 0; }
void psx_jogcon_haptic_close(PsxJogconHaptic*) {}
PsxJogconFfbBackend psx_jogcon_haptic_backend(PsxJogconHaptic*) { return PsxJogconFfbBackend{}; }
}

namespace PSXRecompV4 {
bool load_mod_media(const std::filesystem::path&, const std::string&, uint64_t, const std::string&,
                    std::shared_ptr<const std::vector<uint8_t>>& bytes, std::string* error)
{
    bytes.reset();
    if (error) *error = "not supported by this port";
    return false;
}
}
