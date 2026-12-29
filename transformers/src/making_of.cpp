// The "making of" film on the main menu (making_of.h has the long form).

#include "making_of.h"
#include "film_player.h"

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ps2_memory.h"
#include "ps2x/iop/iop_subsystem.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace making_of
{
    namespace
    {
        namespace fs = std::filesystem;

        // Both names are eight letters: one takes the other's place in the string with nothing moved.
        constexpr char kFilm[] = "MAKINGOF";
        constexpr char kDemo[] = "ATTRACT"; // after N or P: the 60 Hz and the 50 Hz copies
        constexpr size_t kName = 8u;

        enum State { kIdle, kAsked, kPlaying, kReturning };
        State g_state = kIdle; // (the game thread's)
        char g_letter = 'N';   // the demonstration film's first letter when its name was replaced

        bool logs()
        {
            static const bool on = std::getenv("TF_MAKING_OF_LOG") != nullptr;
            return on;
        }

        std::string upper(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return s;
        }

        // (the names' case is the disc's or a copying program's: the folder is read rather than one spelling asked for)
        fs::path look()
        {
            const fs::path root = PS2Runtime::getIoPaths().cdRoot;
            std::error_code e;
            for (fs::directory_iterator i(root, e), end; !e && i != end; i.increment(e))
            {
                if (upper(i->path().filename().string()) != "FMV")
                    continue;
                std::error_code f;
                for (fs::directory_iterator j(i->path(), f), last; !f && j != last; j.increment(f))
                    if (upper(j->path().filename().string()) == "MAKINGOF.PSS")
                    {
                        std::error_code g;
                        return j->file_size(g) > 0u && !g ? j->path() : fs::path{};
                    }
            }
            return {};
        }

        // Where the film's name starts in "FMV/NATTRACT.PSS" (npos: another film).
        size_t nameAt(const std::string &movie, const char *name, size_t skip)
        {
            const size_t at = upper(movie).find(name);
            if (at == std::string::npos || at < skip)
                return std::string::npos;
            return at - skip;
        }
    }

    fs::path file() { return look(); }

    bool available()
    {
        static bool there = false;
        static std::chrono::steady_clock::time_point next{};
        const auto now = std::chrono::steady_clock::now();
        if (now >= next)
        {
            next = now + std::chrono::seconds(2);
            const bool was = there;
            const bool file = !look().empty();
            there = file && (film_player::available() || ps2x::iop::extraFilmListed()); // (the game's player finds it by the disc's list)
            if (there != was)
                std::fprintf(stderr, "[making of] the film %s: the main menu's row is %s\n",
                             there ? "is there" : file ? "was added after this save state was made (it will be there at the next start)" : "is gone", there ? "on" : "off");
        }
        return there;
    }

    void ask()
    {
        g_state = kAsked;
        if (logs())
            std::fprintf(stderr, "[making of] asked for\n");
    }

    bool asked() { return g_state == kAsked; }

    void opening(uint8_t *rdram, uint32_t path, std::string &movie)
    {
        const size_t demo = nameAt(movie, kDemo, 1u), film = nameAt(movie, kFilm, 0u);
        const bool wanted = g_state == kAsked && available();
        const size_t at = demo != std::string::npos ? demo : film;
        if (at == std::string::npos)
        {
            if (g_state != kIdle)
                g_state = kIdle; // (another film: whatever was asked for is no longer on its way)
            return;
        }
        uint8_t *p = getMemPtr(rdram, path + static_cast<uint32_t>(at));
        if (!p)
            return;
        if (wanted && demo != std::string::npos)
        {
            g_letter = movie[at];
            std::memcpy(p, kFilm, kName);
            movie.replace(at, kName, kFilm);
        }
        else if (!wanted && film != std::string::npos)
        {
            const std::string back = std::string(1, g_letter) + kDemo;
            std::memcpy(p, back.data(), kName);
            movie.replace(at, kName, back);
        }
        g_state = wanted ? kPlaying : kIdle;
        if (logs() || wanted)
            std::fprintf(stderr, "[making of] the film opened: %s\n", movie.c_str());
    }

    void ended()
    {
        if (g_state != kPlaying)
            return;
        g_state = kReturning;
        if (logs())
            std::fprintf(stderr, "[making of] ended: back to the main menu\n");
    }

    bool playing() { return g_state == kPlaying; }
    bool returning() { return g_state == kReturning; }

    void menuShown()
    {
        if (g_state == kReturning)
            g_state = kIdle;
    }
}
