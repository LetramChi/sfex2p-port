/* sfex_options.h - las opciones del port y sus enganches (sfex_options.cpp). */
#pragma once

#ifdef __cplusplus
#include <filesystem>
#include <string>
struct RecompLauncherCModProvider;

/* Lee lo elegido (mods/state.toml). */
void sfex_options_initialize(const std::filesystem::path& root);
/* Fija lo que rige en esta partida; disc: data/ o la imagen. */
void sfex_options_commit(const std::filesystem::path& disc);
/* Las que cambian la partida, para las repeticiones. */
const std::string& sfex_options_fingerprint();
/* Las paginas del menu F1. */
const RecompLauncherCModProvider* sfex_options_launcher_provider();
extern "C" {
#endif

void sfex_options_activate(void);       /* al empezar: reinicia y activa cada funcion */
void sfex_options_vblank(void);         /* una vez por cuadro */
void sfex_options_state_loaded(void);   /* despues de cargar un estado */

#ifdef __cplusplus
}
#endif
