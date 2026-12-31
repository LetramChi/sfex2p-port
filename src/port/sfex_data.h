/* sfex2p-port: the game's files in data/, without the disc (sfex_data.cpp). */
#ifndef SFEX_DATA_H
#define SFEX_DATA_H

#ifdef __cplusplus
#include <filesystem>
#include <string>
/* First-time screen. ready: disc.map if it is good (and comes from image, if it is there). */
struct SfexDataCopy { int permille = 0; bool done = false; std::string error; };
/* Which disc to use. Look: not checked yet; Boot: about to play. Returns data/disc.map if
 * it is good; if not, the image, and when playing it starts copying it. */
enum class SfexDataAsk { Look, Boot };
std::filesystem::path sfex_data_choose(const std::filesystem::path& saves, const std::filesystem::path& image, SfexDataAsk ask);
std::filesystem::path sfex_data_ready(const std::filesystem::path& saves, const std::filesystem::path& image);
bool sfex_data_image_here(const std::filesystem::path& image);
void sfex_data_start(const std::filesystem::path& saves, const std::filesystem::path& image);
SfexDataCopy sfex_data_poll();
void sfex_data_cancel();
extern "C" {
#endif
void sfex_data_vblank(void);    /* tells when the copy finished */
int  sfex_data_copy_now(const char* root, const char* image);   /* tests */
#ifdef __cplusplus
}
#endif

#endif
