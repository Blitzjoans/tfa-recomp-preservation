// The game's printed manual, read from the main menu (game_manual.h has the long form).
//
// A page is read and resized on a thread of its own, to the exact pixels it covers (sharp at every window size, no mip levels),
// and shown through a texture of ImGui's own kind, as the F1 menu's logo is (menu_logo.cpp).

#include "game_manual.h"

#if defined(PS2X_ENABLE_DEBUG_UI)

#include "imgui.h"
#include "imgui_internal.h"
#include "language.h"
#include "menu_style.h"
#include "menu_text.h"
#include "mod_menu.h"
#include "ps2_runtime.h"
#include "raylib.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace game_manual
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr int kSide = 2048; // the texture's (a page drawn larger is stretched)

        std::atomic<bool> g_open{false}, g_leave{false};

        // ---- The pages on the disc ----
        struct Book
        {
            std::string name;          // the folder's (empty: the pages alone in MANUAL)
            std::vector<fs::path> pages;
        };

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        bool isPicture(const fs::path &p)
        {
            const std::string e = lower(p.extension().string());
            return e == ".jpg" || e == ".jpeg" || e == ".png";
        }

        // "page 2" before "page 10".
        bool before(const fs::path &a, const fs::path &b)
        {
            const std::string x = lower(a.filename().string()), y = lower(b.filename().string());
            const auto digit = [](char c) { return c >= '0' && c <= '9'; };
            for (size_t i = 0, j = 0; i < x.size() && j < y.size();)
            {
                if (digit(x[i]) && digit(y[j]))
                {
                    uint64_t n = 0, m = 0;
                    for (; i < x.size() && digit(x[i]); ++i)
                        n = n * 10u + static_cast<uint64_t>(x[i] - '0');
                    for (; j < y.size() && digit(y[j]); ++j)
                        m = m * 10u + static_cast<uint64_t>(y[j] - '0');
                    if (n != m)
                        return n < m;
                }
                else if (x[i] != y[j])
                    return x[i] < y[j];
                else
                    ++i, ++j;
            }
            return x.size() < y.size();
        }

        // (the names' case is a copying program's: the folder is read rather than one spelling asked for)
        fs::path folder()
        {
            const fs::path root = PS2Runtime::getIoPaths().cdRoot;
            std::error_code e, f;
            for (fs::directory_iterator i(root, e), end; !e && i != end; i.increment(e))
                if (lower(i->path().filename().string()) == "manual" && i->is_directory(f))
                    return i->path();
            return {};
        }

        Book bookIn(const fs::path &where, std::string name)
        {
            Book b{std::move(name), {}};
            std::error_code e, f;
            for (fs::directory_iterator i(where, e), end; !e && i != end; i.increment(e))
                if (isPicture(i->path()) && i->is_regular_file(f))
                    b.pages.push_back(i->path());
            std::sort(b.pages.begin(), b.pages.end(), before);
            return b;
        }

        std::vector<Book> books()
        {
            std::vector<Book> all;
            const fs::path where = folder();
            if (where.empty())
                return all;
            if (Book alone = bookIn(where, ""); !alone.pages.empty())
                all.push_back(std::move(alone));
            std::error_code e, f;
            for (fs::directory_iterator i(where, e), end; !e && i != end; i.increment(e))
                if (i->is_directory(f))
                    if (Book b = bookIn(i->path(), i->path().filename().string()); !b.pages.empty())
                        all.push_back(std::move(b));
            std::sort(all.begin(), all.end(), [](const Book &a, const Book &b) { return lower(a.name) < lower(b.name); });
            return all;
        }

        // The console's number of the language a folder's name stands for (language.h; 0: none of the game's).
        struct Named
        {
            uint32_t number;
            const char *code, *english, *own;
        };
        constexpr Named kNamed[] = {{1u, "en", "english", "English"}, {2u, "fr", "french", "Français"}, {3u, "es", "spanish", "Español"},
                                    {4u, "de", "german", "Deutsch"}, {5u, "it", "italian", "Italiano"}};
        const Named *named(const std::string &folderName)
        {
            const std::string s = lower(folderName);
            for (const Named &n : kNamed)
                if (s == n.code || s == n.english)
                    return &n;
            return nullptr;
        }

        // ---- The reader: a page's file into the pixels it is drawn with ----
        struct Wanted
        {
            fs::path file;
            float boxWidth = 0.0f, boxHeight = 0.0f;
            bool zoomed = false;
            bool operator==(const Wanted &o) const
            {
                return file == o.file && boxWidth == o.boxWidth && boxHeight == o.boxHeight && zoomed == o.zoomed;
            }
        };
        struct Made
        {
            Wanted of;
            bool good = false;
            int width = 0, height = 0;             // the pixels'
            float shownWidth = 0.0f, shownHeight = 0.0f; // on the screen
            std::vector<uint8_t> pixels;
        };
        struct Reader
        {
            std::mutex mutex;
            std::condition_variable wake;
            bool running = false, asked = false, ready = false;
            Wanted next;
            Made made;
        };
        Reader &reader()
        {
            static Reader &r = *new Reader; // (its thread lives until the program ends)
            return r;
        }

        void make(const Wanted &w, Image &source, Made &out)
        {
            out.of = w;
            const float fit = std::min(w.boxWidth / static_cast<float>(source.width), w.boxHeight / static_cast<float>(source.height));
            float scale = fit;
            if (w.zoomed) // (as wide as the screen, or two and a half times the whole page)
                scale *= std::clamp(w.boxWidth * 0.96f / (fit * static_cast<float>(source.width)), 2.0f, 2.5f);
            out.shownWidth = std::floor(source.width * scale + 0.5f);
            out.shownHeight = std::floor(source.height * scale + 0.5f);
            // (never larger than the file's own pixels: what is left to enlarge is the screen's to do)
            const float down = std::min({1.0f, kSide / std::max(out.shownWidth, out.shownHeight), 1.0f / scale});
            out.width = std::clamp(static_cast<int>(out.shownWidth * down + 0.5f), 1, kSide);
            out.height = std::clamp(static_cast<int>(out.shownHeight * down + 0.5f), 1, kSide);
            Image small = ImageCopy(source);
            if (!small.data)
                return;
            if (out.width != small.width || out.height != small.height)
                ImageResize(&small, out.width, out.height);
            if (small.data && small.width == out.width && small.height == out.height)
            {
                const uint8_t *p = static_cast<const uint8_t *>(small.data);
                out.pixels.assign(p, p + static_cast<size_t>(out.width) * out.height * 4u);
                out.good = true;
            }
            UnloadImage(small);
        }

        void readerLoop()
        {
            Reader &r = reader();
            Image source{}; // the last file's pixels (its zoom needs no second reading)
            fs::path of;
            for (;;)
            {
                Wanted w;
                {
                    std::unique_lock<std::mutex> lock(r.mutex);
                    r.wake.wait_for(lock, std::chrono::seconds(20), [&] { return r.asked; });
                    if (!r.asked)
                    {
                        if (source.data) // (nobody is reading it: its memory given back)
                            UnloadImage(source);
                        source = Image{};
                        of.clear();
                        r.wake.wait(lock, [&] { return r.asked; });
                    }
                    w = r.next;
                    r.asked = false;
                }
                if (of != w.file)
                {
                    if (source.data)
                        UnloadImage(source);
                    source = Image{};
                    of = w.file;
                    // (read here: raylib's own file reading takes the name in the system's old character set)
                    std::ifstream f(w.file, std::ios::binary);
                    const std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                    if (!bytes.empty())
                    {
                        const bool png = lower(w.file.extension().string()) == ".png";
                        source = LoadImageFromMemory(png ? ".png" : ".jpg", reinterpret_cast<const unsigned char *>(bytes.data()),
                                                     static_cast<int>(bytes.size()));
                        if (source.data)
                            ImageFormat(&source, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                    }
                    if (!source.data)
                        std::fprintf(stderr, "[manual] a page could not be read: %s\n", w.file.filename().string().c_str());
                }
                Made m;
                m.of = w;
                if (source.data)
                    make(w, source, m);
                std::lock_guard<std::mutex> lock(r.mutex);
                r.made = std::move(m);
                r.ready = true;
            }
        }

        void ask(const Wanted &w)
        {
            Reader &r = reader();
            {
                std::lock_guard<std::mutex> lock(r.mutex);
                if (!r.running)
                {
                    r.running = true;
                    std::thread(readerLoop).detach();
                }
                r.next = w;
                r.asked = true;
            }
            r.wake.notify_one();
        }

        // ---- What is shown ----
        struct Shown
        {
            std::vector<Book> books;
            size_t book = 0, page = 0;
            bool zoomed = false;
            bool begun = false; // the list of pages is this opening's
            bool armed = false; // the press that opened it has been let go
            Wanted wanted;
            float x = 0.5f, y = 0.0f; // the part seen of a page larger than the screen (0 its left or top edge, 1 the other)
            bool pressing = false, dragged = false;
            float fromX = 0.0f, fromY = 0.0f;
        };
        Shown g_shown;
        ImTextureData *g_texture = nullptr;
        Made g_drawn; // (the pixels left in the texture; its vector is empty)

        // The page the reader has finished, into the texture (one still on its way to the graphics is waited for).
        void takeMade()
        {
            Reader &r = reader();
            if (g_texture && g_texture->Status != ImTextureStatus_OK)
                return;
            Made m;
            {
                std::lock_guard<std::mutex> lock(r.mutex);
                if (!r.ready)
                    return;
                m = std::move(r.made);
                r.ready = false;
            }
            if (!(m.of == g_shown.wanted))
                return; // (turned over since: the next one is being made)
            if (m.good)
            {
                const bool fresh = !g_texture;
                if (fresh)
                {
                    g_texture = IM_NEW(ImTextureData)();
                    g_texture->Create(ImTextureFormat_RGBA32, kSide, kSide);
                    g_texture->UniqueID = 0x10000001; // (menu_logo.cpp's, and one)
                    g_texture->UseColors = true;
                }
                uint8_t *to = static_cast<uint8_t *>(g_texture->GetPixels());
                const size_t pitch = static_cast<size_t>(g_texture->GetPitch()), row = static_cast<size_t>(m.width) * 4u;
                for (int y = 0; y < m.height; ++y)
                    std::memcpy(to + static_cast<size_t>(y) * pitch, m.pixels.data() + static_cast<size_t>(y) * row, row);
                // (one pixel more of the edges, for the filter of a stretched page)
                if (m.width < kSide)
                    for (int y = 0; y < m.height; ++y)
                        std::memcpy(to + static_cast<size_t>(y) * pitch + row, to + static_cast<size_t>(y) * pitch + row - 4u, 4u);
                if (m.height < kSide)
                    std::memcpy(to + static_cast<size_t>(m.height) * pitch, to + static_cast<size_t>(m.height - 1) * pitch,
                                row + (m.width < kSide ? 4u : 0u));
                ImTextureRect all{};
                all.w = all.h = static_cast<unsigned short>(kSide);
                g_texture->UsedRect = g_texture->UpdateRect = all;
                if (fresh)
                {
                    g_texture->SetStatus(ImTextureStatus_WantCreate);
                    ImGui::RegisterUserTexture(g_texture);
                }
                else
                {
                    g_texture->Updates.resize(0);
                    g_texture->Updates.push_back(all);
                    g_texture->SetStatus(ImTextureStatus_WantUpdates);
                }
            }
            m.pixels = {};
            g_drawn = std::move(m);
        }

        void begin()
        {
            g_shown = Shown{};
            g_drawn = Made{};
            g_shown.begun = true;
            g_shown.books = books();
            const auto choose = [](uint32_t number)
            {
                for (size_t i = 0; i < g_shown.books.size(); ++i)
                    if (const Named *n = named(g_shown.books[i].name); n && n->number == number)
                    {
                        g_shown.book = i;
                        return true;
                    }
                return false;
            };
            if (!choose(language::current()))
                choose(1u);
            for (const Book &b : g_shown.books)
                std::fprintf(stderr, "[manual] %s: %zu pages\n", b.name.empty() ? "(no language)" : b.name.c_str(), b.pages.size());
        }

        void close()
        {
            g_shown = Shown{};
            g_drawn = Made{};
            g_open.store(false);
            std::fprintf(stderr, "[manual] closed\n");
        }

        void turn(int by)
        {
            const size_t count = g_shown.books[g_shown.book].pages.size();
            if (by < 0 ? g_shown.page == 0u : g_shown.page + 1u >= count)
                return;
            g_shown.page = by < 0 ? g_shown.page - 1u : g_shown.page + 1u;
            g_shown.x = by < 0 ? 1.0f : 0.0f; // (a page wider than the screen: read on from the side it was turned at)
            g_shown.y = 0.0f;
        }
    }

    bool available()
    {
        static bool there = false;
        static std::chrono::steady_clock::time_point next{};
        const auto now = std::chrono::steady_clock::now();
        if (now >= next)
        {
            next = now + std::chrono::seconds(2);
            const bool was = there;
            there = !books().empty();
            if (there != was)
                std::fprintf(stderr, "[manual] its pages %s: the main menu's row is %s\n", there ? "are there" : "are gone", there ? "on" : "off");
        }
        return there;
    }

    void open() { g_open.store(true); }
    void leave() { g_leave.store(g_open.load()); }
    bool isOpen() { return g_open.load(std::memory_order_relaxed); }

    bool draw(const Input &in, bool takes)
    {
        if (!ImGui::GetCurrentContext())
            return true;
        if (!g_shown.begun)
            begin();
        Shown &s = g_shown;
        if (s.books.empty())
        {
            close();
            return false;
        }
        const ImGuiIO &io = ImGui::GetIO();
        const float width = io.DisplaySize.x, height = io.DisplaySize.y;
        if (width < 16.0f || height < 16.0f)
            return true;
        const float line = std::max(14.0f, std::floor(height / 34.0f)), foot = std::floor(line * 1.8f);

        // ---- The input: the controller's, the keyboard's, the mouse's or a finger's ----
        const auto key = [](int k) { return mod_menu::takePictureKeyPresses(k) > 0; };
        bool left = key(KEY_LEFT), right = key(KEY_RIGHT), up = key(KEY_UP), down = key(KEY_DOWN);
        const bool keyBack = key(KEY_ESCAPE) || key(KEY_BACKSPACE), keyZoom = key(KEY_ENTER) || key(KEY_SPACE);
        const bool pageUp = key(KEY_PAGE_UP), pageDown = key(KEY_PAGE_DOWN);
        const float wheel = mod_menu::pictureWheel();
        bool zoom = false, leave = g_leave.exchange(false);
        if (!s.armed)
            s.armed = takes && !in.any && !io.MouseDown[0];
        else if (takes)
        {
            left |= in.left, right |= in.right, up |= in.up, down |= in.down;
            zoom = in.confirm || keyZoom;
            leave = leave || in.back || keyBack;
            const float overX = std::max(0.0f, g_drawn.shownWidth - width), overY = std::max(0.0f, g_drawn.shownHeight - (height - foot));
            // A page larger than the screen moves with the directions held; at its edge a new press to the side turns it over.
            const float step = height * 1.1f * std::min(io.DeltaTime, 0.1f);
            const bool atLeft = overX <= 0.0f || s.x <= 0.0f, atRight = overX <= 0.0f || s.x >= 1.0f;
            if ((left && atLeft) || pageUp)
                turn(-1);
            else if ((right && atRight) || pageDown)
                turn(1);
            else if (overX > 0.0f)
            {
                const float by = (in.heldRight || IsKeyDown(KEY_RIGHT) ? step : 0.0f) - (in.heldLeft || IsKeyDown(KEY_LEFT) ? step : 0.0f);
                s.x = std::clamp(s.x + by / overX, 0.0f, 1.0f);
            }
            if (overY > 0.0f)
            {
                const float by = (in.heldDown || IsKeyDown(KEY_DOWN) ? step : 0.0f) - (in.heldUp || IsKeyDown(KEY_UP) ? step : 0.0f) - wheel * height * 0.12f;
                s.y = std::clamp(s.y + by / overY, 0.0f, 1.0f);
            }
            else if (s.books.size() > 1u && (up || down))
            {
                s.book = (s.book + (down ? 1u : s.books.size() - 1u)) % s.books.size();
                s.page = std::min(s.page, s.books[s.book].pages.size() - 1u); // (the same page of the other one)
            }
            else if (wheel != 0.0f)
                turn(wheel > 0.0f ? -1 : 1);
            // The mouse or a finger: dragged, a large page moves and a whole one is turned over; a click at a side turns it, in
            // the middle makes it larger, at the top right corner closes it.
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                s.pressing = true;
                s.dragged = false;
                s.fromX = io.MousePos.x;
                s.fromY = io.MousePos.y;
            }
            if (s.pressing)
            {
                const float dx = io.MousePos.x - s.fromX, dy = io.MousePos.y - s.fromY;
                if (std::fabs(dx) > height * 0.03f || std::fabs(dy) > height * 0.03f)
                    s.dragged = true;
                if (s.dragged && io.MouseDown[0])
                {
                    if (overX > 0.0f)
                        s.x = std::clamp(s.x - io.MouseDelta.x / overX, 0.0f, 1.0f);
                    if (overY > 0.0f)
                        s.y = std::clamp(s.y - io.MouseDelta.y / overY, 0.0f, 1.0f);
                }
                if (!io.MouseDown[0])
                {
                    s.pressing = false;
                    if (s.dragged)
                    {
                        if (overX <= 0.0f && std::fabs(dx) > width * 0.06f && std::fabs(dx) > std::fabs(dy))
                            turn(dx > 0.0f ? -1 : 1);
                    }
                    else if (s.fromX > width - foot * 1.6f && s.fromY < foot * 1.6f)
                        leave = true;
                    else if (s.fromX < width * 0.25f)
                        turn(-1);
                    else if (s.fromX > width * 0.75f)
                        turn(1);
                    else
                        zoom = true;
                }
            }
        }
        if (leave)
        {
            close();
            return false;
        }
        if (zoom)
        {
            s.zoomed = !s.zoomed;
            s.x = 0.5f;
            s.y = 0.0f;
        }

        // ---- The page ----
        const Book &book = s.books[s.book];
        const Wanted want{book.pages[s.page], width, height - foot, s.zoomed};
        if (!(want == s.wanted))
        {
            s.wanted = want;
            ask(want);
        }
        takeMade();
        ImDrawList *list = ImGui::GetBackgroundDrawList();
        list->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(width, height), IM_COL32(8, 9, 14, 255));
        const bool showing = g_drawn.good && g_texture;
        if (showing)
        {
            const float overX = g_drawn.shownWidth - width, overY = g_drawn.shownHeight - (height - foot);
            const float px = std::floor(overX > 0.0f ? -overX * s.x : -overX * 0.5f), py = std::floor(overY > 0.0f ? -overY * s.y : -overY * 0.5f);
            list->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(width, height - foot));
            list->AddImage(g_texture->GetTexRef(), ImVec2(px, py), ImVec2(px + g_drawn.shownWidth, py + g_drawn.shownHeight), ImVec2(0.0f, 0.0f),
                           ImVec2(static_cast<float>(g_drawn.width) / kSide, static_cast<float>(g_drawn.height) / kSide));
            list->PopClipRect();
        }

        // ---- The line below: where one is, and the buttons ----
        ImFont *font = menu_style::fonts().text ? menu_style::fonts().text : ImGui::GetFont();
        char where[96];
        const Named *n = named(book.name);
        const char *language = n ? n->own : book.name.c_str();
        std::snprintf(where, sizeof(where), "%zu / %zu%s%s", s.page + 1u, book.pages.size(), *language ? "     " : "", language);
        std::string hint = menu_text::t(in.hint);
        if (s.books.size() > 1u && !s.zoomed)
            hint = std::string(menu_text::t("UP / DOWN  LANGUAGE")) + "     " + hint;
        // (smaller letters when the two do not fit side by side: a 4:3 picture, a long language)
        const float whereWidth = font->CalcTextSizeA(line, FLT_MAX, 0.0f, where).x, hintWidth = font->CalcTextSizeA(line, FLT_MAX, 0.0f, hint.c_str()).x;
        const float fits = std::min(1.0f, (width - line * 4.0f) / (whereWidth + hintWidth)), letters = std::floor(line * fits);
        const float textTop = std::floor(height - foot + (foot - letters) * 0.5f);
        list->AddText(font, letters, ImVec2(line, textTop), IM_COL32(230, 235, 245, 255), where);
        const float hintAt = width - line - font->CalcTextSizeA(letters, FLT_MAX, 0.0f, hint.c_str()).x;
        list->AddText(font, letters, ImVec2(std::floor(hintAt), textTop), IM_COL32(150, 160, 180, 255), hint.c_str());
        // The corner that closes it.
        const float r = foot * 0.24f, cx = width - foot * 0.8f, cy = foot * 0.8f, thick = std::max(2.0f, foot * 0.07f);
        list->AddCircleFilled(ImVec2(cx, cy), foot * 0.5f, IM_COL32(20, 24, 34, 200));
        list->AddLine(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), IM_COL32(230, 235, 245, 255), thick);
        list->AddLine(ImVec2(cx - r, cy + r), ImVec2(cx + r, cy - r), IM_COL32(230, 235, 245, 255), thick);
        return true;
    }
}

#else

namespace game_manual
{
    bool available() { return false; }
    void open() {}
    bool isOpen() { return false; }
    void leave() {}
    bool draw(const Input &, bool) { return true; }
}

#endif
