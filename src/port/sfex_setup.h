/* sfex2p-port: the first-time screen (sfex_setup.cpp). */
#ifndef SFEX_SETUP_H
#define SFEX_SETUP_H
#include <filesystem>
#include <functional>
struct SfexFirstRun {
    std::filesystem::path saves, disc;      /* disc: the known one; it may not be there */
    std::string title;
    bool fullscreen = false;
    std::function<void(const std::filesystem::path&)> remember;     /* the one the player chose */
};
/* The disc to use: data/disc.map or an image. {} = the player left. */
std::filesystem::path sfex_setup_run(const SfexFirstRun& ask);
#endif
