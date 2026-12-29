// Where the program itself goes: setup_place.h has the long form.
#if !defined(__vita__)

#include "setup_place.h"
#include "game_module.h"
#include "menu_text.h"
#include "sha256.h"
#include "updates.h"

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winhttp.h>
#endif

namespace fs = std::filesystem;
using setup_disc::Progress;

namespace setup_place
{
#if defined(_WIN32)
    namespace
    {
        constexpr const wchar_t *kProgram = L"Transformers Armada.exe", *kFolder = L"Transformers Armada", *kIcon = L"Transformers Armada.lnk", *kSecondIcon = L"Transformers Armada (2).lnk";
        constexpr uint64_t kRoom = 8ull << 30; // (the game, its code being made, and some to spare)

        const wchar_t *variable(const wchar_t *name)
        {
            const wchar_t *v = _wgetenv(name);
            return v && *v ? v : nullptr;
        }

        fs::path known(const KNOWNFOLDERID &id)
        {
            wchar_t *found = nullptr;
            fs::path path;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &found)))
                path = found;
            CoTaskMemFree(found);
            return path;
        }

        // The Windows shell's objects, on this thread, while it lasts.
        struct Shell
        {
            const HRESULT made = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            ~Shell()
            {
                if (SUCCEEDED(made))
                    CoUninitialize();
            }
        };
        template <class T>
        struct Held
        {
            T *p = nullptr;
            ~Held()
            {
                if (p)
                    p->Release();
            }
            T *operator->() const { return p; }
        };

        // What a shortcut opens ("" when it is none).
        fs::path opensOf(const fs::path &link)
        {
            std::error_code e;
            if (!fs::exists(link, e))
                return {};
            const Shell shell;
            Held<IShellLinkW> it;
            Held<IPersistFile> file;
            wchar_t target[32768] = {};
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&it.p))) || FAILED(it->QueryInterface(IID_PPV_ARGS(&file.p))) ||
                FAILED(file->Load(link.c_str(), STGM_READ)) || FAILED(it->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH)))
                return {};
            return target;
        }

        bool same(const fs::path &a, const fs::path &b)
        {
            std::error_code e;
            return fs::equivalent(a, b, e) && !e;
        }

        fs::path desktopFolder() { return variable(L"TF_SETUP_DESKTOP") ? fs::path(variable(L"TF_SETUP_DESKTOP")) : known(FOLDERID_Desktop); } // (tests: another folder)

        // The player's own, or made while it ran: not part of the program.
        bool stays(const std::wstring &name)
        {
            for (const wchar_t *n : {L"game", L"runs", L"logs", L"Saves", L"states", L"shader cache", L"hd_textures", L"settings.ini", L"settings_ps2.ini", L"settings_deck.ini", L"settings_machine.ini",
                                     L"play_mode.txt", L"imgui.ini", L"quick.ps2state"})
                if (_wcsicmp(n, name.c_str()) == 0)
                    return true;
            return false;
        }

        constexpr const char *kCannotWrite = "The folder cannot be written to.";

        // Files to copy, each with its name in the new folder.
        struct Files
        {
            std::vector<std::pair<fs::path, fs::path>> list;
            uint64_t total = 0;

            void add(const fs::path &file, const fs::path &name)
            {
                std::error_code e;
                if (const uint64_t size = fs::file_size(file, e); !e)
                {
                    list.emplace_back(file, name);
                    total += size;
                }
            }
            void gather(const fs::path &folder, const fs::path &at, bool (*leaves)(const std::wstring &) = nullptr)
            {
                std::error_code e;
                for (fs::directory_iterator i(folder, e), last; !e && i != last; i.increment(e))
                {
                    std::error_code f;
                    const std::wstring name = i->path().filename().wstring();
                    if (leaves && leaves(name))
                        continue;
                    if (i->is_directory(f))
                        gather(i->path(), at / name);
                    else
                        add(i->path(), at / name);
                }
            }
            // `more`: what else goes there, to be counted with it.
            std::string copy(const fs::path &to, Progress &progress, std::vector<std::string> &parts, uint64_t more = 0) const
            {
                std::error_code e;
                progress.done = 0;
                progress.total = total + more;
                fs::create_directories(to, e);
                if (e || !fs::is_directory(to, e))
                    return kCannotWrite;
                if (const uint64_t room = setup_disc::freeAt(to), wanted = total + more + (64ull << 20); room > 0u && room < wanted)
                {
                    char amount[32];
                    std::snprintf(amount, sizeof(amount), "%.1f", std::max(0.1, static_cast<double>(wanted - room) / 1e9));
                    parts = {"", amount};
                    return "There is not enough room: {1} GB more are needed.";
                }
                for (const auto &[source, name] : list)
                {
                    if (progress.stop)
                        return "Stopped.";
                    progress.file(setup_disc::text(name.filename()));
                    const fs::path target = to / name;
                    fs::path part = target;
                    part += L".part";
                    fs::create_directories(target.parent_path(), e);
                    const uint64_t before = progress.done;
                    struct Step
                    {
                        Progress &progress;
                        uint64_t before;
                    } step{progress, before};
                    const auto said = [](LARGE_INTEGER, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, LPVOID self) -> DWORD
                    {
                        const Step &s = *static_cast<Step *>(self);
                        s.progress.done = s.before + static_cast<uint64_t>(done.QuadPart);
                        return s.progress.stop ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
                    };
                    // (beside the old one and then in its place: a program that runs keeps its file open)
                    if (!CopyFileExW(source.c_str(), part.c_str(), said, &step, nullptr, 0) || !MoveFileExW(part.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
                    {
                        const DWORD why = GetLastError();
                        DeleteFileW(part.c_str());
                        if (progress.stop)
                            return "Stopped.";
                        parts = {setup_disc::text(name)};
                        return why == ERROR_ACCESS_DENIED || why == ERROR_SHARING_VIOLATION ? "{0} is in use: close the game and try again." : kCannotWrite;
                    }
                    progress.done = before + fs::file_size(target, e);
                }
                progress.file("");
                return {};
            }
        };

        // A file of the web's (https, and wherever it sends on to). False: not there, or not whole.
        bool download(const std::wstring &address, const fs::path &file, Progress &progress)
        {
            struct Closed
            {
                HINTERNET h;
                ~Closed()
                {
                    if (h)
                        WinHttpCloseHandle(h);
                }
            };
            URL_COMPONENTS u{};
            u.dwStructSize = sizeof(u);
            wchar_t host[256] = {}, path[2048] = {};
            u.lpszHostName = host, u.dwHostNameLength = 256;
            u.lpszUrlPath = path, u.dwUrlPathLength = 2048;
            if (!WinHttpCrackUrl(address.c_str(), 0, 0, &u))
                return false;
            const bool safe = u.nScheme == INTERNET_SCHEME_HTTPS;
            const Closed session{WinHttpOpen(L"transformers-armada-setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
            const Closed site{session.h ? WinHttpConnect(session.h, host, u.nPort, 0) : nullptr};
            const Closed request{site.h ? WinHttpOpenRequest(site.h, L"GET", path, nullptr, nullptr, nullptr, safe ? WINHTTP_FLAG_SECURE : 0) : nullptr};
            DWORD status = 0, length = sizeof(status);
            if (!request.h || !WinHttpSendRequest(request.h, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request.h, nullptr) ||
                !WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &length, nullptr) || status != 200)
            {
                std::fprintf(stderr, "[setup] download: status %lu, error %lu\n", status, GetLastError());
                return false;
            }
            wchar_t size[32] = {};
            length = sizeof(size);
            const uint64_t whole = WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, size, &length, nullptr) ? _wcstoui64(size, nullptr, 10) : 0u;
            progress.done = 0;
            progress.total = whole;
            fs::path part = file;
            part += L".part";
            FILE *out = setup_disc::openFile(part, "wb");
            std::vector<uint8_t> block(1u << 18);
            uint64_t done = 0;
            bool good = out != nullptr;
            for (DWORD got = 1; good && got > 0;)
            {
                good = !progress.stop && WinHttpReadData(request.h, block.data(), static_cast<DWORD>(block.size()), &got) && std::fwrite(block.data(), 1, got, out) == got;
                progress.done = done += good ? got : 0u;
            }
            if (out)
                good = std::fclose(out) == 0 && good;
            good = good && done > 0u && (whole == 0u || done == whole) && MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
            if (!good)
                DeleteFileW(part.c_str());
            return good;
        }

        // A text of the setup's own, in the player's language, with a line for each step.
        bool instructions(const fs::path &file, std::initializer_list<const char *> steps)
        {
            std::string text = "\xEF\xBB\xBF";
            int n = 0;
            for (const char *s : steps)
                text += std::to_string(++n) + ". " + menu_text::t(s) + "\r\n\r\n";
            FILE *f = setup_disc::openFile(file, "wb");
            return f && (static_cast<void>(std::fwrite(text.data(), 1, text.size(), f)), std::fclose(f) == 0);
        }
    }

    bool others() { return game_module::needed() && !setup_work::underWine(); }

    fs::path folderFor(Device device, const fs::path &in) { return in / (device == Device::Deck ? L"Transformers Armada - Steam Deck" : L"Transformers Armada - Android"); }

    std::string makeFor(Device device, const fs::path &program, const setup_screen::Game &game, const setup_work::Pack &pack, const fs::path &in, Progress &progress, std::vector<std::string> &parts)
    {
        const fs::path to = folderFor(device, in);
        std::error_code e;
        Files files;
        if (device == Device::Deck)
        {
            files.gather(program, {}, [](const std::wstring &name) { return stays(name) || name == L"deck"; });
            files.gather(game.folder, "game");
            files.add(program / "deck" / "steam_deck.py", "steam_deck.py");
            files.add(program / "deck" / "Add to Steam.desktop", fs::path(std::u8string(reinterpret_cast<const char8_t *>(menu_text::t("Add to Steam")))) += L".desktop");
            if (const std::string problem = files.copy(to, progress, parts); !problem.empty())
                return problem;
            instructions(to / L"LEEME - README.txt", {"Copy this whole folder to the Steam Deck, for example into its home folder.",
                                                      "In desktop mode, open \"Add to Steam\" in that folder and say yes.",
                                                      "Open Transformers Armada from your Steam library, on the desktop or in Gaming Mode."});
        }
        else
        {
            const auto as = [&](const setup_work::Chosen &from, const wchar_t *name)
            {
                if (from.piece.empty() && fs::is_regular_file(from.path, e))
                    files.add(from.path, std::wstring(name) + from.path.extension().wstring());
            };
            if (pack.disc)
                files.add(pack.disc->path, L"Transformers Armada" + pack.disc->path.extension().wstring()); // (a .zip with it goes as it is: the app takes it too)
            if (pack.film)
                as(*pack.film, L"Transformers Armada - making of");
            if (pack.manual && !pack.manualPages)
                as(*pack.manual, L"Transformers Armada - manual");
            const std::string address = std::getenv("TF_SETUP_APK") ? std::getenv("TF_SETUP_APK") : updates::releaseFile("Transformers-Armada.apk"); // (the first: tests)
            fs::create_directories(to, e);
            progress.file("Transformers-Armada.apk");
            if (!download(std::wstring(address.begin(), address.end()), to / L"Transformers-Armada.apk", progress))
                return progress.stop ? "Stopped." : "The phone's app could not be downloaded. Is there an internet connection?";
            if (const std::string problem = files.copy(to, progress, parts); !problem.empty())
                return problem;
            instructions(to / L"LEEME - README.txt", {"Copy what is in this folder to the phone's Downloads folder.",
                                                      "On the phone, open Transformers-Armada.apk there and install it. Android asks whether it may: it does not come from its store.",
                                                      "Open Transformers Armada and press INSTALL THE GAME. It finds the image by itself and makes the game on the phone: it takes some minutes, once."});
        }
        std::fprintf(stderr, "[setup] for %s: %s\n", device == Device::Deck ? "a Steam Deck" : "a phone", setup_disc::text(to).c_str());
        return {};
    }

    void show(const fs::path &folder)
    {
        if (!variable(L"PS2X_WINDOW_HIDDEN"))
            ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    bool installing() { return variable(L"TF_SETUP_FROM") != nullptr; }
    fs::path installerFolder() { return installing() ? fs::path(variable(L"TF_SETUP_FROM")) : fs::path(); }

    fs::path first()
    {
        std::error_code e;
        if (const wchar_t *asked = variable(L"TF_SETUP_INSTALL_TO")) // (tests)
            return asked;
        // (one this installer made: a game built by hand may have a program and an icon of the same name, and is not written over)
        for (const wchar_t *icon : {kIcon, kSecondIcon})
            if (const fs::path before = opensOf(desktopFolder() / icon); !before.empty() && before.filename() == kProgram && fs::exists(before, e) && fs::exists(before.parent_path() / L"maker", e))
                return before.parent_path();
        // The drive the installer was opened from when it is one of the PC's own, then the system's, then the one with most room.
        std::vector<std::pair<uint64_t, std::wstring>> drives;
        const auto add = [&](const std::wstring &root)
        {
            const auto room = fs::space(root, e);
            if (GetDriveTypeW(root.c_str()) == DRIVE_FIXED && !e)
                drives.emplace_back(room.available, root);
        };
        add(installerFolder().root_path().wstring());
        add((variable(L"SystemDrive") ? std::wstring(variable(L"SystemDrive")) : L"C:") + L"\\");
        const size_t liked = drives.size();
        for (int i = 2; i < 26; ++i)
            if (GetLogicalDrives() & (1ul << i))
                add(std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\");
        std::stable_sort(drives.begin() + static_cast<std::ptrdiff_t>(std::min(liked, drives.size())), drives.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        std::wstring root = drives.empty() ? L"C:\\" : drives.front().second;
        for (const auto &[room, drive] : drives)
            if (room >= kRoom)
            {
                root = drive;
                break;
            }
        for (const wchar_t *name : {L"Games", L"Juegos", L"Jeux", L"Spiele", L"Giochi"})
            if (fs::is_directory(fs::path(root) / name, e))
                return fs::path(root) / name / kFolder;
        return fs::path(root) / L"Games" / kFolder;
    }

    fs::path inside(const fs::path &chosen)
    {
        std::error_code e;
        if (fs::exists(chosen / kProgram, e) || _wcsicmp(chosen.filename().c_str(), kFolder) == 0)
            return chosen;
        return chosen / kFolder;
    }

    std::string put(const fs::path &to, Progress &progress, std::vector<std::string> &parts)
    {
        std::error_code e;
        const fs::path from = fs::current_path(e);
        if (same(from, to))
            return {};
        // (nothing is touched while the program there runs; an update waits for the one that asked for it to end)
        for (int tries = updating() ? 80 : 1; tries > 0 && !progress.stop; --tries)
        {
            const HANDLE file = CreateFileW((to / kProgram).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            const DWORD why = file == INVALID_HANDLE_VALUE ? GetLastError() : 0;
            if (file != INVALID_HANDLE_VALUE)
                CloseHandle(file);
            if (why != ERROR_SHARING_VIOLATION && why != ERROR_ACCESS_DENIED)
                break;
            if (tries > 1)
                Sleep(250);
            else
            {
                parts = {setup_disc::text(kProgram)};
                return "{0} is in use: close the game and try again.";
            }
        }
        Files files;
        files.gather(from, {}, stays);
        files.gather(from / "game" / "ART", fs::path("game") / "ART"); // (the disc's pictures, made already)
        for (const wchar_t *old : {L"maker", L"setup_screen", L"deck"}) // (whole folders of the program's: nothing of an older one stays)
            fs::remove_all(to / old, e);
        const std::string problem = files.copy(to, progress, parts);
        if (problem.empty())
            std::fprintf(stderr, "[setup] the program: %zu files put in %s\n", files.list.size(), setup_disc::text(to).c_str());
        return problem;
    }

    bool icon(const fs::path &folder, const fs::path &picture)
    {
        std::error_code e;
        const fs::path program = folder / kProgram;
        const fs::path desktop = desktopFolder();
        if (setup_work::underWine() || !fs::exists(program, e) || desktop.empty())
            return false;
        // (an icon of that name that opens a game in another folder stays as it is)
        const fs::path opens = opensOf(desktop / kIcon);
        const wchar_t *name = !opens.empty() && fs::exists(opens, e) && !same(opens.parent_path(), folder) ? kSecondIcon : kIcon;
        const Shell shell;
        Held<IShellLinkW> it;
        Held<IPersistFile> file;
        const bool good = SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&it.p))) && SUCCEEDED(it->SetPath(program.c_str())) &&
                          SUCCEEDED(it->SetWorkingDirectory(folder.c_str())) && SUCCEEDED(it->SetDescription(L"Transformers Armada")) &&
                          (!fs::exists(picture, e) || SUCCEEDED(it->SetIconLocation(picture.c_str(), 0))) && SUCCEEDED(it->QueryInterface(IID_PPV_ARGS(&file.p))) &&
                          SUCCEEDED(file->Save((desktop / name).c_str(), TRUE));
        std::fprintf(stderr, "[setup] the desktop's icon: %s\n", good ? "made" : "not made");
        return good;
    }

    void removeIcon(const fs::path &folder)
    {
        std::error_code e;
        for (const wchar_t *name : {kIcon, kSecondIcon})
        {
            const fs::path link = desktopFolder() / name;
            if (const fs::path opens = opensOf(link); !opens.empty() && same(opens.parent_path(), folder))
                fs::remove(link, e);
        }
    }

    bool start(const fs::path &folder)
    {
        // (as from its icon: without this program's own variables, that say it is the installer, nor the settings files of the game that asked for the update)
        const std::wstring temporary = (known(FOLDERID_LocalAppData) / "Temp").wstring(); // (this one's own are in its temporary folder: main.cpp, keepTemporaryFilesHere)
        return updates::startProgram(folder / kProgram, folder,
                                     {{L"TF_SETUP_FROM", L""}, {L"TF_SETUP", L""}, {L"TF_SETUP_GET", L""}, {L"TF_SETUP_UPDATE", L""}, {L"TF_SETUP_INSTALL_TO", L""}, {L"TF_SETUP_DESKTOP", L""},
                                      {L"TF_SETUP_SCRIPT", L""}, {L"TRANSFORMERS_GAME_DIR", L""}, {L"TF_PLAY_MODE_BASE", L""}, {L"PS2X_SETTINGS_FILE", L""}, {L"TMP", temporary}, {L"TEMP", temporary}});
    }

    bool updating() { return installing() && variable(L"TF_SETUP_UPDATE"); }
#else
    bool installing() { return false; }
    fs::path installerFolder() { return {}; }
    fs::path first() { return {}; }
    fs::path inside(const fs::path &chosen) { return chosen; }
    std::string put(const fs::path &, Progress &, std::vector<std::string> &) { return {}; }
    bool icon(const fs::path &, const fs::path &) { return false; }
    void removeIcon(const fs::path &) {}
    bool start(const fs::path &) { return false; }
    bool updating() { return false; }
    bool others() { return false; }
    fs::path folderFor(Device, const fs::path &in) { return in; }
    std::string makeFor(Device, const fs::path &, const setup_screen::Game &, const setup_work::Pack &, const fs::path &, Progress &, std::vector<std::string> &) { return {}; }
    void show(const fs::path &) {}
#endif

    // ---- an update ----
    namespace
    {
#if defined(__ANDROID__)
        constexpr const char *kUpdate = "Transformers-Armada.apk"; // (UpdateFile.java's too)
#else
        constexpr const char *kUpdate = "Transformers-Armada-setup.exe";
#endif
        fs::path updateFolder()
        {
            std::error_code e;
            return fs::absolute(fs::path("runs") / "update", e);
        }

        bool fetch(const std::string &address, const fs::path &file, Progress &progress)
        {
#if defined(_WIN32)
            return download(std::wstring(address.begin(), address.end()), file, progress);
#elif defined(__ANDROID__)
            return androidDownload(address, file.string(), progress);
#else
            (void)address, (void)file, (void)progress;
            return false;
#endif
        }

        std::string sumOf(const fs::path &file)
        {
            FILE *f = setup_disc::openFile(file, "rb");
            if (!f)
                return {};
            Sha256 sum;
            std::vector<uint8_t> block(1u << 20);
            for (size_t n; (n = std::fread(block.data(), 1, block.size(), f)) > 0u;)
                sum.add(block.data(), n);
            const bool whole = std::ferror(f) == 0;
            std::fclose(f);
            return whole ? sum.text() : std::string();
        }

        // The sum of `name` in a list as sha256sum writes it ("<sum>  <name>", a * before the name for a binary file).
        std::string listed(const fs::path &list, const std::string &name)
        {
            FILE *f = setup_disc::openFile(list, "rb");
            if (!f)
                return {};
            std::string text(1u << 16, '\0'), found;
            text.resize(std::fread(text.data(), 1, text.size(), f));
            std::fclose(f);
            std::istringstream lines(text);
            for (std::string sum, file; lines >> sum >> file;)
                if (sum.size() == 64u && (file == name || file == "*" + name))
                    found = sum;
            return found;
        }
    }

    std::string getUpdate(const std::string &tag, Progress &progress, std::vector<std::string> &parts)
    {
        constexpr const char *kNotDownloaded = "The new version could not be downloaded. Is there an internet connection?";
        const fs::path folder = updateFolder(), file = folder / kUpdate, list = folder / "SHA256SUMS.txt";
        std::error_code e;
        fs::create_directories(folder, e);
        if (const uint64_t room = setup_disc::freeAt(folder); room > 0u && room < (200ull << 20))
        {
            char amount[32];
            std::snprintf(amount, sizeof(amount), "%.1f", std::max(0.1, static_cast<double>((200ull << 20) - room) / 1e9));
            parts = {"", amount};
            return "There is not enough room: {1} GB more are needed.";
        }
        if (!fetch(updates::releaseFile("SHA256SUMS.txt", tag), list, progress))
            return progress.stop ? "Stopped." : kNotDownloaded;
        const std::string right = listed(list, kUpdate);
        if (right.empty())
            return kNotDownloaded;
        if (sumOf(file) != right)
        {
            progress.done = 0;
            progress.total = 0;
            progress.file(kUpdate);
            if (!fetch(updates::releaseFile(kUpdate, tag), file, progress))
                return progress.stop ? "Stopped." : kNotDownloaded;
            if (sumOf(file) != right)
            {
                fs::remove(file, e);
                return "The download arrived damaged. Try again in a while.";
            }
        }
        std::fprintf(stderr, "[setup] %s of %s: downloaded, and its sum is right\n", kUpdate, tag.c_str());
        return {};
    }

    bool openUpdate()
    {
#if defined(_WIN32)
        std::error_code e;
        const std::wstring temporary = (known(FOLDERID_LocalAppData) / "Temp").wstring();
        return updates::startProgram(updateFolder() / kUpdate, updateFolder(),
                                     {{L"TF_SETUP_UPDATE", L"1"}, {L"TF_SETUP_INSTALL_TO", fs::current_path(e).wstring()}, {L"TF_SETUP", L""}, {L"TF_SETUP_GET", L""}, {L"TF_SETUP_SCRIPT", L""},
                                      {L"TRANSFORMERS_GAME_DIR", L""}, {L"TF_PLAY_MODE_BASE", L""}, {L"PS2X_SETTINGS_FILE", L""}, {L"TMP", temporary}, {L"TEMP", temporary}});
#elif defined(__ANDROID__)
        return androidInstall();
#else
        return false;
#endif
    }
}

#endif
