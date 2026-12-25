/* sfex2p-port: la pantalla de primera vez (sfex_setup.cpp). */
#ifndef SFEX_SETUP_H
#define SFEX_SETUP_H
#include <filesystem>
#include <functional>
struct SfexFirstRun {
    std::filesystem::path saves, disc;      /* disc: el que se conoce; puede no estar */
    std::string title;
    bool fullscreen = false;
    std::function<void(const std::filesystem::path&)> remember;     /* el que eligio el jugador */
};
/* El disco a usar: data/disc.map o una imagen. {} = el jugador salio. */
std::filesystem::path sfex_setup_run(const SfexFirstRun& ask);
#endif
