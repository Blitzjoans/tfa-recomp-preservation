// What the setup screen's rows do with the file chosen: setup_screen.h has the long form.
#if !defined(__vita__)

#include "setup_screen.h"
#include "game_module.h"
#include "install_layout.h"
#include "setup_zip.h"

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
            FILE *f = openChosen(from);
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
            if (!from.piece.empty()) // (an image as it is in a .zip)
            {
                setup_zip::Zip zip;
                const setup_zip::Item *item = zip.open(openChosen(from), problem) ? zip.find(from.piece) : nullptr;
                const uint64_t at = item && item->method == 0 && !item->locked ? zip.dataAt(*item) : 0u;
                return at != 0u && disc.openPart(openChosen(from), at, item->size, problem);
            }
#if defined(__ANDROID__)
            if (!from.address.empty())
            {
                disc.named(from.address);
                return disc.openDescriptor(androidOpenFile(from.address), problem);
            }
#endif
            return disc.open(from.path, problem);
        }

#if defined(__ANDROID__)
        // (Java's side takes either: SetupFiles.java)
        std::string addressOf(const Chosen &from) { return !from.address.empty() ? from.address : setup_disc::text(from.path); }
#endif

        // Where a piece of a .zip is written out to be worked with; emptied before and after.
        fs::path scratch()
        {
            std::error_code e;
            return fs::current_path(e) / "runs" / "temp" / "setup";
        }

        // The piece as a file of its own, or its folder's files in one.
        std::string writtenOut(const Chosen &from, Chosen &to, Progress &progress)
        {
            setup_zip::Zip zip;
            std::string problem;
            std::error_code e;
            if (!zip.open(openChosen(from), problem))
                return problem;
            const fs::path folder = scratch();
            fs::remove_all(folder, e);
            const bool all = from.piece.back() == '/';
            std::vector<const setup_zip::Item *> items;
            for (const setup_zip::Item &i : zip.items())
                if (all ? i.name.rfind(from.piece, 0) == 0 && i.name.back() != '/' : i.name == from.piece)
                    items.push_back(&i);
            progress.done = 0;
            uint64_t total = 0;
            for (const setup_zip::Item *i : items)
                total += i->size;
            progress.total = total;
            if (items.empty())
                return kUnreadable;
            if (const uint64_t room = setup_disc::freeAt(folder); room > 0u && room < total + (64ull << 20))
                return "The game's folder cannot be written to: is there room left?";
            for (const setup_zip::Item *i : items)
            {
                const size_t slash = i->name.find_last_of('/');
                const std::string name = all ? i->name.substr(from.piece.size()) : i->name.substr(slash == std::string::npos ? 0u : slash + 1u);
                fs::path file = folder;
                bool good = !name.empty();
                std::string part;
                for (const char c : name + '/') // (a zip is somebody's file: nothing in it may point elsewhere)
                    if (c != '/')
                        part += c;
                    else
                    {
                        good = good && !part.empty() && part != "." && part != ".." && part.find(':') == std::string::npos;
                        file /= fs::path(std::u8string(part.begin(), part.end()));
                        part.clear();
                    }
                if (!good)
                    return kUnreadable;
                if (!zip.extract(*i, file, progress, problem))
                    return problem;
                to = {all ? folder : file, {}, {}};
            }
            progress.done = 0;
            progress.total = 0;
            return {};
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
            return androidFilm(addressOf(from), setup_disc::text(part), progress);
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

    FILE *openChosen(const Chosen &from)
    {
#if defined(__ANDROID__)
        if (!from.address.empty())
        {
            const int descriptor = androidOpenFile(from.address);
            return descriptor >= 0 ? fdopen(descriptor, "rb") : nullptr;
        }
#endif
        return setup_disc::openFile(from.path, "rb");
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

    namespace
    {
        // Every file under `p`, each folder after what it has. Links are left where they are, and what is behind them.
        void gather(const fs::path &p, std::vector<fs::path> &files)
        {
            std::error_code e;
            const fs::file_type kind = fs::symlink_status(p, e).type();
            if (e || (kind != fs::file_type::regular && kind != fs::file_type::directory))
                return;
            if (kind == fs::file_type::directory)
                for (fs::directory_iterator i(p, e), last; !e && i != last; i.increment(e))
                    gather(i->path(), files);
            files.push_back(p);
        }

        // What the disc, the film and the manual left in the game's folder; the program first, so that a removal stopped
        // halfway is a game not installed.
        std::vector<fs::path> installedFiles(const setup_screen::Game &game)
        {
            std::vector<fs::path> files;
            for (const std::string &name : {game.release.elf, std::string("SYSTEM.CNF"), std::string("TFA.ZIP"), std::string("TFA2.ZIP"), std::string("TA_XTRAS.ZIP"),
                                            std::string("SOUNDE.ZIP"), std::string("SOUND"), std::string("IOP"), std::string("FMV"), std::string("MANUAL"), std::string("setup.part"),
                                            std::string("CODE"), std::string("ART")})
                gather(game.folder / name, files);
            if (const fs::path code = game_module::folderOf(game.folder); code.parent_path() != game.folder) // (Android's: somewhere else)
                gather(code, files);
            return files;
        }
        uint64_t sizeOfAll(const std::vector<fs::path> &files)
        {
            uint64_t all = 0;
            std::error_code e;
            for (const fs::path &p : files)
                if (const uint64_t n = fs::is_regular_file(p, e) ? static_cast<uint64_t>(fs::file_size(p, e)) : 0u; !e)
                    all += n;
            return all;
        }
    }

    uint64_t gameSize(const setup_screen::Game &game) { return sizeOfAll(installedFiles(game)); }

    std::string removeGame(const setup_screen::Game &game, bool all, Progress &progress, Parts &parts)
    {
        std::vector<fs::path> files = installedFiles(game);
        std::error_code e;
        if (all)
        {
            for (const char *name : {"mc0", "mc1"})
                gather(game.folder / name, files);
            if (!install_layout::isNew()) // (that layout's saves are the player's folder of their own)
                for (const char *name : {"quick.ps2state", "states", "settings.ini", "settings_ps2.ini", "settings_deck.ini", "settings_machine.ini", "play_mode.txt",
                                         "imgui.ini", "shader cache", "Saves/Backups", "Saves/Exports"})
                    gather(fs::current_path(e) / name, files);
        }
        progress.done = 0;
        progress.total = std::max<uint64_t>(1u, sizeOfAll(files));
        std::string left;
        for (const fs::path &p : files)
        {
            if (progress.stop)
                return kStopped;
            const bool file = fs::is_regular_file(p, e);
            const uint64_t size = file ? static_cast<uint64_t>(fs::file_size(p, e)) : 0u;
            if (file)
                progress.file(setup_disc::text(p.filename()));
            fs::remove(p, e); // (a folder only when it is empty: one with a file of the player's stays)
            if (e && file && left.empty())
                left = setup_disc::text(p);
            progress.done += size;
        }
        std::fprintf(stderr, "[setup] removed: %zu files and folders%s\n", files.size(), all ? ", the saves and the settings too" : "");
        parts = {left};
        return left.empty() ? "" : "A file could not be deleted: {0}";
    }

    bool filesThere(const setup_screen::Game &game)
    {
        std::error_code e;
        return fs::is_regular_file(game.folder / game.release.elf, e);
    }

    bool gameThere(const setup_screen::Game &game) { return filesThere(game) && codeThere(game); }

    bool openDisc(Disc &disc, const Chosen &from, std::string &problem) { return open(disc, from, problem); }

#if defined(_WIN32)
    int runProgram(const fs::path &program, const std::vector<fs::path> &args, Progress &progress, const std::function<void(const std::string &)> &said)
    {
        std::wstring line = quoted(program.wstring());
        for (const fs::path &arg : args)
            line += L" " + quoted(arg.wstring());
        return runTool(line, progress, said, nullptr);
    }
#endif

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

    std::string installGame(const setup_screen::Game &game, const Chosen &from, Progress &progress, Parts &parts, Pack *more)
    {
        std::string problem;
        Disc disc;
        bool there = false; // (the disc open)
        std::error_code e;
        if (has(beginning(from, 4), 0, "PK\x03\x04"))
        {
            setup_zip::Zip zip;
            if (!zip.open(openChosen(from), problem))
                return problem;
            Pack pack;
            if (from.piece.empty() && !inZip(from, game, pack, ""))
                return "There is no image of the European disc (.iso) in that zip.";
            const std::string piece = from.piece.empty() ? pack.disc->piece : from.piece;
            if (more)
                *more = pack;
#if defined(__ANDROID__)
            if (piece.empty()) // (the Steam Deck's package: the disc's files are in it already)
                return androidZip(addressOf(from), setup_disc::text(game.folder), progress);
#endif
            const setup_zip::Item *item = zip.find(piece);
            if (!item)
                return kUnreadable;
            if (item->method == 0 && !item->locked)
            {
                const uint64_t at = zip.dataAt(*item);
                disc.named(piece + " " + std::to_string(item->size) + " " + std::to_string(item->crc));
                there = at != 0u && disc.openPart(openChosen(from), at, item->size, problem);
                if (at == 0u)
                    problem = "The zip is damaged or incomplete. Download it or copy it again.";
            }
            else
            {
                Chosen image; // (compressed in it: written out first, which takes its room twice)
                problem = writtenOut({from.path, from.address, piece}, image, progress);
                there = problem.empty() && disc.open(image.path, problem);
                disc.named(piece + " " + std::to_string(item->size) + " " + std::to_string(item->crc));
            }
        }
        else
            there = open(disc, from, problem);
        struct Emptied
        {
            ~Emptied()
            {
                std::error_code x;
                fs::remove_all(scratch(), x);
            }
        } emptied;
        if (there && disc.check(game.release, progress, problem) && disc.copyAll(game.release, game.folder, progress, problem))
            return {};
        parts = {game.release.serial, number(static_cast<double>(progress.total) / 1e9 + 0.05, 1)};
        return problem.empty() ? kUnreadable : problem;
    }

    std::string addFilm(const setup_screen::Game &game, const Chosen &from, Progress &progress, Parts &parts)
    {
        if (!from.piece.empty())
        {
            Chosen file;
            std::string bad = writtenOut(from, file, progress);
            if (bad.empty())
                bad = addFilm(game, file, progress, parts);
            std::error_code x;
            fs::remove_all(scratch(), x);
            return bad;
        }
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
            if (from.address.empty())
            {
                if (fs::equivalent(from.path, to, e))
                    return {};
                const uint64_t size = fs::file_size(from.path, e);
                progress.total = e ? 0u : size;
            }
            in = openChosen(from);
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
        if (!from.piece.empty())
        {
            Chosen file;
            std::string bad = writtenOut(from, file, progress);
            if (bad.empty())
                bad = addManual(game, file, language, progress, parts);
            fs::remove_all(scratch(), e);
            return bad;
        }
        const fs::path to = game.folder / "MANUAL" / language;
        const fs::path work = fs::current_path(e) / "runs" / "temp" / "manual"; // (whole, or not there)
        const fs::path pages = work / "MANUAL" / language;
        fs::remove_all(work, e);
        std::string problem;
        // The pictures of a folder, in the order of their names, as pages.
        const auto picturesOf = [&](const fs::path &folder)
        {
            std::vector<fs::path> all;
            std::error_code x;
            for (fs::directory_iterator i(folder, x), last; !x && i != last; i.increment(x))
                if (picture(i->path()))
                    all.push_back(i->path());
            std::sort(all.begin(), all.end(), [](const fs::path &a, const fs::path &b) { return orderOf(a) < orderOf(b); });
            return all;
        };
        const auto copied = [&](const std::vector<fs::path> &all, const fs::path &into)
        {
            fs::create_directories(into, e);
            for (size_t i = 0; i < all.size() && problem.empty(); ++i)
            {
                char name[16];
                std::snprintf(name, sizeof(name), "%03u", static_cast<unsigned>(i + 1));
                if (progress.stop)
                    problem = kStopped;
                else if (!fs::copy_file(all[i], into / (name + lower(setup_disc::text(all[i].extension()))), e))
                    problem = kCannotWrite;
                ++progress.done;
            }
        };
        if (from.address.empty() && fs::is_directory(from.path, e))
        {
            // A folder of pages: one language's, or one in it for each (Manual/es/01.jpg).
            std::vector<std::pair<std::string, std::vector<fs::path>>> each;
            for (fs::directory_iterator i(from.path, e), last; !e && i != last; i.increment(e))
            {
                const std::string name = lower(setup_disc::text(i->path().filename()));
                std::error_code x;
                if ((name == "en" || name == "fr" || name == "es" || name == "de" || name == "it") && i->is_directory(x))
                    if (std::vector<fs::path> all = picturesOf(i->path()); !all.empty())
                        each.emplace_back(name, std::move(all));
            }
            if (each.empty())
                each.emplace_back(language, picturesOf(from.path));
            uint64_t total = 0;
            for (const auto &[name, all] : each)
                total += all.size();
            progress.total = total;
            if (total == 0u)
                return kUnreadable;
            for (const auto &[name, all] : each)
            {
                if (problem.empty())
                    copied(all, work / "MANUAL" / name);
                if (problem.empty() && !inPlace(work / "MANUAL" / name, game.folder / "MANUAL" / name))
                    problem = kCannotWrite;
            }
            fs::remove_all(work, e);
            return problem;
        }
        if (has(beginning(from, 1024), 0, "%PDF"))
        {
#if defined(__ANDROID__)
            fs::create_directories(pages, e);
            problem = androidManual(addressOf(from), setup_disc::text(pages), progress);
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
            const std::vector<fs::path> all = picturesOf(from.path.parent_path());
            progress.total = all.size();
            copied(all, pages);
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
