/* sfex2p-port: volante JogCon y archivos de otros discos, que este juego no usa (ver sfex_slim.c). */
#include <cstdint>

#include "mod_media.h"
#include "mod_plugins.h"
#include "psx_jogcon_ffb_sdl.h"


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
