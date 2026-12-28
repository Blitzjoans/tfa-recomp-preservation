#pragma once
// The player's disc, for the setup screen (setup_screen.h): its image (.iso) or the disc itself in a drive, read, checked and
// copied into the game folder. What tools/extract_iso.py does for a build, inside the program: a first start needs no Python.
//
// Nothing is written before the disc is known to be the right one: the release's executable is on it, with its checksum, and
// the image is whole. Each file is written beside its place (.part) and named when it is complete, the executable last, so a
// copy that is stopped goes on where it was and the game is never found half there.
//
// Problems are the English texts of menu_words.inc.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace setup_disc
{
    // Told by the work, on its thread; read by the screen, on the window's.
    struct Progress
    {
        std::atomic<uint64_t> done{0}, total{0}; // (total 0: not known)
        std::atomic<bool> stop{false};
        void file(const std::string &name);
        std::string file() const;

    private:
        mutable std::mutex m_lock;
        std::string m_file;
    };

    // The release this program is made for.
    struct Release
    {
        std::string elf;    // "SLES_523.88"
        std::string serial; // "SLES-52388"
        uint32_t crc = 0;
    };

    class Disc
    {
    public:
        struct File
        {
            std::string name;    // "FMV/CG/EP01/N1_1.PSS"
            uint64_t at = 0;     // (in the image)
            uint64_t size = 0;
        };

        Disc() = default;
        ~Disc();
        Disc(const Disc &) = delete;
        Disc &operator=(const Disc &) = delete;

        // An image, or a folder that has the disc's files (a drive with the disc in it, a disc extracted before).
        bool open(const std::filesystem::path &path, std::string &problem);
        // The same with a file already open (Android: what its picker gives), closed with this.
        bool openDescriptor(int descriptor, std::string &problem);
        // An image inside another file (a .zip that has it as it is), closed with this. `size` 0: the whole file.
        bool openPart(FILE *file, uint64_t at, uint64_t size, std::string &problem);

        const std::vector<File> &files() const { return m_files; }
        const File *find(const std::string &name) const; // (capitals or not)
        bool video() const { return m_video; }           // (a DVD-Video, a film for a player under the television)

        // Whether this is the release's disc, whole.
        bool check(const Release &release, Progress &progress, std::string &problem);
        // What the player chose (Android's address; a path is known by itself): a copy that was stopped goes on from the same one.
        void named(const std::string &source) { m_source = source; }
        // All of it into `folder`; a file there with its size is left as it is, unless a stopped copy from another disc left it.
        bool copyAll(const Release &release, const std::filesystem::path &folder, Progress &progress, std::string &problem);
        // One of its files. The progress goes on from where it is.
        bool copy(const File &file, const std::filesystem::path &to, Progress &progress, std::string &problem, uint32_t *crc = nullptr);
        bool read(const File &file, uint64_t from, void *into, size_t bytes);

    private:
        bool openImage(std::string &problem, uint64_t size);
        bool readAt(uint64_t at, void *into, size_t bytes);
        FILE *m_image = nullptr;
        uint64_t m_size = 0, m_base = 0; // (the image's bytes, and where they begin in the file)
        std::filesystem::path m_folder; // (its files as files; empty: an image)
        std::vector<File> m_files;
        bool m_video = false;
        std::string m_source;
    };

    // `path` opened for reading (its name in any script).
    FILE *openFile(const std::filesystem::path &path, const char *mode);
    bool seekTo(FILE *f, uint64_t at);
    uint64_t sizeOf(FILE *f);
    uint32_t crc32(uint32_t crc, const uint8_t *data, size_t bytes);
    // A path's text in UTF-8.
    std::string text(const std::filesystem::path &path);
    // The bytes free where `folder` is or will be (0: not known).
    uint64_t freeAt(const std::filesystem::path &folder);
}
