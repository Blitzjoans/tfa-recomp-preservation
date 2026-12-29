// What a first start needs, found by itself beside the program: setup_screen.h has the long form.
#if !defined(__vita__)

#include "setup_screen.h"
#include "setup_place.h"
#include "setup_zip.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace setup_work
{
    namespace
    {
        constexpr uint64_t kSmallest = 300ull << 20; // (no image of the game's disc is smaller)

        // How much a place says about its files: a folder made for this has nothing else; beside the program a name must say
        // what the file is; among all of a phone's downloads it must name the game too.
        enum class Trust
        {
            Own,
            Beside,
            Anywhere
        };

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        bool says(const std::string &name, std::initializer_list<const char *> words)
        {
            return std::any_of(words.begin(), words.end(), [&](const char *w) { return name.find(w) != std::string::npos; });
        }

        bool ends(const std::string &name, std::initializer_list<const char *> with)
        {
            return std::any_of(with.begin(), with.end(), [&](const char *w)
                               { const size_t n = std::strlen(w); return name.size() > n && name.compare(name.size() - n, n, w) == 0; });
        }

        bool ofTheGame(const std::string &name) { return says(name, {"transformers", "armada"}); }

        bool isFilm(const std::string &name, Trust trust)
        {
            if (!ends(name, {".pss", ".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".webm"}))
                return false;
            const bool said = says(name, {"making", "makingof", "hizo", "director", "behind the", "entstehung", "coulisses", "dietro le"});
            return trust == Trust::Own || (said && (trust == Trust::Beside || ofTheGame(name) || name == "makingof.pss"));
        }

        bool isManual(const std::string &name, Trust trust)
        {
            if (!ends(name, {".pdf"}))
                return false;
            const bool said = says(name, {"manual", "manuel", "instruc", "anleitung", "handbuch", "notice", "istruzioni"});
            return trust == Trust::Own || (trust == Trust::Beside && (said || ofTheGame(name))) || ofTheGame(name);
        }

        bool isPicture(const std::string &name) { return ends(name, {".jpg", ".jpeg", ".png"}); }

        // The folders made for it: the package's own is "Para instalar".
        bool forInstalling(const std::string &name)
        {
            return says(name, {"para instalar", "to install"}) || name == "instalar" || name == "install" || name == "installer" || name == "iso" || name == "disc" || name == "disco";
        }

        bool tongue(const std::string &name) { return name == "en" || name == "fr" || name == "es" || name == "de" || name == "it"; }

        // Not to be opened: hidden, the system's, or only in the cloud (looking inside would download it).
        bool away(const fs::path &p)
        {
#if defined(_WIN32)
            const DWORD a = GetFileAttributesW(p.c_str());
            return a == INVALID_FILE_ATTRIBUTES || (a & (0x2ul | 0x4ul | 0x1000ul | 0x40000ul | 0x400000ul)) != 0ul;
#else
            const std::string n = p.filename().string();
            return !n.empty() && n[0] == '.';
#endif
        }

        void film(Pack &pack, Chosen from, const std::string &name)
        {
            if (!pack.film || (!ends(lower(pack.filmName), {".pss"}) && ends(lower(name), {".pss"}))) // (one that needs no work goes first)
            {
                pack.film = std::move(from);
                pack.filmName = name;
            }
        }

        void manual(Pack &pack, Chosen from, const std::string &name, bool pages)
        {
            if (!pack.manual || (!pack.manualPages && pages)) // (the pages themselves before a PDF, which not every system opens)
            {
                pack.manual = std::move(from);
                pack.manualName = name;
                pack.manualPages = pages;
            }
        }

        bool ourDisc(FILE *file, uint64_t at, uint64_t size, const setup_disc::Release &release)
        {
            setup_disc::Disc disc;
            std::string problem;
            return disc.openPart(file, at, size, problem) && disc.find(release.elf) != nullptr;
        }

        bool pagesIn(const fs::path &folder)
        {
            std::error_code e;
            for (fs::directory_iterator i(folder, e), last; !e && i != last; i.increment(e))
                if (isPicture(lower(setup_disc::text(i->path().filename()))))
                    return true;
            return false;
        }

        struct Looker
        {
            const setup_screen::Game &game;
            const std::atomic<bool> &stop;
            Pack pack;
            int folders = 0;

            void look(const fs::path &folder, Trust trust, int deep)
            {
                std::error_code e;
                std::vector<fs::path> files, within;
                for (fs::directory_iterator i(folder, fs::directory_options::skip_permission_denied, e), last; !e && i != last && files.size() + within.size() < 4000u; i.increment(e))
                {
                    std::error_code f;
                    (i->is_directory(f) ? within : files).push_back(i->path());
                }
                if (++folders > 600)
                    return;
                std::sort(files.begin(), files.end());
                std::sort(within.begin(), within.end());
                for (const fs::path &p : files)
                {
                    if (stop)
                        return;
                    const std::string name = setup_disc::text(p.filename()), low = lower(name);
                    const bool image = ends(low, {".iso"}), zip = ends(low, {".zip"});
                    if (!(image || zip || isFilm(low, trust) || isManual(low, trust)) || away(p))
                        continue;
                    if (isFilm(low, trust))
                        film(pack, {p, {}, {}}, name);
                    else if (isManual(low, trust))
                        manual(pack, {p, {}, {}}, name, false);
                    else if (std::error_code f; !pack.disc && fs::file_size(p, f) >= kSmallest && !f)
                    {
                        if (zip)
                            inZip({p, {}, {}}, game, pack, name);
                        else if (ourDisc(setup_disc::openFile(p, "rb"), 0, 0, game.release))
                        {
                            pack.disc = Chosen{p, {}, {}};
                            pack.discName = name;
                        }
                    }
                }
                for (const fs::path &p : within)
                {
                    if (stop)
                        return;
                    const std::string name = setup_disc::text(p.filename()), low = lower(name);
                    if (forInstalling(low))
                        look(p, Trust::Own, 1);
                    else if (trust != Trust::Anywhere && low == "manual")
                    {
                        bool some = pagesIn(p);
                        for (const char *l : {"en", "fr", "es", "de", "it"})
                            some = some || pagesIn(p / l) || pagesIn(p / upperOf(l));
                        if (some)
                            manual(pack, {p, {}, {}}, name, true);
                        else
                            look(p, trust, 0);
                    }
                    else if (deep > 0 && !away(p))
                        look(p, trust, deep - 1);
                }
            }

            static std::string upperOf(std::string s)
            {
                for (char &c : s)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                return s;
            }
        };
    }

    std::string Pack::names() const
    {
        std::string s;
        for (const std::string *n : {disc ? &discName : nullptr, manual ? &manualName : nullptr, film ? &filmName : nullptr})
            if (n)
                s += (s.empty() ? "" : ", ") + *n;
        return s;
    }

    bool inZip(const Chosen &zip, const setup_screen::Game &game, Pack &pack, const std::string &zipName)
    {
        setup_zip::Zip z;
        std::string problem;
        if (!z.open(openChosen(zip), problem))
            return false;
        const setup_zip::Item *image = nullptr;
        bool whole = false; // (the game's own folder is in it)
        for (const setup_zip::Item &i : z.items())
        {
            const std::string low = lower(i.name);
            if (ends(low, {".iso"}) && i.size >= kSmallest && !i.locked && (!image || (image->method != 0 && i.method == 0)))
                if (i.method != 0 || ourDisc(openChosen(zip), z.dataAt(i), i.size, game.release))
                    image = &i;
            const std::string elf = lower(game.release.elf);
            whole = whole || low == elf || ends(low, {("/" + elf).c_str()});
        }
#if !defined(__ANDROID__)
        whole = false; // (GameZip.java's work)
#endif
        if (!image && !whole)
            return false;
        pack.disc = zip;
        pack.disc->piece = image ? image->name : std::string();
        pack.discName = zipName;
        if (!image)
            return true;
        for (const setup_zip::Item &i : z.items())
        {
            const std::string low = lower(i.name);
            if (i.locked || low.empty() || low.back() == '/')
                continue;
            std::vector<std::string> parts;
            std::stringstream in(low);
            for (std::string s; std::getline(in, s, '/');)
                parts.push_back(s);
            const std::string base = i.name.substr(i.name.find_last_of('/') == std::string::npos ? 0u : i.name.find_last_of('/') + 1u);
            const bool own = parts.size() > 1u && std::any_of(parts.begin(), parts.end() - 1, forInstalling);
            Chosen piece = zip;
            piece.piece = i.name;
            if (isFilm(parts.back(), own ? Trust::Own : Trust::Anywhere))
                film(pack, piece, base);
            else if (isManual(parts.back(), own ? Trust::Own : Trust::Anywhere))
                manual(pack, piece, base, false);
            else if (own && isPicture(parts.back()))
                for (size_t k = 0; k + 1u < parts.size(); ++k)
                    if (parts[k] == "manual" && (k + 2u == parts.size() || (k + 3u == parts.size() && tongue(parts[k + 1u]))))
                    {
                        size_t to = 0;
                        for (size_t n = 0; n <= k; ++n)
                            to = i.name.find('/', to) + 1u;
                        piece.piece = i.name.substr(0, to); // (its folder, with the / at its end)
                        manual(pack, piece, "Manual", true);
                        break;
                    }
        }
        return true;
    }

    Pack beside(const setup_screen::Game &game, const std::atomic<bool> &stop, const Pack *already)
    {
        Looker l{game, stop, already ? *already : Pack{}, 0};
        if (already)
        {
            if (already->disc)
                l.look(already->disc->path.parent_path(), Trust::Anywhere, 0);
            return l.pack;
        }
        const char *asked = std::getenv("TF_SETUP_BESIDE");
        std::error_code e;
        if (asked && *asked)
        {
            std::stringstream in(asked);
            for (std::string s; std::getline(in, s, ';');)
                if (s.size() > 1u)
                {
                    const bool any = s[0] == '?';
                    const std::string p = s.substr(any ? 1u : 0u);
                    l.look(fs::path(std::u8string(p.begin(), p.end())), any ? Trust::Anywhere : Trust::Beside, any ? 3 : 0);
                }
            return l.pack;
        }
        const fs::path here = fs::current_path(e);
#if defined(__ANDROID__)
        l.look(here, Trust::Own, 0); // (the app's own folder: by a cable, without asking for anything)
        if (androidCanSearch())
        {
            l.look("/sdcard/Download", Trust::Anywhere, 3);
            l.look("/sdcard/Documents", Trust::Anywhere, 1);
            l.look("/sdcard", Trust::Anywhere, 0);
            for (fs::directory_iterator i("/storage", e), last; !e && i != last; i.increment(e)) // (a memory card)
                if (const std::string n = i->path().filename().string(); n != "emulated" && n != "self")
                    l.look(i->path(), Trust::Anywhere, 2);
        }
#else
        if (setup_place::installing()) // (what the player downloaded, with the disc's image beside it; this program is in a temporary folder)
        {
            l.look(setup_place::installerFolder(), Trust::Beside, 0);
            return l.pack;
        }
        l.look(here, Trust::Beside, 0);
        if (here.has_parent_path() && here.parent_path() != here)
            l.look(here.parent_path(), Trust::Beside, 0); // (where Transformers Armada.exe is)
#endif
        return l.pack;
    }
}

#endif
