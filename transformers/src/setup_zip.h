#pragma once
// A .zip read by its directory, for the setup screen (setup_screen.h): the package that has the disc's image, the manual and the
// program in one file is installed from as it is, without room for it unpacked. The image is read in its place in the zip when
// it was put there uncompressed (what tools that make the package do: a disc's films do not get smaller); anything else is
// written out first. Zips of more than 4 GB too.

#include "setup_disc.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace setup_zip
{
    struct Item
    {
        std::string name; // "Para instalar/Manual/en/01.jpg"; a folder's ends in /
        uint64_t packed = 0, size = 0, header = 0;
        uint32_t crc = 0;
        int method = 0; // (0 as it is, 8 deflate)
        bool locked = false;
    };

    class Zip
    {
    public:
        Zip() = default;
        ~Zip();
        Zip(const Zip &) = delete;
        Zip &operator=(const Zip &) = delete;

        // `file` is this one's from here on.
        bool open(FILE *file, std::string &problem);
        const std::vector<Item> &items() const { return m_items; }
        const Item *find(const std::string &name) const;

        // Where an item's bytes begin in the file; 0: the zip is damaged.
        uint64_t dataAt(const Item &item);
        // Written to `to`, whole and with its checksum or not at all. The progress goes on from where it is.
        bool extract(const Item &item, const std::filesystem::path &to, setup_disc::Progress &progress, std::string &problem);

    private:
        bool readAt(uint64_t at, void *into, size_t bytes);
        FILE *m_file = nullptr;
        uint64_t m_size = 0;
        std::vector<Item> m_items;
    };
}
