/* sfex2p-port: reading the game's disc, from an image or from data/ (sfex_image.cpp). */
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
    /* .cue, .bin / .img (2352 bytes per sector), .chd or data/disc.map. "" = open; if not,
     * why not, to show it to the player. */
    std::string open(const std::filesystem::path& path);
    void close();
    bool is_open() const { return sectors_ != 0; }
    uint32_t sectors() const { return sectors_; }
    bool raw(uint32_t lba, uint8_t* out);           /* 2352 bytes */
    bool data(uint32_t lba, uint8_t* out);          /* 2048; false if the sector is not a data one */
    std::vector<File> list(const std::string& folder = "");
    bool find(const std::string& path, File& out);  /* "FOLDER/FILE.EXT" */
    bool read(const File& f, uint8_t* out);         /* f.bytes */

private:
    struct Chd;
    PS1::DiscFolder folder_;
    std::unique_ptr<Chd> chd_;
    std::ifstream bin_;
    uint32_t sectors_ = 0;
};

/* The file that has the data: a .cue's .bin; if not, itself. {} = a .cue without its .bin. */
std::filesystem::path sfex_image_data(const std::filesystem::path& path);
/* Is it the game? "" = yes; if not, why not. */
std::string sfex_image_check(const std::filesystem::path& path);
/* Checksum of all the sectors: the same for the .bin, its .chd and data/. */
bool sfex_image_sha256(const std::filesystem::path& path, uint8_t out[32]);
#endif
