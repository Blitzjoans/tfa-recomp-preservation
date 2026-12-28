// The player's disc read, checked and copied: setup_disc.h has the long form.
#if !defined(__vita__)

#include "setup_disc.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <system_error>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace setup_disc
{
    namespace
    {
        constexpr uint64_t kSector = 2048;
        constexpr size_t kBlock = 4u << 20;
        constexpr const char *kCut = "The disc image is not complete: its end is missing. Copy it again.";
        constexpr const char *kUnreadable = "The file cannot be read.";
        constexpr const char *kStopped = "Stopped.";

        std::string upper(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return s;
        }

        uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

        // A name on the disc that can be a file's here (an image is somebody's file: nothing in it may point elsewhere).
        bool plain(const std::string &name)
        {
            if (name.empty() || name == "." || name == "..")
                return false;
            return std::all_of(name.begin(), name.end(), [](unsigned char c)
                               { return c > 0x20 && c < 0x7F && !std::strchr("/\\:*?\"<>|", c); });
        }
    }

    uint32_t crc32(uint32_t crc, const uint8_t *data, size_t bytes)
    {
        static const auto table = []
        {
            std::unique_ptr<uint32_t[]> t(new uint32_t[256]);
            for (uint32_t i = 0; i < 256; ++i)
            {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k)
                    c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                t[i] = c;
            }
            return t;
        }();
        crc = ~crc;
        for (size_t i = 0; i < bytes; ++i)
            crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
        return ~crc;
    }

    bool seekTo(FILE *f, uint64_t at)
    {
#if defined(_WIN32)
        return _fseeki64(f, static_cast<long long>(at), SEEK_SET) == 0;
#else
        return fseeko(f, static_cast<off_t>(at), SEEK_SET) == 0;
#endif
    }

    uint64_t sizeOf(FILE *f)
    {
#if defined(_WIN32)
        return _fseeki64(f, 0, SEEK_END) == 0 ? static_cast<uint64_t>(std::max(0ll, _ftelli64(f))) : 0u;
#else
        return fseeko(f, 0, SEEK_END) == 0 ? static_cast<uint64_t>(std::max<off_t>(0, ftello(f))) : 0u;
#endif
    }

    void Progress::file(const std::string &name)
    {
        std::lock_guard lock(m_lock);
        m_file = name;
    }

    std::string Progress::file() const
    {
        std::lock_guard lock(m_lock);
        return m_file;
    }

    FILE *openFile(const fs::path &path, const char *mode)
    {
#if defined(_WIN32)
        return _wfopen(path.c_str(), std::wstring(mode, mode + std::strlen(mode)).c_str());
#else
        return std::fopen(path.c_str(), mode);
#endif
    }

    std::string text(const fs::path &path)
    {
        const auto u = path.u8string();
        return std::string(u.begin(), u.end());
    }

    uint64_t freeAt(const fs::path &folder)
    {
        std::error_code e;
        for (fs::path p = fs::absolute(folder, e); !p.empty(); p = p.parent_path())
        {
            if (const fs::space_info s = fs::space(p, e); !e)
                return static_cast<uint64_t>(s.available);
            if (p == p.parent_path())
                break;
        }
        return 0u;
    }

    Disc::~Disc()
    {
        if (m_image)
            std::fclose(m_image);
    }

    bool Disc::open(const fs::path &path, std::string &problem)
    {
        std::error_code dated;
        const auto written = fs::last_write_time(path, dated);
        m_source = text(path) + (dated ? std::string() : " " + std::to_string(static_cast<long long>(written.time_since_epoch().count())));
        std::error_code e;
        if (!fs::is_directory(path, e))
        {
            m_image = openFile(path, "rb");
            return openImage(problem, 0u);
        }
        m_folder = path;
        for (fs::recursive_directory_iterator i(path, fs::directory_options::skip_permission_denied, e), last; !e && i != last; i.increment(e))
        {
            std::error_code f;
            if (i.depth() == 0 && i->is_directory(f) && upper(text(i->path().filename())) == "VIDEO_TS")
                m_video = true;
            if (!i->is_regular_file(f) || m_files.size() > 20000u)
                continue;
            File file;
            file.name = text(i->path().lexically_relative(path));
            std::replace(file.name.begin(), file.name.end(), '\\', '/');
            file.size = i->file_size(f);
            m_files.push_back(std::move(file));
        }
        if (e || m_files.empty())
        {
            problem = kUnreadable;
            return false;
        }
        return true;
    }

    bool Disc::openDescriptor(int descriptor, std::string &problem)
    {
#if defined(_WIN32)
        (void)descriptor;
#else
        m_image = descriptor >= 0 ? fdopen(descriptor, "rb") : nullptr;
        if (!m_image && descriptor >= 0)
            ::close(descriptor);
#endif
        return openImage(problem, 0u);
    }

    bool Disc::openPart(FILE *file, uint64_t at, uint64_t size, std::string &problem)
    {
        m_image = file;
        m_base = at;
        return openImage(problem, size);
    }

    bool Disc::readAt(uint64_t at, void *into, size_t bytes)
    {
        return m_image && at + bytes <= m_size && seekTo(m_image, m_base + at) && std::fread(into, 1, bytes, m_image) == bytes;
    }

    bool Disc::openImage(std::string &problem, uint64_t size)
    {
        if (!m_image)
        {
            problem = kUnreadable;
            return false;
        }
        std::setvbuf(m_image, nullptr, _IONBF, 0); // (read in large pieces)
        m_size = size > 0u ? size : sizeOf(m_image);
        uint8_t first[16] = {}, volume[kSector] = {};
        readAt(0, first, sizeof(first));
        const auto starts = [&](const char *with, size_t n) { return std::memcmp(first, with, n) == 0; };
        if (starts("PK\x03\x04", 4) || starts("7z\xBC\xAF", 4) || starts("Rar!", 4) || starts("\x1F\x8B", 2) || starts("CISO", 4) ||
            starts("ZISO", 4) || starts("MComprHD", 8))
        {
            problem = "That file is compressed. Unpack it first: the disc's image is a file of about 4 GB that ends in .iso.";
            return false;
        }
        if (!readAt(16 * kSector, volume, sizeof(volume)) || volume[0] != 1 || std::memcmp(volume + 1, "CD001", 5) != 0)
        {
            problem = "That file is not a disc image (.iso).";
            return false;
        }

        struct Folder
        {
            std::string name;
            uint32_t sector, bytes;
            int depth;
        };
        std::vector<Folder> folders{{"", le32(volume + 156 + 2), le32(volume + 156 + 10), 0}};
        std::vector<uint8_t> data;
        for (size_t n = 0; n < folders.size(); ++n)
        {
            const Folder folder = folders[n];
            if (folder.bytes > (4u << 20) || folder.depth > 12 || folders.size() > 4096u)
                continue;
            data.resize(folder.bytes);
            if (!readAt(folder.sector * kSector, data.data(), data.size()))
            {
                problem = kCut;
                return false;
            }
            for (size_t i = 0; i + 34 <= data.size();)
            {
                const uint8_t *r = data.data() + i;
                if (r[0] == 0) // (a record never goes over a sector's end)
                {
                    i = (i / kSector + 1) * kSector;
                    continue;
                }
                if (i + r[0] > data.size() || 33u + r[32] > r[0])
                    break;
                i += r[0];
                std::string name(reinterpret_cast<const char *>(r + 33), r[32]);
                if (r[32] == 1 && (name[0] == '\0' || name[0] == '\1')) // (this folder and the one above)
                    continue;
                name = name.substr(0, name.find(';'));
                while (!name.empty() && name.back() == '.')
                    name.pop_back();
                if (!plain(name) || m_files.size() > 20000u)
                    continue;
                if (r[25] & 2u)
                {
                    if (folder.depth == 0 && upper(name) == "VIDEO_TS")
                        m_video = true;
                    folders.push_back({folder.name + name + "/", le32(r + 2), le32(r + 10), folder.depth + 1});
                }
                else
                    m_files.push_back({folder.name + name, le32(r + 2) * kSector, le32(r + 10)});
            }
        }
        if (m_files.empty())
        {
            problem = "That file is not a disc image (.iso).";
            return false;
        }
        return true;
    }

    const Disc::File *Disc::find(const std::string &name) const
    {
        const std::string wanted = upper(name);
        for (const File &f : m_files)
            if (upper(f.name) == wanted)
                return &f;
        return nullptr;
    }

    bool Disc::read(const File &file, uint64_t from, void *into, size_t bytes)
    {
        if (from + bytes > file.size)
            return false;
        if (m_folder.empty())
            return readAt(file.at + from, into, bytes);
        FILE *in = openFile(m_folder / fs::path(file.name), "rb");
        const bool good = in && seekTo(in, from) && std::fread(into, 1, bytes, in) == bytes;
        if (in)
            std::fclose(in);
        return good;
    }

    bool Disc::check(const Release &release, Progress &progress, std::string &problem)
    {
        const File *elf = find(release.elf);
        if (!elf)
        {
            // (the discs of the game this program is not made for)
            const bool other = find("SLUS_206.68") || find("SLES_523.88");
            problem = other     ? "That disc is the game's, but of another region. This version is made for the European disc ({0})."
                      : m_video ? "That disc is a film for a DVD player, not the game."
                                : "That disc is not Transformers for the PlayStation 2 ({0}).";
            return false;
        }
        for (const File &f : m_files)
            if (m_folder.empty() && f.at + f.size > m_size)
            {
                problem = kCut;
                return false;
            }
        std::vector<uint8_t> block(1u << 20);
        uint32_t crc = 0;
        for (uint64_t at = 0; at < elf->size && !progress.stop;)
        {
            const size_t n = static_cast<size_t>(std::min<uint64_t>(block.size(), elf->size - at));
            if (!read(*elf, at, block.data(), n))
            {
                problem = kUnreadable;
                return false;
            }
            crc = crc32(crc, block.data(), n);
            at += n;
        }
        if (progress.stop)
        {
            problem = kStopped;
            return false;
        }
        if (release.crc != 0 && crc != release.crc)
        {
            problem = "The game's program on that disc is not the original one: the copy is damaged or was changed. Copy your disc again.";
            return false;
        }
        return true;
    }

    bool Disc::copy(const File &file, const fs::path &to, Progress &progress, std::string &problem, uint32_t *crc)
    {
        std::error_code e;
        fs::create_directories(to.parent_path(), e);
        fs::path part = to;
        part += ".part";
        FILE *from = m_folder.empty() ? m_image : openFile(m_folder / fs::path(file.name), "rb");
        FILE *out = openFile(part, "wb");
        const char *failure = !from || (m_folder.empty() && !seekTo(from, m_base + file.at)) ? kUnreadable : !out ? "The game's folder cannot be written to." : nullptr;
        if (from && !m_folder.empty())
            std::setvbuf(from, nullptr, _IONBF, 0);
        if (out)
            std::setvbuf(out, nullptr, _IONBF, 0);
        static thread_local std::vector<uint8_t> block;
        block.resize(kBlock);
        uint32_t sum = 0;
        for (uint64_t left = file.size; left > 0 && !failure;)
        {
            const size_t n = static_cast<size_t>(std::min<uint64_t>(block.size(), left));
            if (progress.stop)
                failure = kStopped;
            else if (std::fread(block.data(), 1, n, from) != n)
                failure = m_folder.empty() ? kCut : kUnreadable;
            else if (std::fwrite(block.data(), 1, n, out) != n)
                failure = "The game's folder cannot be written to: is there room left?";
            if (failure)
                break;
            if (crc)
                sum = crc32(sum, block.data(), n);
            left -= n;
            progress.done += n;
        }
        if (from && !m_folder.empty())
            std::fclose(from);
        if (out && std::fclose(out) != 0 && !failure)
            failure = "The game's folder cannot be written to: is there room left?";
        if (!failure)
        {
            fs::rename(part, to, e); // (over an older one)
            if (e)
                failure = "The game's folder cannot be written to.";
        }
        if (failure)
        {
            fs::remove(part, e);
            problem = failure;
            return false;
        }
        if (crc)
            *crc = sum;
        return true;
    }

    bool Disc::copyAll(const Release &release, const fs::path &folder, Progress &progress, std::string &problem)
    {
        std::error_code e;
        if (!m_folder.empty() && fs::equivalent(m_folder, folder, e))
            return true; // (the game folder itself)
        const std::string elf = upper(release.elf);
        std::vector<const File *> files;
        uint64_t total = 0, missing = 0;
        for (const File &f : m_files)
        {
            const std::string name = upper(f.name);
            if (!m_folder.empty() && (name.rfind("MC0/", 0) == 0 || name.rfind("MC1/", 0) == 0 || (name.size() > 5 && name.substr(name.size() - 5) == ".PART")))
                continue; // (a game folder of this program: the saves are not the disc's)
            files.push_back(&f);
            total += f.size;
        }
        // (as they lie on the disc, so that a drive reads on, and the program last)
        std::stable_sort(files.begin(), files.end(), [&](const File *a, const File *b)
                         {
                             const bool ea = upper(a->name) == elf, eb = upper(b->name) == elf;
                             return ea != eb ? eb : a->at < b->at; });
        // (a copy that was stopped: which disc it was of, so that two are never mixed)
        const fs::path mark = folder / "setup.part";
        const std::string source = m_source + " " + std::to_string(total) + " " + std::to_string(files.size());
        std::string before;
        if (FILE *f = openFile(mark, "rb"))
        {
            char line[1024];
            before.assign(line, std::fread(line, 1, sizeof(line), f));
            std::fclose(f);
        }
        const bool anew = !before.empty() && before != source.substr(0, 1024);
        if (anew)
            std::fprintf(stderr, "[setup] the files there are of another copy (%s): all of them again\n", before.c_str());
        const auto there = [&](const File &f)
        {
            if (anew)
                return false;
            std::error_code x;
            const auto size = fs::file_size(folder / fs::path(f.name), x);
            return !x && size == f.size && upper(f.name) != elf;
        };
        for (const File *f : files)
            if (!there(*f))
                missing += f->size;
        fs::create_directories(folder, e);
        uint64_t old = 0; // (what the other disc's leave free)
        for (const File *f : files)
            if (std::error_code x; anew && fs::exists(folder / fs::path(f->name), x))
                old += fs::file_size(folder / fs::path(f->name), x);
        if (const uint64_t room = freeAt(folder) + old; room > old && room < missing + (64ull << 20))
        {
            problem = "There is not enough room: {1} GB more are needed.";
            progress.total = missing + (64ull << 20) - room; // (how much, for the text)
            return false;
        }
        if (anew) // (none of them may pass for this disc's if this copy is stopped too)
            for (const File *f : files)
                fs::remove(folder / fs::path(f->name), e);
        if (FILE *f = openFile(mark, "wb"))
        {
            std::fwrite(source.data(), 1, std::min<size_t>(source.size(), 1024), f);
            std::fclose(f);
        }
        progress.done = 0;
        progress.total = total;
        for (const File *f : files)
        {
            progress.file(f->name);
            if (there(*f))
            {
                progress.done += f->size;
                continue;
            }
            uint32_t crc = 0;
            const bool program = upper(f->name) == elf;
            if (!copy(*f, folder / fs::path(f->name), progress, problem, program ? &crc : nullptr))
                return false;
            if (program && release.crc != 0 && crc != release.crc) // (read otherwise than at the check: a drive or a disc that fails)
            {
                fs::remove(folder / fs::path(f->name), e);
                problem = kUnreadable;
                return false;
            }
        }
        fs::remove(mark, e);
        return true;
    }
}

#endif
