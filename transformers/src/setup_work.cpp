// What the setup screen's rows do with the file chosen: setup_screen.h has the long form.
#if !defined(__vita__)

#include "setup_screen.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;
using setup_disc::Disc;
using setup_disc::Progress;

namespace setup_work
{
    namespace
    {
        constexpr const char *kCannotWrite = "The game's folder cannot be written to.";
        constexpr const char *kUnreadable = "The file cannot be read.";
        constexpr const char *kStopped = "Stopped.";
        constexpr const char *kOtherSize = "That film has pictures of another size ({0}): the game would play it with its sound and no picture.";

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        std::string number(double value, int decimals)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.*f", decimals, value);
            return text;
        }

        // The start of the file, to tell what it is: a name says little (a phone gives none).
        std::vector<uint8_t> beginning(const Chosen &from, size_t bytes)
        {
            std::vector<uint8_t> data(bytes);
            FILE *f = nullptr;
#if defined(__ANDROID__)
            if (!from.address.empty())
            {
                const int descriptor = androidOpenFile(from.address);
                f = descriptor >= 0 ? fdopen(descriptor, "rb") : nullptr;
            }
            else
#endif
                f = setup_disc::openFile(from.path, "rb");
            data.resize(f ? std::fread(data.data(), 1, bytes, f) : 0u);
            if (f)
                std::fclose(f);
            return data;
        }

        bool has(const std::vector<uint8_t> &data, size_t at, const char *what)
        {
            const size_t n = std::strlen(what);
            return data.size() >= at + n && std::memcmp(data.data() + at, what, n) == 0;
        }

        bool open(Disc &disc, const Chosen &from, std::string &problem)
        {
#if defined(__ANDROID__)
            if (!from.address.empty())
            {
                disc.named(from.address);
                return disc.openDescriptor(androidOpenFile(from.address), problem);
            }
#endif
            return disc.open(from.path, problem);
        }

        // Whether the game's player shows a film of its own format: only pictures of its films' size (by the first sequence header).
        bool playable(const std::vector<uint8_t> &film, Parts &parts)
        {
            static constexpr uint8_t kSequence[] = {0, 0, 1, 0xB3};
            const auto at = std::search(film.begin(), film.end(), kSequence, kSequence + 4);
            if (film.end() - at < 7)
                return true; // (none in what was read: left to the player)
            const int width = at[4] << 4 | at[5] >> 4, height = (at[5] & 15) << 8 | at[6];
            parts = {std::to_string(width) + "x" + std::to_string(height)};
            return width == 640 && height == 384;
        }

        fs::path filmFile(const setup_screen::Game &game) { return game.folder / "FMV" / "MAKINGOF.PSS"; }

        // Names in the order a person reads them: 2 before 10.
        std::string orderOf(const fs::path &p)
        {
            std::string out, digits;
            for (const char c : lower(setup_disc::text(p.filename())) + '\0')
            {
                if (c >= '0' && c <= '9')
                {
                    digits += c;
                    continue;
                }
                if (!digits.empty())
                    out += std::string(digits.size() < 12 ? 12 - digits.size() : 0, '0') + digits;
                digits.clear();
                out += c;
            }
            return out;
        }

        bool picture(const fs::path &p)
        {
            const std::string e = lower(setup_disc::text(p.extension()));
            return e == ".jpg" || e == ".jpeg" || e == ".png";
        }

        // `from` in the place of `to`, with what was there gone.
        bool inPlace(const fs::path &from, const fs::path &to)
        {
            std::error_code e;
            fs::create_directories(to.parent_path(), e);
            fs::remove_all(to, e);
            fs::rename(from, to, e);
            if (!e)
                return true;
            fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, e); // (another drive)
            const bool copied = !e;
            fs::remove_all(from, e);
            return copied;
        }

#if defined(_WIN32)
        std::wstring quoted(const std::wstring &s) { return L"\"" + s + L"\""; }

        // A program of ours run without a window until it ends; what it writes given a line at a time. -1: not started.
        int runTool(std::wstring line, Progress &progress, const std::function<void(const std::string &)> &said, const std::function<void()> &waiting)
        {
            SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
            HANDLE out = nullptr, outEnd = nullptr;
            if (!CreatePipe(&out, &outEnd, &inherit, 0))
                return -1;
            SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdOutput = startup.hStdError = outEnd;
            PROCESS_INFORMATION process{};
            const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
            CloseHandle(outEnd);
            if (!started)
            {
                CloseHandle(out);
                return -1;
            }
            std::string pending;
            for (bool ended = false; !ended;)
            {
                ended = WaitForSingleObject(process.hProcess, 100) == WAIT_OBJECT_0;
                for (DWORD there = 0; PeekNamedPipe(out, nullptr, 0, nullptr, &there, nullptr) && there > 0;)
                {
                    char block[4096];
                    DWORD got = 0;
                    if (!ReadFile(out, block, std::min<DWORD>(there, sizeof(block)), &got, nullptr) || got == 0)
                        break;
                    pending.append(block, got);
                }
                for (size_t end; (end = pending.find_first_of("\r\n")) != std::string::npos; pending.erase(0, end + 1))
                    if (end > 0 && said)
                        said(pending.substr(0, end));
                if (waiting)
                    waiting();
                if (progress.stop && !ended)
                {
                    TerminateProcess(process.hProcess, 99);
                    WaitForSingleObject(process.hProcess, 5000);
                    ended = true;
                }
            }
            if (!pending.empty() && said)
                said(pending);
            DWORD code = 1;
            GetExitCodeProcess(process.hProcess, &code);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            CloseHandle(out);
            return static_cast<int>(code);
        }

        fs::path besideProgram(const wchar_t *name)
        {
            std::vector<wchar_t> path(32768);
            const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            return fs::path(std::wstring(path.data(), n)).parent_path() / name;
        }
#endif

        std::string convertFilm(const Chosen &from, const fs::path &part, Progress &progress, Parts &parts)
        {
#if defined(__ANDROID__)
            (void)parts;
            return androidFilm(from.address, setup_disc::text(part), progress);
#elif defined(_WIN32)
            std::error_code e;
            fs::path tool = besideProgram(L"film_to_pss.exe");
            if (!fs::exists(tool, e))
                tool = fs::absolute(ofProgram(fs::path("out") / "film_to_pss" / "film_to_pss.exe"), e);
            if (!fs::exists(tool, e))
                return "film_to_pss.exe is missing beside the game's program: it is what converts the film.";
            std::string last;
            const int code = runTool(quoted(tool.wstring()) + L" " + quoted(from.path.wstring()) + L" " + quoted(part.wstring()) + L" --progress", progress,
                [&](const std::string &line)
                {
                    unsigned long long done = 0, total = 0;
                    if (std::sscanf(line.c_str(), "@ %llu %llu", &done, &total) == 2)
                    {
                        progress.done = done;
                        progress.total = total;
                    }
                    else
                        last = line;
                }, nullptr);
            if (progress.stop)
                return kStopped;
            if (code == 0 && fs::exists(part, e))
                return {};
            parts = {last.empty() ? "film_to_pss " + std::to_string(code) : last};
            return underWine() ? "The film could not be converted here: SteamOS lacks what reads it. Convert it on a Windows PC (tools\\film_to_pss) and choose the .PSS. ({0})"
                               : "The film could not be converted. ({0})";
#else
            (void)from, (void)part, (void)progress, (void)parts;
            return "Only a film in the game's format (.PSS) can be added here.";
#endif
        }
    }

    fs::path ofProgram(const fs::path &name)
    {
        std::error_code e;
        if (fs::exists(name, e))
            return name;
#if defined(_WIN32)
        fs::path folder = besideProgram(L"").parent_path();
        for (int i = 0; i < 6 && !folder.empty(); ++i, folder = folder.parent_path())
            if (fs::exists(folder / name, e))
                return folder / name;
#endif
        return name;
    }

    bool underWine()
    {
#if defined(_WIN32)
        static const bool is = [] {
            const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
            return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
        }();
        return is;
#else
        return false;
#endif
    }

    bool gameThere(const setup_screen::Game &game)
    {
        std::error_code e;
        return fs::is_regular_file(game.folder / game.release.elf, e);
    }

    bool filmThere(const setup_screen::Game &game)
    {
        std::error_code e;
        return fs::is_regular_file(filmFile(game), e);
    }

    bool manualThere(const setup_screen::Game &game)
    {
        std::error_code e;
        for (fs::recursive_directory_iterator i(game.folder / "MANUAL", e), last; !e && i != last; i.increment(e))
            if (picture(i->path()))
                return true;
        return false;
    }

    std::string installGame(const setup_screen::Game &game, const Chosen &from, Progress &progress, Parts &parts)
    {
        std::string problem;
#if defined(__ANDROID__)
        if (has(beginning(from, 4), 0, "PK\x03\x04")) // (the Steam Deck's package: the disc's files are in it already)
            return androidZip(from.address, setup_disc::text(game.folder), progress);
#endif
        Disc disc;
        if (open(disc, from, problem) && disc.check(game.release, progress, problem) && disc.copyAll(game.release, game.folder, progress, problem))
            return {};
        parts = {game.release.serial, number(static_cast<double>(progress.total) / 1e9 + 0.05, 1)};
        return problem.empty() ? kUnreadable : problem;
    }

    std::string addFilm(const setup_screen::Game &game, const Chosen &from, Progress &progress, Parts &parts)
    {
        const fs::path to = filmFile(game);
        fs::path part = to;
        part += ".new";
        std::error_code e;
        fs::create_directories(to.parent_path(), e);
        const std::vector<uint8_t> start = beginning(from, 2u << 20);
        if (start.empty())
            return kUnreadable;
        std::string problem;
        if (has(start, 16 * 2048 + 1, "CD001"))
        {
            // Another disc (the Director's Cut): the film of the game's format that this game does not have.
            Disc disc;
            if (!open(disc, from, problem))
                return problem;
            std::vector<std::string> ours;
            for (fs::recursive_directory_iterator i(game.folder / "FMV", e), last; !e && i != last; i.increment(e))
                ours.push_back(lower(setup_disc::text(i->path().filename())));
            const Disc::File *best = nullptr;
            const auto name = [](const Disc::File &f) { return lower(f.name.substr(f.name.find_last_of('/') + 1)); };
            const auto told = [&](const Disc::File &f) { return name(f).find("mak") != std::string::npos; };
            for (const Disc::File &f : disc.files())
            {
                const std::string n = name(f);
                if (n.size() < 5 || n.substr(n.size() - 4) != ".pss" || std::find(ours.begin(), ours.end(), n) != ours.end())
                    continue;
                if (!best || told(f) > told(*best) || (told(f) == told(*best) && f.size > best->size))
                    best = &f;
            }
            if (!best)
                return disc.video() ? "That disc is a DVD film. Convert it to an MP4 first (HandBrake does it) and choose that."
                                    : "There is no making of on that disc.";
            std::vector<uint8_t> head(static_cast<size_t>(std::min<uint64_t>(best->size, 2u << 20)));
            if (!disc.read(*best, 0, head.data(), head.size()))
                return kUnreadable;
            if (!playable(head, parts))
                return kOtherSize;
            progress.total = best->size;
            progress.file(best->name);
            return disc.copy(*best, part, progress, problem) ? (inPlace(part, to) ? "" : kCannotWrite) : problem;
        }
        // (the game's own films: a program stream with Sony's sound in it - a DVD's .vob begins the same)
        static constexpr char kSound[] = "SShd";
        const bool stream = start.size() > 4 && start[0] == 0 && start[1] == 0 && start[2] == 1 && start[3] == 0xBA;
        if (stream && std::search(start.begin(), start.end(), kSound, kSound + 4) != start.end())
        {
            if (!playable(start, parts))
                return kOtherSize;
            FILE *in = nullptr;
#if defined(__ANDROID__)
            const int descriptor = androidOpenFile(from.address);
            in = descriptor >= 0 ? fdopen(descriptor, "rb") : nullptr;
#else
            if (fs::equivalent(from.path, to, e))
                return {};
            progress.total = fs::file_size(from.path, e);
            in = setup_disc::openFile(from.path, "rb");
#endif
            FILE *out = in ? setup_disc::openFile(part, "wb") : nullptr;
            std::vector<uint8_t> block(1u << 20);
            problem = !in ? kUnreadable : !out ? kCannotWrite : "";
            while (problem.empty())
            {
                const size_t n = std::fread(block.data(), 1, block.size(), in);
                if (n == 0)
                    break;
                if (progress.stop)
                    problem = kStopped;
                else if (std::fwrite(block.data(), 1, n, out) != n)
                    problem = "The game's folder cannot be written to: is there room left?";
                progress.done += n;
            }
            if (in)
                std::fclose(in);
            if (out && std::fclose(out) != 0 && problem.empty())
                problem = kCannotWrite;
        }
        else
            problem = convertFilm(from, part, progress, parts);
        if (problem.empty() && !inPlace(part, to))
            problem = kCannotWrite;
        if (!problem.empty())
            fs::remove(part, e);
        return problem;
    }

    std::string addManual(const setup_screen::Game &game, const Chosen &from, const std::string &language, Progress &progress, Parts &parts)
    {
        std::error_code e;
        const fs::path to = game.folder / "MANUAL" / language;
        const fs::path work = fs::current_path(e) / "runs" / "temp" / "manual"; // (whole, or not there)
        const fs::path pages = work / "MANUAL" / language;
        fs::remove_all(work, e);
        std::string problem;
        if (has(beginning(from, 1024), 0, "%PDF"))
        {
#if defined(__ANDROID__)
            fs::create_directories(pages, e);
            problem = androidManual(from.address, setup_disc::text(pages), progress);
#elif defined(_WIN32)
            const fs::path tool = fs::absolute(ofProgram(fs::path("tools") / "manual_pages" / "manual_pages.ps1"), e);
            if (underWine())
                problem = "SteamOS cannot open a PDF for this. Choose the manual's first page as a picture (.jpg or .png), with the others beside it.";
            else if (!fs::exists(tool, e))
                problem = "tools\\manual_pages\\manual_pages.ps1 is missing: it is what opens the PDF.";
            else
            {
                fs::create_directories(work, e);
                std::string last;
                const int code = runTool(L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + quoted(tool.wstring()) + L" " +
                                             quoted(from.path.wstring()) + L" -Language " + std::wstring(language.begin(), language.end()) + L" -Game " + quoted(work.wstring()),
                    progress, [&](const std::string &line)
                    {
                        if (line.rfind("pages ", 0) == 0)
                            progress.total = static_cast<uint64_t>(std::max(0, std::atoi(line.c_str() + 6)));
                        else if (last.empty())
                            last = line;
                    },
                    [&]
                    {
                        std::error_code f;
                        uint64_t n = 0;
                        for (fs::directory_iterator i(pages, f), end; !f && i != end; i.increment(f))
                            ++n;
                        progress.done = n;
                    });
                if (code != 0)
                {
                    parts = {last};
                    problem = progress.stop ? kStopped : "The PDF could not be opened. ({0})";
                }
            }
#else
            problem = "A PDF cannot be opened here. Choose the manual's first page as a picture (.jpg or .png), with the others beside it.";
#endif
        }
        else if (picture(from.path))
        {
            std::vector<fs::path> all;
            for (fs::directory_iterator i(from.path.parent_path(), e), last; !e && i != last; i.increment(e))
                if (picture(i->path()))
                    all.push_back(i->path());
            std::sort(all.begin(), all.end(), [](const fs::path &a, const fs::path &b) { return orderOf(a) < orderOf(b); });
            fs::create_directories(pages, e);
            progress.total = all.size();
            for (size_t i = 0; i < all.size() && problem.empty(); ++i)
            {
                char name[16];
                std::snprintf(name, sizeof(name), "%03u", static_cast<unsigned>(i + 1));
                if (progress.stop)
                    problem = kStopped;
                else if (!fs::copy_file(all[i], pages / (name + lower(setup_disc::text(all[i].extension()))), e))
                    problem = kCannotWrite;
                ++progress.done;
            }
        }
        else
            problem = "That file is not a PDF.";
        if (problem.empty() && (fs::is_empty(pages, e) || !inPlace(pages, to)))
            problem = kCannotWrite;
        fs::remove_all(work, e);
        return problem;
    }
}

#endif
