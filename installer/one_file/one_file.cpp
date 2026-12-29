// The one file a player downloads for a Windows PC: the whole program (tools/make_package.py) behind this small one, put together by
// pack.py. Opened, it unpacks that into a temporary folder and starts it there with TF_SETUP_FROM = the folder this file is in; the
// program's own setup screen does the rest (transformers/src/setup_place.h: where to install, the disc's image looked for beside this
// file). When the setup screen closes, the temporary folder is taken away again. It needs nothing installed, and writes nowhere else.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    // What pack.py writes at the end of the file (packed bytes before it, a raw deflate stream).
    struct Tail
    {
        char mark[8]; // "TFAPACK1"
        uint64_t packed, whole;
        uint32_t crc, files;
    };
    static_assert(sizeof(Tail) == 32);

    enum class Problem
    {
        None,
        Damaged,
        CannotWrite,
        NoRoom,
        CannotStart
    };
    struct Failure
    {
        Problem what;
    };

    // The same words in the game's five languages: English, French, Spanish, German, Italian.
    const wchar_t *words(const wchar_t *const (&all)[5])
    {
        switch (PRIMARYLANGID(GetUserDefaultUILanguage()))
        {
        case LANG_FRENCH: return all[1];
        case LANG_SPANISH: return all[2];
        case LANG_GERMAN: return all[3];
        case LANG_ITALIAN: return all[4];
        default: return all[0];
        }
    }
    const wchar_t *const kOpening[5] = {L"Opening...", L"Ouverture...", L"Abriendo...", L"Wird ge\u00F6ffnet...", L"Apertura..."};
    const wchar_t *said(Problem p)
    {
        static const wchar_t *const damaged[5] = {
            L"This file is damaged or incomplete. Download it again.", L"Ce fichier est endommag\u00E9 ou incomplet. T\u00E9l\u00E9chargez-le \u00E0 nouveau.",
            L"Este archivo est\u00E1 da\u00F1ado o incompleto. Desc\u00E1rgalo otra vez.", L"Diese Datei ist besch\u00E4digt oder unvollst\u00E4ndig. Lade sie noch einmal herunter.",
            L"Questo file \u00E8 danneggiato o incompleto. Scaricalo di nuovo."};
        static const wchar_t *const cannotWrite[5] = {
            L"The temporary files folder cannot be written to.", L"Impossible d'\u00E9crire dans le dossier des fichiers temporaires.",
            L"No se puede escribir en la carpeta de archivos temporales.", L"In den Ordner f\u00FCr tempor\u00E4re Dateien kann nicht geschrieben werden.",
            L"Impossibile scrivere nella cartella dei file temporanei."};
        static const wchar_t *const noRoom[5] = {
            L"There is not enough room on the Windows drive: 500 MB are needed.", L"Il n'y a pas assez de place sur le disque de Windows : il faut 500 Mo.",
            L"No hay sitio suficiente en el disco de Windows: hacen falta 500 MB.", L"Auf dem Windows-Laufwerk ist nicht genug Platz: 500 MB werden ben\u00F6tigt.",
            L"Non c'\u00E8 abbastanza spazio sul disco di Windows: servono 500 MB."};
        static const wchar_t *const cannotStart[5] = {
            L"The setup could not be opened. An antivirus may have stopped it.", L"L'installation n'a pas pu s'ouvrir. Un antivirus l'a peut-\u00EAtre bloqu\u00E9e.",
            L"No se pudo abrir la instalaci\u00F3n. Puede que la haya parado un antivirus.", L"Die Installation konnte nicht ge\u00F6ffnet werden. Vielleicht hat ein Virenscanner sie gestoppt.",
            L"Impossibile aprire l'installazione. Potrebbe averla bloccata un antivirus."};
        switch (p)
        {
        case Problem::Damaged: return words(damaged);
        case Problem::CannotWrite: return words(cannotWrite);
        case Problem::NoRoom: return words(noRoom);
        default: return words(cannotStart);
        }
    }

    // ---- the files, written as they come out of the packed stream: for each, the length of its name, its size, its name, its bytes ----

    uint32_t g_crcTable[256];
    void makeCrcTable()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            g_crcTable[i] = c;
        }
    }

    class Files
    {
    public:
        Files(fs::path folder, std::atomic<uint64_t> &done) : m_folder(std::move(folder)), m_done(done) {}
        ~Files() { close(); }
        void take(const uint8_t *p, size_t n)
        {
            for (size_t i = 0; i < n; ++i)
                m_crc = g_crcTable[(m_crc ^ p[i]) & 0xFF] ^ (m_crc >> 8);
            m_done += n;
            while (n > 0)
            {
                if (m_file == INVALID_HANDLE_VALUE)
                {
                    const size_t need = m_head.size() < 12 ? 12 : 12 + nameLength(), part = std::min(n, need - m_head.size());
                    m_head.insert(m_head.end(), p, p + part);
                    p += part, n -= part;
                    if (m_head.size() >= 12 && m_head.size() == 12 + nameLength())
                        open();
                    continue;
                }
                const DWORD part = static_cast<DWORD>(std::min<uint64_t>(std::min<uint64_t>(n, m_left), 1u << 30));
                DWORD written = 0;
                if (!WriteFile(m_file, p, part, &written, nullptr) || written != part)
                    throw Failure{GetLastError() == ERROR_DISK_FULL ? Problem::NoRoom : Problem::CannotWrite};
                p += part, n -= part, m_left -= part;
                if (m_left == 0)
                    close();
            }
        }
        uint32_t crc() const { return ~m_crc; }
        uint32_t count() const { return m_count; }
        bool whole() const { return m_file == INVALID_HANDLE_VALUE && m_head.empty(); }

    private:
        uint32_t nameLength() const
        {
            uint32_t v;
            std::memcpy(&v, m_head.data(), 4);
            if (v == 0 || v > 400)
                throw Failure{Problem::Damaged};
            return v;
        }
        void open()
        {
            std::memcpy(&m_left, m_head.data() + 4, 8);
            const std::u8string name(reinterpret_cast<const char8_t *>(m_head.data()) + 12, nameLength());
            const fs::path rel(name);
            if (rel.is_absolute() || rel.has_root_name() || name.find(u8"..") != std::u8string::npos)
                throw Failure{Problem::Damaged};
            m_head.clear();
            const fs::path file = m_folder / rel;
            std::error_code e;
            fs::create_directories(file.parent_path(), e);
            m_file = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (m_file == INVALID_HANDLE_VALUE)
                throw Failure{Problem::CannotWrite};
            ++m_count;
            if (m_left == 0)
                close();
        }
        void close()
        {
            if (m_file != INVALID_HANDLE_VALUE)
                CloseHandle(m_file);
            m_file = INVALID_HANDLE_VALUE;
        }

        fs::path m_folder;
        std::atomic<uint64_t> &m_done;
        std::vector<uint8_t> m_head;
        HANDLE m_file = INVALID_HANDLE_VALUE;
        uint64_t m_left = 0;
        uint32_t m_crc = 0xFFFFFFFFu, m_count = 0;
    };

    // ---- a deflate stream opened (RFC 1951) ----

    class Inflater
    {
    public:
        Inflater(const uint8_t *data, size_t size, Files &out) : m_in(data), m_end(data + size), m_out(out), m_window(kWindow) {}
        void run()
        {
            for (bool last = false; !last;)
            {
                last = bits(1) != 0;
                const uint32_t kind = bits(2);
                if (kind == 0)
                    stored();
                else if (kind == 1)
                    fixed();
                else if (kind == 2)
                    dynamic();
                else
                    throw Failure{Problem::Damaged};
            }
            flush();
        }

    private:
        static constexpr size_t kWindow = 1u << 20; // (written out each time it is full; a copy reaches 32 KB back)
        static constexpr int kFast = 11;
        struct Codes
        {
            uint16_t fast[1 << kFast]; // (length << 12 | symbol; 0: a longer code)
            uint16_t count[16], symbols[320];
            uint32_t first[16], offset[16];
        };

        void fill()
        {
            while (m_count <= 56)
            {
                if (m_in < m_end)
                    m_bits |= static_cast<uint64_t>(*m_in++) << m_count;
                else if (++m_past > 16)
                    throw Failure{Problem::Damaged};
                m_count += 8;
            }
        }
        uint32_t bits(int n)
        {
            if (m_count < n)
                fill();
            const uint32_t v = static_cast<uint32_t>(m_bits & ((1ull << n) - 1));
            m_bits >>= n, m_count -= n;
            return v;
        }
        static uint32_t turned(uint32_t code, int length)
        {
            uint32_t out = 0;
            for (int i = 0; i < length; ++i)
                out |= (code >> i & 1u) << (length - 1 - i);
            return out;
        }
        static void build(Codes &c, const uint8_t *lengths, int n)
        {
            std::memset(&c, 0, sizeof(c));
            for (int i = 0; i < n; ++i)
                ++c.count[lengths[i]];
            c.count[0] = 0;
            uint32_t code = 0, at = 0, next[16] = {};
            for (int l = 1; l < 16; ++l)
            {
                code = (code + c.count[l - 1]) << 1;
                c.first[l] = next[l] = code;
                c.offset[l] = at;
                at += c.count[l];
                if (code + c.count[l] > (1u << l))
                    throw Failure{Problem::Damaged};
            }
            uint32_t place[16];
            std::copy(std::begin(c.offset), std::end(c.offset), place);
            for (int i = 0; i < n; ++i)
                if (const int l = lengths[i])
                {
                    c.symbols[place[l]++] = static_cast<uint16_t>(i);
                    const uint32_t own = next[l]++;
                    if (l <= kFast)
                        for (uint32_t k = turned(own, l); k < (1u << kFast); k += 1u << l)
                            c.fast[k] = static_cast<uint16_t>(l << 12 | i);
                }
        }
        uint32_t symbol(const Codes &c)
        {
            if (m_count < 16)
                fill();
            if (const uint16_t f = c.fast[m_bits & ((1u << kFast) - 1)])
            {
                const int l = f >> 12;
                m_bits >>= l, m_count -= l;
                return f & 0xFFFu;
            }
            uint32_t code = 0;
            for (int l = 1; l < 16; ++l)
            {
                code = code << 1 | static_cast<uint32_t>(m_bits >> (l - 1) & 1u);
                if (l > kFast && code - c.first[l] < c.count[l])
                {
                    m_bits >>= l, m_count -= l;
                    return c.symbols[c.offset[l] + code - c.first[l]];
                }
            }
            throw Failure{Problem::Damaged};
        }
        void put(uint8_t v)
        {
            m_window[m_at++] = v;
            if (m_at == kWindow)
                flush();
        }
        void flush()
        {
            m_out.take(m_window.data() + m_written, m_at - m_written);
            m_total += m_at - m_written;
            if (m_at == kWindow)
            {
                // (the last 32 KB kept at the start, for the copies that reach back)
                std::memmove(m_window.data(), m_window.data() + kWindow - 32768, 32768);
                m_at = 32768;
            }
            m_written = m_at;
        }
        void stored()
        {
            const int spare = m_count & 7;
            m_bits >>= spare, m_count -= spare;
            const uint32_t length = bits(16), check = bits(16);
            if ((length ^ check) != 0xFFFFu)
                throw Failure{Problem::Damaged};
            for (uint32_t i = 0; i < length; ++i)
                put(static_cast<uint8_t>(bits(8)));
        }
        void fixed()
        {
            uint8_t lengths[288], distances[30];
            for (int i = 0; i < 288; ++i)
                lengths[i] = static_cast<uint8_t>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            std::fill(std::begin(distances), std::end(distances), static_cast<uint8_t>(5));
            build(m_literals, lengths, 288);
            build(m_distances, distances, 30);
            block();
        }
        void dynamic()
        {
            static constexpr uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int literals = static_cast<int>(bits(5)) + 257, distances = static_cast<int>(bits(5)) + 1, codes = static_cast<int>(bits(4)) + 4;
            uint8_t lengths[320] = {};
            for (int i = 0; i < codes; ++i)
                lengths[order[i]] = static_cast<uint8_t>(bits(3));
            build(m_literals, lengths, 19);
            uint8_t all[320] = {};
            for (int i = 0; i < literals + distances;)
            {
                const uint32_t s = symbol(m_literals);
                if (s < 16)
                {
                    all[i++] = static_cast<uint8_t>(s);
                    continue;
                }
                if (s == 16 && i == 0)
                    throw Failure{Problem::Damaged};
                const uint8_t value = s == 16 ? all[i - 1] : 0;
                const int times = static_cast<int>(s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7));
                if (i + times > literals + distances)
                    throw Failure{Problem::Damaged};
                for (int k = 0; k < times; ++k)
                    all[i++] = value;
            }
            build(m_literals, all, literals);
            build(m_distances, all + literals, distances);
            block();
        }
        void block()
        {
            static constexpr uint16_t lengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
            static constexpr uint8_t lengthMore[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
            static constexpr uint16_t backBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
            static constexpr uint8_t backMore[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
            for (;;)
            {
                const uint32_t s = symbol(m_literals);
                if (s < 256)
                {
                    put(static_cast<uint8_t>(s));
                    continue;
                }
                if (s == 256)
                    return;
                if (s > 285)
                    throw Failure{Problem::Damaged};
                const uint32_t length = lengthBase[s - 257] + bits(lengthMore[s - 257]), d = symbol(m_distances);
                if (d > 29)
                    throw Failure{Problem::Damaged};
                const uint32_t back = backBase[d] + bits(backMore[d]);
                if (back > m_total + (m_at - m_written))
                    throw Failure{Problem::Damaged};
                for (uint32_t i = 0; i < length; ++i)
                    put(m_window[m_at - back]);
            }
        }

        const uint8_t *m_in, *m_end;
        Files &m_out;
        std::vector<uint8_t> m_window;
        size_t m_at = 0, m_written = 0;
        uint64_t m_bits = 0, m_total = 0;
        int m_count = 0, m_past = 0;
        Codes m_literals, m_distances;
    };

    // ---- the window while it opens: the game's dark blue, a word and a bar ----

    std::atomic<uint64_t> g_done{0};
    uint64_t g_whole = 1;

    LRESULT CALLBACK onMessage(HWND window, UINT message, WPARAM w, LPARAM l)
    {
        switch (message)
        {
        case WM_TIMER:
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_CLOSE: // (it is gone in a moment)
            return 0;
        case WM_PAINT:
        {
            PAINTSTRUCT paint;
            HDC screen = BeginPaint(window, &paint);
            RECT all;
            GetClientRect(window, &all);
            HDC dc = CreateCompatibleDC(screen);
            HBITMAP picture = CreateCompatibleBitmap(screen, all.right, all.bottom);
            const HGDIOBJ before = SelectObject(dc, picture);
            const auto box = [dc](const RECT &r, COLORREF colour)
            {
                HBRUSH brush = CreateSolidBrush(colour);
                FillRect(dc, &r, brush);
                DeleteObject(brush);
            };
            box(all, RGB(6, 10, 34));
            const int u = all.bottom / 8;
            HFONT font = CreateFontW(-u * 5 / 4, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            const HGDIOBJ old = SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(240, 244, 255));
            RECT text{u, u, all.right - u, u * 5};
            DrawTextW(dc, words(kOpening), -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT bar{u * 2, u * 5, all.right - u * 2, u * 5 + u / 2};
            box(bar, RGB(24, 34, 84));
            bar.right = bar.left + static_cast<LONG>((bar.right - bar.left) * std::min(1.0, static_cast<double>(g_done.load()) / static_cast<double>(g_whole)));
            box(bar, RGB(120, 146, 255));
            BitBlt(screen, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, old);
            DeleteObject(font);
            SelectObject(dc, before);
            DeleteObject(picture);
            DeleteDC(dc);
            EndPaint(window, &paint);
            return 0;
        }
        default: return DefWindowProcW(window, message, w, l);
        }
    }

    HWND openWindow(HINSTANCE instance)
    {
        WNDCLASSW kind{};
        kind.lpfnWndProc = onMessage;
        kind.hInstance = instance;
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        kind.lpszClassName = L"TransformersArmadaSetup";
        RegisterClassW(&kind);
        const int dpi = static_cast<int>(GetDpiForSystem()), w = MulDiv(420, dpi, 96), h = MulDiv(130, dpi, 96);
        HWND window = CreateWindowExW(0, kind.lpszClassName, L"Transformers Armada", WS_POPUP, (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h,
                                      nullptr, nullptr, instance, nullptr);
        SetTimer(window, 1, 50, nullptr);
        return window;
    }

    // ---- the whole ----

    fs::path thisFile()
    {
        std::wstring name(32768, L'\0');
        name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
        return name;
    }

    void unpack(const fs::path &file, const fs::path &folder)
    {
        const HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        LARGE_INTEGER size{};
        const HANDLE map = f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size) ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
        const auto *data = map ? static_cast<const uint8_t *>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0)) : nullptr;
        if (!data)
            throw Failure{Problem::Damaged};
        // (a signature, if it ever has one, is after the tail: looked for in the last 64 KB)
        Tail tail{};
        const uint64_t bytes = static_cast<uint64_t>(size.QuadPart);
        uint64_t at = bytes >= sizeof(Tail) ? bytes - sizeof(Tail) : 0;
        for (const uint64_t least = at > 65536 ? at - 65536 : 0; at > least && std::memcmp(data + at, "TFAPACK1", 8) != 0;)
            --at;
        if (bytes >= sizeof(Tail))
            std::memcpy(&tail, data + at, sizeof(tail));
        if (std::memcmp(tail.mark, "TFAPACK1", 8) != 0 || tail.packed > at)
            throw Failure{Problem::Damaged};
        g_whole = std::max<uint64_t>(tail.whole, 1u);
        ULARGE_INTEGER room{};
        if (GetDiskFreeSpaceExW(folder.c_str(), &room, nullptr, nullptr) && room.QuadPart < tail.whole + (64ull << 20))
            throw Failure{Problem::NoRoom};
        Files files(folder, g_done);
        Inflater(data + (at - tail.packed), static_cast<size_t>(tail.packed), files).run();
        if (files.crc() != tail.crc || files.count() != tail.files || !files.whole())
            throw Failure{Problem::Damaged};
        UnmapViewOfFile(data);
        CloseHandle(map);
        CloseHandle(f);
    }

    // Folders an earlier setup left (the computer went off): this program's own, by their name, and not in use.
    void clean(const fs::path &temporary)
    {
        std::error_code e;
        for (fs::directory_iterator i(temporary, e), last; !e && i != last; i.increment(e))
            if (const std::wstring name = i->path().filename().wstring(); name.rfind(L"Transformers Armada setup ", 0) == 0)
            {
                std::error_code x;
                if (DeleteFileW((i->path() / L"Transformers Armada.exe").c_str()) || !fs::exists(i->path() / L"Transformers Armada.exe", x))
                    fs::remove_all(i->path(), x);
            }
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    makeCrcTable();
    const fs::path file = thisFile();
    std::error_code e;
    const fs::path temporary = fs::temp_directory_path(e);
    clean(temporary);
    const fs::path folder = temporary / (L"Transformers Armada setup " + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(folder, e);
    const bool quiet = GetEnvironmentVariableW(L"PS2X_WINDOW_HIDDEN", nullptr, 0) != 0; // (tests)
    const HWND window = openWindow(instance);
    if (!quiet)
        ShowWindow(window, SW_SHOW);

    std::atomic<Problem> problem{Problem::None};
    std::atomic<bool> ready{false};
    std::thread work([&]
    {
        try
        {
            unpack(file, folder);
        }
        catch (const Failure &f)
        {
            problem = f.what;
        }
        catch (const std::exception &)
        {
            problem = Problem::CannotWrite;
        }
        ready = true;
    });
    for (MSG message; !ready;)
    {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    work.join();

    DWORD code = 1;
    if (problem == Problem::None)
    {
        SetEnvironmentVariableW(L"TF_SETUP_FROM", file.parent_path().c_str());
        const fs::path program = folder / L"Transformers Armada.exe";
        std::wstring line = L"\"" + program.wstring() + L"\"";
        STARTUPINFOW start{};
        start.cb = sizeof(start);
        PROCESS_INFORMATION child{};
        if (CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &start, &child))
        {
            AllowSetForegroundWindow(child.dwProcessId);
            WaitForInputIdle(child.hProcess, 8000);
            DestroyWindow(window);
            CloseHandle(child.hThread);
            WaitForSingleObject(child.hProcess, INFINITE);
            GetExitCodeProcess(child.hProcess, &code);
            CloseHandle(child.hProcess);
        }
        else
            problem = Problem::CannotStart;
    }
    if (problem != Problem::None && !quiet)
        MessageBoxW(nullptr, said(problem), L"Transformers Armada", MB_OK | MB_ICONERROR);
    for (int i = 0; i < 20; ++i) // (an antivirus may still be reading them)
    {
        fs::remove_all(folder, e);
        if (!fs::exists(folder, e))
            break;
        Sleep(250);
    }
    return problem == Problem::None ? static_cast<int>(code) : 10 + static_cast<int>(problem.load());
}
