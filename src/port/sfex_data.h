/* sfex2p-port: los archivos del juego en data/, sin el disco (sfex_data.cpp). */
#ifndef SFEX_DATA_H
#define SFEX_DATA_H

#ifdef __cplusplus
#include <filesystem>
#include <string>
/* Pantalla de primera vez. ready: disc.map si sirve (y sale de image, si esta). */
struct SfexDataCopy { int permille = 0; bool done = false; std::string error; };
/* Que disco usar. Look: todavia no se comprobo; Boot: se va a jugar. Devuelve data/disc.map si
 * sirve; si no, la imagen, y al jugar empieza a copiarla. */
enum class SfexDataAsk { Look, Boot };
std::filesystem::path sfex_data_choose(const std::filesystem::path& saves, const std::filesystem::path& image, SfexDataAsk ask);
std::filesystem::path sfex_data_ready(const std::filesystem::path& saves, const std::filesystem::path& image);
bool sfex_data_image_here(const std::filesystem::path& image);
void sfex_data_start(const std::filesystem::path& saves, const std::filesystem::path& image);
SfexDataCopy sfex_data_poll();
void sfex_data_cancel();
extern "C" {
#endif
void sfex_data_vblank(void);    /* avisa cuando la copia termino */
int  sfex_data_copy_now(const char* root, const char* image);   /* pruebas */
#ifdef __cplusplus
}
#endif

#endif
