/* sfex2p-port: leer el disco del juego, de una imagen o de data/ (sfex_image.cpp). */
#ifndef SFEX_IMAGE_H
#define SFEX_IMAGE_H
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "sfex_folder.h"

class SfexImage {
public:
    struct File { std::string name; uint32_t lba = 0, bytes = 0; bool folder = false; };

    SfexImage();
    ~SfexImage();
    /* .cue, .bin / .img (2352 bytes por sector), .chd o data/disc.map. "" = abierta; si no,
     * por que no, para mostrarselo al jugador. */
    std::string open(const std::filesystem::path& path);
    void close();
    bool is_open() const { return sectors_ != 0; }
    uint32_t sectors() const { return sectors_; }
    bool raw(uint32_t lba, uint8_t* out);           /* 2352 bytes */
    bool data(uint32_t lba, uint8_t* out);          /* 2048; false si el sector no es de datos */
    std::vector<File> list(const std::string& folder = "");
    bool find(const std::string& path, File& out);  /* "CARPETA/ARCHIVO.EXT" */
    bool read(const File& f, uint8_t* out);         /* f.bytes */

private:
    struct Chd;
    PS1::DiscFolder folder_;
    std::unique_ptr<Chd> chd_;
    std::ifstream bin_;
    uint32_t sectors_ = 0;
};

/* El archivo que tiene los datos: el .bin de un .cue; si no, el mismo. {} = un .cue sin su .bin. */
std::filesystem::path sfex_image_data(const std::filesystem::path& path);
/* Es el juego? "" = si; si no, por que no. */
std::string sfex_image_check(const std::filesystem::path& path);
/* Suma de todos los sectores: la misma para el .bin, su .chd y data/. */
bool sfex_image_sha256(const std::filesystem::path& path, uint8_t out[32]);
#endif
