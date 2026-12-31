/* sfex_options.h - the port's options and their hooks (sfex_options.cpp). */
#pragma once

#ifdef __cplusplus
#include <filesystem>
#include <string>
struct MenuPages;

/* Reads what was chosen (mods/state.toml). */
void sfex_options_initialize(const std::filesystem::path& root);
/* Fixes what applies in this session; disc: data/ or the image. */
void sfex_options_commit(const std::filesystem::path& disc);
/* Those that change the game, for the replays. */
const std::string& sfex_options_fingerprint();
/* The pages of the F1 menu. */
const MenuPages* sfex_options_pages();
extern "C" {
#endif

void sfex_options_activate(void);       /* at the start: resets and turns on each feature */
void sfex_options_vblank(void);         /* once per frame */
void sfex_options_state_loaded(void);   /* after loading a state */

#ifdef __cplusplus
}
#endif
