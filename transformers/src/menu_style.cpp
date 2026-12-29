// The menu's look (menu_style.h).

#include "menu_style.h"
#include "menu_text.h"

#include "deck.h"

#include "imgui.h"
#include "imgui_internal.h" // (the finger: the window under it, and a widget let go of)
#include "raylib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

#if defined(__ANDROID__)
float androidDensity(); // (android_main.cpp)
#endif

namespace menu_style
{
    namespace
    {
        Fonts g_fonts;
        bool g_prepared = false;
        std::string g_help;

        constexpr ImU32 kRed = IM_COL32(214, 32, 47, 255);
        constexpr ImU32 kRedDark = IM_COL32(110, 14, 24, 255);
        constexpr ImU32 kBlue = IM_COL32(54, 209, 255, 255);
        constexpr ImU32 kBlueDim = IM_COL32(54, 209, 255, 70);
        constexpr ImU32 kAmber = IM_COL32(255, 181, 71, 255);
        constexpr ImU32 kText = IM_COL32(232, 236, 242, 255);
        constexpr ImU32 kDim = IM_COL32(138, 148, 166, 255);
        constexpr ImU32 kPanel = IM_COL32(18, 22, 29, 240);
        constexpr ImU32 kPanelLift = IM_COL32(30, 37, 48, 255);
        constexpr ImU32 kLine = IM_COL32(48, 58, 72, 255);

        ImVec4 v(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

        // (TODO 212) The controller's focus over a page (navBegin .. navEnd).
        struct Nav
        {
            bool inPage = false;
            NavInput in;
            // The widgets, each by its own name: a row stays the focused one when another comes or goes above it (the "reset the
            // changed settings" button comes with the first change: counted by their places, Left and Right went on in the row above).
            std::vector<ImGuiID> now;    // drawn so far this frame
            std::vector<ImGuiID> before; // ... and the frame before
            ImGuiID focus = 0u;          // (0: the page's first)
            int place = 0;               // ... its place in `before`
            bool scroll = false;    // bring the focused widget into view
            bool hold = false;      // a row held: Left / Right step it
            ImGuiID holdId = 0u;
            int holdValue = 0;
            bool backTaken = false;
            bool focusNext = false; // navFocusNext
            ImGuiID returnFocus = 0u; // where Circle takes the focus back to
            bool rowAsks = false;   // nextRowAsks
        } g_nav;

        bool navThere(const std::vector<ImGuiID> &list, ImGuiID id) { return std::find(list.begin(), list.end(), id) != list.end(); }

        // The widget being drawn, by its name in the page (a second one of the same name gets another), and whether it has the focus.
        ImGuiID navItem(ImGuiID name)
        {
            ImGuiID id = name ? name : 1u;
            while (navThere(g_nav.now, id))
                id = id * 16777619u + 1u;
            g_nav.now.push_back(id);
            if (g_nav.inPage && g_nav.focus == 0u)
                g_nav.focus = id;
            if (g_nav.inPage && g_nav.focusNext)
            {
                g_nav.focusNext = false;
                if (g_nav.focus != id)
                {
                    g_nav.returnFocus = g_nav.focus;
                    g_nav.focus = id;
                }
            }
            return id;
        }

        bool navFocused(ImGuiID id) { return g_nav.inPage && id == g_nav.focus; }

        // Cross for the focused widget: taken once.
        bool navTakeConfirm()
        {
            if (!g_nav.in.confirm)
                return false;
            g_nav.in.confirm = false;
            return true;
        }

        // The focused widget's frame (and the page scrolled to it).
        void navMark(ImDrawList *dl, const ImVec2 &a, const ImVec2 &b, bool held)
        {
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), held ? kAmber : kBlue, 3.0f, 0, 2.0f);
            if (g_nav.scroll)
            {
                g_nav.scroll = false;
                // (only when it is out of the page's view: then to its middle)
                const ImVec2 at = ImGui::GetWindowPos();
                const float top = at.y, bottom = at.y + ImGui::GetWindowHeight();
                if (a.y < top || b.y > bottom)
                    ImGui::SetScrollFromPosY((a.y + b.y) * 0.5f - at.y, 0.5f);
            }
        }

        fs::path findFont(const char *name)
        {
            std::error_code e;
            for (const fs::path &dir : {fs::current_path(e) / "fonts", fs::path(GetApplicationDirectory()) / "fonts"})
                if (fs::exists(dir / name, e))
                    return dir / name;
            if (std::strcmp(name, "Bahnschrift.ttf") == 0 && fs::exists("C:/Windows/Fonts/bahnschrift.ttf", e))
                return "C:/Windows/Fonts/bahnschrift.ttf";
#if defined(_WIN32)
            // (Proton has no Bahnschrift: its own Arial, not ImGui's small pixel font scaled up)
            if (std::strcmp(name, "Bahnschrift.ttf") == 0 && deck::possible())
                for (const char *file : {"C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/verdana.ttf", "C:/Windows/Fonts/tahoma.ttf"})
                    if (fs::exists(file, e))
                        return file;
#endif
#if defined(__ANDROID__)
            for (const char *file : {"/system/fonts/Roboto-Regular.ttf", "/system/fonts/RobotoStatic-Regular.ttf", "/system/fonts/NotoSans-Regular.ttf"})
                if (std::strcmp(name, "Bahnschrift.ttf") == 0 && fs::exists(file, e))
                    return file;
#elif defined(__linux__)
            // The system's own sans (SteamOS / Arch, Debian / Ubuntu, Fedora paths) in place of the Windows fonts: else
            // ImGui's built-in pixel font is scaled up, blocky.
            const bool bold = std::strcmp(name, "Bahnschrift.ttf") != 0;
            for (const char *dir : {"/usr/share/fonts/noto/", "/usr/share/fonts/truetype/noto/", "/usr/share/fonts/google-noto/"})
                if (const fs::path p = fs::path(dir) / (bold ? "NotoSans-Bold.ttf" : "NotoSans-Regular.ttf"); fs::exists(p, e))
                    return p;
            for (const char *dir : {"/usr/share/fonts/TTF/", "/usr/share/fonts/truetype/dejavu/", "/usr/share/fonts/dejavu-sans-fonts/"})
                if (const fs::path p = fs::path(dir) / (bold ? "DejaVuSans-Bold.ttf" : "DejaVuSans.ttf"); fs::exists(p, e))
                    return p;
#endif
            return {};
        }

        ImFont *load(const char *name)
        {
            const fs::path file = findFont(name);
            if (file.empty())
                return nullptr;
            ImFont *font = ImGui::GetIO().Fonts->AddFontFromFileTTF(file.string().c_str(), 20.0f);
            if (font)
                std::fprintf(stderr, "[menu] font %s\n", file.string().c_str());
            return font;
        }

        // A box with its top-left and bottom-right corners cut off: the panels' and tabs' shape.
        void chamfered(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, ImU32 fill)
        {
            const ImVec2 points[6] = {{a.x + cut, a.y}, {b.x, a.y}, {b.x, b.y - cut}, {b.x - cut, b.y}, {a.x, b.y}, {a.x, a.y + cut}};
            dl->AddConvexPolyFilled(points, 6, fill);
        }

        void arrow(ImDrawList *dl, ImVec2 centre, float size, bool left, ImU32 col)
        {
            const float h = size * 0.5f;
            if (left)
                dl->AddTriangleFilled({centre.x - h * 0.6f, centre.y}, {centre.x + h * 0.5f, centre.y - h}, {centre.x + h * 0.5f, centre.y + h}, col);
            else
                dl->AddTriangleFilled({centre.x + h * 0.6f, centre.y}, {centre.x - h * 0.5f, centre.y - h}, {centre.x - h * 0.5f, centre.y + h}, col);
        }

        std::string upper(std::string s)
        {
            for (size_t i = 0; i < s.size(); ++i)
            {
                const unsigned char c = static_cast<unsigned char>(s[i]);
                if (c < 0x80u)
                    s[i] = static_cast<char>(std::toupper(c));
                else if (c == 0xC3u && i + 1u < s.size()) // (Latin-1's accented letters in UTF-8; not the sharp s, the division sign or y with dots)
                {
                    const unsigned char d = static_cast<unsigned char>(s[++i]);
                    if (d >= 0xA0u && d <= 0xBEu && d != 0xB7u)
                        s[i] = static_cast<char>(d - 0x20u);
                }
            }
            return s;
        }
    }

    void prepare()
    {
        if (g_prepared || !ImGui::GetCurrentContext())
            return;
        g_prepared = true;
        g_fonts.text = load("Bahnschrift.ttf");
        g_fonts.heading = load("Nulshock Bd.otf");
        g_fonts.title = load("Transformers Movie.ttf");
        ImFont *fallback = ImGui::GetIO().Fonts->Fonts.empty() ? nullptr : ImGui::GetIO().Fonts->Fonts[0];
        if (!g_fonts.text)
            g_fonts.text = fallback;
        if (!g_fonts.heading)
            g_fonts.heading = g_fonts.text;
        if (!g_fonts.title)
            g_fonts.title = g_fonts.heading;
    }

    const Fonts &fonts() { return g_fonts; }

    bool touch()
    {
        static const bool is = [] {
            if (const char *e = std::getenv("TF_TOUCH"); e && *e)
                return *e == '1';
#if defined(__ANDROID__)
            return true;
#else
            return false;
#endif
        }();
        return is;
    }

    namespace
    {
        std::atomic<float> g_textScale{1.0f};

        // A phone's text: 17 to 21 of Android's density-independent pixels (its own menus' text is 16), more on a larger screen -
        // not a share of the screen's lines: 1080 lines of a phone are 7 cm tall.
        float touchTextSize()
        {
            static float density = 0.0f;
            static double next = 0.0;
            if (const double now = GetTime(); density <= 0.0f || now >= next)
            {
                next = now + 1.0; // (a foldable phone's screens may differ)
                const char *test = std::getenv("TF_TOUCH_DENSITY");
                density = test && *test ? static_cast<float>(std::atof(test)) : 0.0f;
#if defined(__ANDROID__)
                if (density <= 0.0f)
                    density = androidDensity();
#endif
                density = density <= 0.0f ? 2.6f : std::clamp(density, 1.0f, 6.0f);
            }
            const float h = static_cast<float>(GetScreenHeight()), least = std::min(h, static_cast<float>(GetScreenWidth()));
            return std::clamp(density * std::clamp(least / density / 44.0f, 17.0f, 21.0f) * g_textScale.load(std::memory_order_relaxed), 15.0f,
                              std::max(15.0f, h / 17.0f));
        }
    }
    void setTextScale(float share) { g_textScale.store(std::clamp(share, 0.5f, 2.0f), std::memory_order_relaxed); }

#if defined(__linux__)
    namespace
    {
        // A handheld PC (the BIOS's chassis type: 8 portable - the Steam Deck, 11 hand held, 30 tablet, 32 detachable):
        // a 7-inch screen, the text a third larger.
        float handheldScale()
        {
            static const float scale = []
            {
                std::ifstream in("/sys/class/dmi/id/chassis_type");
                int type = 0;
                in >> type;
                return type == 8 || type == 11 || type == 30 || type == 32 ? 1.35f : 1.0f;
            }();
            return scale;
        }
    }
    float textSize()
    {
        return touch() ? touchTextSize()
                       : std::clamp(static_cast<float>(GetScreenHeight()) / 42.0f * handheldScale(), 15.0f, 40.0f) * g_textScale.load(std::memory_order_relaxed);
    }
#else
    // (the Steam Deck's own screen, the Windows build through Proton: the same larger text as Linux's above)
    float textSize()
    {
        return touch() ? touchTextSize()
                       : std::clamp(static_cast<float>(GetScreenHeight()) / 42.0f * (deck::handheld() ? 1.35f : 1.0f), 15.0f, 40.0f) * g_textScale.load(std::memory_order_relaxed);
    }
#endif

    // ---- a finger (menu_style.h) ----
    namespace
    {
        struct Touch
        {
            ImGuiID owner = 0u, gliding = 0u; // (the window the finger went down in; the one still moving after it)
            bool scrolling = false, across = false;
            ImVec2 from{0.0f, 0.0f};
            float scroll = 0.0f, speed = 0.0f;
        };
        Touch g_touch;
    }

    void touchScroll()
    {
        if (!touch())
            return;
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        const ImGuiIO &io = ImGui::GetIO();
        const float size = textSize(), slack = size * 0.45f, most = ImGui::GetScrollMaxY(), dt = std::clamp(io.DeltaTime, 0.001f, 0.1f);
        if (io.MouseClicked[0])
        {
            const bool caught = g_touch.gliding == window->ID && std::fabs(g_touch.speed) > size * 3.0f;
            if (g_touch.gliding == window->ID)
                g_touch.gliding = 0u;
            if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                ImGui::GetActiveID() != ImGui::GetWindowScrollbarID(window, ImGuiAxis_Y))
            {
                g_touch.owner = window->ID;
                g_touch.scrolling = caught; // (the touch that stops a page gliding presses nothing)
                g_touch.across = false;
                g_touch.from = io.MousePos;
                g_touch.scroll = ImGui::GetScrollY();
                g_touch.speed = 0.0f;
                if (caught)
                    ImGui::ClearActiveID();
            }
        }
        if (g_touch.owner == window->ID)
        {
            if (io.MouseDown[0])
            {
                const float dx = io.MousePos.x - g_touch.from.x, dy = io.MousePos.y - g_touch.from.y;
                if (!g_touch.scrolling && !g_touch.across)
                {
                    if (std::fabs(dy) > slack && std::fabs(dy) >= std::fabs(dx) && most > 0.0f)
                    {
                        g_touch.scrolling = true;
                        g_touch.from.y = io.MousePos.y; // (no jump by what told a drag from a tap)
                    }
                    else if (std::fabs(dx) > slack)
                        g_touch.across = true;
                }
                if (g_touch.scrolling)
                {
                    ImGui::ClearActiveID();
                    const float to = std::clamp(g_touch.scroll - (io.MousePos.y - g_touch.from.y), 0.0f, most);
                    g_touch.speed += (-io.MouseDelta.y / dt - g_touch.speed) * std::min(1.0f, dt * 18.0f);
                    ImGui::SetScrollY(to);
                }
            }
            else
            {
                g_touch.gliding = g_touch.scrolling && std::fabs(g_touch.speed) > size * 3.0f ? window->ID : 0u;
                g_touch.owner = 0u;
                g_touch.scrolling = g_touch.across = false;
            }
        }
        if (g_touch.gliding == window->ID)
        {
            const float to = ImGui::GetScrollY() + g_touch.speed * dt;
            ImGui::SetScrollY(std::clamp(to, 0.0f, most));
            g_touch.speed *= std::exp(-3.2f * dt);
            if (std::fabs(g_touch.speed) < size || to <= 0.0f || to >= most)
                g_touch.gliding = 0u;
        }
        // (more above or below: an arrow at that edge)
        const ImVec2 at = ImGui::GetWindowPos();
        const float w = ImGui::GetWindowWidth(), h = ImGui::GetWindowHeight();
        const auto more = [&](float y, bool down)
        {
            const ImVec2 c(at.x + w * 0.5f, y);
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(c.x - size * 1.1f, c.y - size * 0.42f), ImVec2(c.x + size * 1.1f, c.y + size * 0.42f), IM_COL32(10, 14, 20, 225), size * 0.42f);
            const float a = size * 0.34f, b = down ? size * 0.2f : -size * 0.2f;
            dl->AddTriangleFilled(ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y - b), ImVec2(c.x, c.y + b), kBlue);
        };
        if (most > size && ImGui::GetScrollY() < most - size * 0.5f)
            more(at.y + h - size * 0.5f, true);
        if (most > size && ImGui::GetScrollY() > size * 0.5f)
            more(at.y + size * 0.5f, false);
    }

    unsigned int colour(const char *name)
    {
        const std::string n = name;
        if (n == "red")
            return kRed;
        if (n == "red_dark")
            return kRedDark;
        if (n == "blue")
            return kBlue;
        if (n == "amber")
            return kAmber;
        if (n == "dim")
            return kDim;
        if (n == "panel")
            return kPanel;
        if (n == "line")
            return kLine;
        return kText;
    }

    void applyStyle()
    {
        ImGuiStyle &s = ImGui::GetStyle();
        const float k = textSize() / 18.0f;
        s.FontScaleMain = 1.0f;
        s.WindowRounding = 0.0f;
        s.ChildRounding = 0.0f;
        s.FrameRounding = 2.0f * k;
        s.PopupRounding = 2.0f * k;
        s.GrabRounding = 2.0f * k;
        s.ScrollbarRounding = 2.0f * k;
        s.TabRounding = 0.0f;
        s.WindowBorderSize = 0.0f;
        s.ChildBorderSize = 0.0f;
        s.FrameBorderSize = 1.0f;
        s.PopupBorderSize = 1.0f;
        s.WindowPadding = ImVec2(0.0f, 0.0f);
        s.FramePadding = ImVec2(10.0f * k, (touch() ? 11.0f : 6.0f) * k);
        s.ItemSpacing = ImVec2(10.0f * k, 8.0f * k);
        s.ItemInnerSpacing = ImVec2(8.0f * k, 6.0f * k);
        s.ScrollbarSize = (touch() ? 14.0f : 10.0f) * k;
        s.SeparatorTextBorderSize = 2.0f;
        ImVec4 *c = s.Colors;
        c[ImGuiCol_Text] = v(kText);
        c[ImGuiCol_TextDisabled] = v(kDim);
        c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg] = v(IM_COL32(16, 20, 27, 250));
        c[ImGuiCol_Border] = v(kLine);
        c[ImGuiCol_FrameBg] = v(IM_COL32(12, 15, 20, 255));
        c[ImGuiCol_FrameBgHovered] = v(kPanelLift);
        c[ImGuiCol_FrameBgActive] = v(kPanelLift);
        c[ImGuiCol_Button] = v(IM_COL32(26, 32, 42, 255));
        c[ImGuiCol_ButtonHovered] = v(IM_COL32(40, 50, 64, 255));
        c[ImGuiCol_ButtonActive] = v(kRedDark);
        c[ImGuiCol_Header] = v(IM_COL32(214, 32, 47, 90));
        c[ImGuiCol_HeaderHovered] = v(IM_COL32(54, 209, 255, 50));
        c[ImGuiCol_HeaderActive] = v(IM_COL32(214, 32, 47, 140));
        c[ImGuiCol_CheckMark] = v(kBlue);
        c[ImGuiCol_SliderGrab] = v(kBlue);
        c[ImGuiCol_SliderGrabActive] = v(kRed);
        c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab] = v(kLine);
        c[ImGuiCol_ScrollbarGrabHovered] = v(kBlueDim);
        c[ImGuiCol_ScrollbarGrabActive] = v(kBlue);
        c[ImGuiCol_Separator] = v(kLine);
        c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_TableRowBgAlt] = v(IM_COL32(255, 255, 255, 8));
        c[ImGuiCol_TableBorderLight] = v(kLine);
        c[ImGuiCol_TableBorderStrong] = v(kLine);
        c[ImGuiCol_NavCursor] = v(kBlue);
        c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
    }

    bool sideTab(const char *label, bool selected, float width)
    {
        const float size = textSize();
        const float height = size * (touch() ? 2.6f : 2.3f);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + width, a.y + height);
        const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float cut = size * 0.55f;
        if (selected)
        {
            chamfered(dl, a, b, cut, kRed);
            dl->AddRectFilled(ImVec2(b.x - size * 0.18f, a.y), ImVec2(b.x, b.y - cut), IM_COL32(255, 255, 255, 60));
        }
        else if (hovered)
        {
            chamfered(dl, a, b, cut, kPanelLift);
            dl->AddRectFilled(a, ImVec2(a.x + size * 0.15f, b.y), kBlue);
        }
        ImFont *font = fonts().heading;
        const float fontSize = size * 0.78f;
        const std::string text = upper(menu_text::t(label));
        const ImVec2 extent = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text.c_str());
        dl->AddText(font, fontSize, ImVec2(a.x + size * 0.9f, a.y + (height - extent.y) * 0.5f),
                    selected ? IM_COL32(255, 255, 255, 255) : (hovered ? kText : kDim), text.c_str());
        return clicked;
    }

    void heading(const char *text)
    {
        const float size = textSize();
        ImGui::Dummy(ImVec2(0.0f, size * 0.35f));
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImFont *font = fonts().heading;
        const std::string t = upper(menu_text::t(text));
        const float fontSize = size * 0.72f;
        const ImVec2 extent = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, t.c_str());
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(at, ImVec2(at.x + size * 0.22f, at.y + extent.y), kRed);
        dl->AddText(font, fontSize, ImVec2(at.x + size * 0.55f, at.y), kBlue, t.c_str());
        const float lineX = at.x + size * 0.55f + extent.x + size * 0.6f;
        const float right = at.x + ImGui::GetContentRegionAvail().x;
        if (lineX < right)
            dl->AddLine(ImVec2(lineX, at.y + extent.y * 0.55f), ImVec2(right, at.y + extent.y * 0.55f), kLine, 1.0f);
        ImGui::Dummy(ImVec2(0.0f, extent.y + size * 0.25f));
    }

    namespace
    {
        // (TODO 286 d) The control a row of choices is drawn as.
        enum class ControlKind { Switch, Segments, Slider, List };
        bool sameWord(const std::string &a, const char *b)
        {
            if (a.size() != std::strlen(b))
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            return true;
        }
        int onIndexOf(const std::vector<std::string> &c)
        {
            return c.size() == 2 && sameWord(c[1], "On") ? 1 : 0;
        }
        // A number at the start ("90", "100%", "1.5x", "60 fps"), else false.
        bool leadingNumber(const std::string &t, double &v)
        {
            char *end = nullptr;
            v = std::strtod(t.c_str(), &end);
            return end != t.c_str();
        }
        // (`c`: the choices in English, which tell what they are; `shown`: as they are drawn)
        ControlKind controlKindOf(const std::vector<std::string> &c, const std::vector<std::string> &shown, float width, float size)
        {
            static const bool old = [] { const char *e = std::getenv("TF_MENU_CONTROLS"); return e && std::string(e) == "old"; }();
            if (old)
                return ControlKind::List;
            const size_t n = c.size();
            if (n == 2 && ((sameWord(c[0], "Off") && sameWord(c[1], "On")) || (sameWord(c[0], "On") && sameWord(c[1], "Off"))))
                return ControlKind::Switch;
            if (n >= 5)
            {
                // a range: every choice a number, in order (one word such as "Off" or "Auto" first allowed)
                size_t first = 0;
                double v = 0.0, last = 0.0;
                if (!leadingNumber(c[0], v))
                    first = 1;
                bool range = n - first >= 5;
                for (size_t i = first; range && i < n; ++i)
                {
                    if (!leadingNumber(c[i], v) || (i > first && v <= last))
                        range = false;
                    last = v;
                }
                if (range)
                    return ControlKind::Slider;
            }
            if (n >= 2 && n <= 4)
            {
                ImFont *f = fonts().text;
                const float segW = (width - 3.0f * static_cast<float>(n - 1)) / static_cast<float>(n);
                bool fits = true;
                for (const std::string &t : shown)
                    fits = fits && f->CalcTextSizeA(size * 0.86f, FLT_MAX, 0.0f, t.c_str()).x + size * 0.8f <= segW;
                if (fits)
                    return ControlKind::Segments;
            }
            return ControlKind::List;
        }
    }

    int choiceRow(const char *id, const std::string &labelText, const std::vector<std::string> &given, int current,
                  bool enabled, const char *badgeText, const std::string &help)
    {
        const std::string label = menu_text::t(labelText);
        std::vector<std::string> choices;
        choices.reserve(given.size());
        for (const std::string &c : given)
            choices.push_back(menu_text::t(c));
        std::string badge;
        if (badgeText)
        {
            const size_t digits = std::strspn(badgeText, "0123456789"); // ("3 CHANGED")
            badge = digits ? menu_text::fill("{0} CHANGED", {std::string(badgeText, digits)}) : std::string(menu_text::t(badgeText));
        }
        const float size = textSize();
        const float width = ImGui::GetContentRegionAvail().x;
        const int count = static_cast<int>(choices.size());
        // (the control's column, and what is left of the row for the name: a longer name - a phone's text is large for its screen,
        // and other languages' words are longer - goes on two lines, a little smaller, and the row grows with them)
        const float selWidth = std::min(width * 0.46f, size * 17.0f);
        const float controlH = size * (touch() ? 2.5f : 2.0f) - size * 0.55f;
        const ControlKind kind = controlKindOf(given, choices, selWidth, size);
        ImFont *const nameFont = fonts().text;
        const float nameLeft = size * 0.7f;
        const float badgeWidth = badge.empty() ? 0.0f : fonts().heading->CalcTextSizeA(size * 0.5f, FLT_MAX, 0.0f, badge.c_str()).x + 10.0f + size * 0.6f;
        float controlWidth = selWidth;
        if (kind == ControlKind::Switch) // (its switch and its word alone)
        {
            controlWidth = controlH * 1.9f + size * 0.5f;
            float word = 0.0f;
            for (const std::string &c : choices)
                word = std::max(word, nameFont->CalcTextSizeA(size * 0.92f, FLT_MAX, 0.0f, c.c_str()).x);
            controlWidth += word;
        }
        const float nameRoom = std::max(size * 4.0f, width - nameLeft - badgeWidth - controlWidth - size * 1.1f);
        float labelSize = size, wrapAt = 0.0f;
        ImVec2 labelExtent = nameFont->CalcTextSizeA(labelSize, FLT_MAX, 0.0f, label.c_str());
        if (labelExtent.x > nameRoom)
        {
            labelSize = size * 0.88f;
            wrapAt = nameRoom;
            labelExtent = nameFont->CalcTextSizeA(labelSize, FLT_MAX, wrapAt, label.c_str());
        }
        const float height = std::max(size * (touch() ? 2.5f : 2.0f), wrapAt > 0.0f ? labelExtent.y + size * 0.6f : 0.0f);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + width, a.y + height);
        ImGui::PushID(id);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        // (TODO 212) The controller: Cross flips an On / Off row, holds a row of more choices (Left / Right step it,
        // Cross sets it, Circle lets go), Circle at a held row lets go unchanged.
        int chosen = -1;
        const ImGuiID navId = navItem(ImGui::GetID("nav"));
        const bool focused = navFocused(navId);
        const bool held = focused && g_nav.hold && g_nav.holdId == navId;
        const bool asks = g_nav.rowAsks;
        g_nav.rowAsks = false;
        if (focused && enabled && count > 0)
        {
            if (held)
            {
                if (g_nav.in.left)
                    g_nav.holdValue = std::max(0, g_nav.holdValue - 1);
                if (g_nav.in.right)
                    g_nav.holdValue = std::min(count - 1, g_nav.holdValue + 1);
                if (navTakeConfirm())
                {
                    if (g_nav.holdValue != current)
                        chosen = g_nav.holdValue;
                    g_nav.hold = false;
                }
                else if (g_nav.in.back)
                {
                    g_nav.in.back = false;
                    g_nav.backTaken = true;
                    g_nav.hold = false;
                }
            }
            else if (g_nav.in.left != g_nav.in.right)
            {
                // Left / Right set the next choice at once: a value that had to be held first, and was let go with Circle, was
                // taken for a row that could not be changed.
                const int next = std::clamp(current + (g_nav.in.right ? 1 : -1), 0, count - 1);
                if (asks)
                {
                    g_nav.hold = true;
                    g_nav.holdId = navId;
                    g_nav.holdValue = next;
                }
                else if (next != current)
                    chosen = next;
            }
            else if (navTakeConfirm())
            {
                if (count == 2)
                    chosen = 1 - std::clamp(current, 0, 1);
                else
                {
                    g_nav.hold = true;
                    g_nav.holdId = navId;
                    g_nav.holdValue = std::clamp(current, 0, count - 1);
                }
            }
        }
        const bool holding = focused && g_nav.hold && g_nav.holdId == navId;
        if (holding)
            current = g_nav.holdValue; // (shown as it would be set)
        if (focused)
        {
            navMark(dl, a, b, holding);
            setHelp(help);
        }
        const bool rowHovered = ImGui::IsMouseHoveringRect(a, b);
        if (rowHovered)
        {
            dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 10));
            dl->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), kBlue);
            setHelp(help);
        }
        dl->AddLine(ImVec2(a.x, b.y - 1.0f), ImVec2(b.x, b.y - 1.0f), IM_COL32(255, 255, 255, 14));
        ImFont *textFont = fonts().text;
        const float labelY = a.y + (height - labelExtent.y) * 0.5f;
        dl->AddText(textFont, labelSize, ImVec2(a.x + nameLeft, labelY), enabled ? kText : kDim, label.c_str(), nullptr, wrapAt);
        if (!badge.empty())
        {
            ImFont *h = fonts().heading;
            const float bs = size * 0.5f;
            const ImVec2 be = h->CalcTextSizeA(bs, FLT_MAX, 0.0f, badge.c_str());
            const ImVec2 ba(a.x + size * 0.7f + labelExtent.x + size * 0.6f, a.y + (height - be.y) * 0.5f - 3.0f);
            const ImU32 tag = std::strstr(badgeText, "CHANGED") ? kBlue : kAmber; // (not the preset's value: nothing to warn of)
            dl->AddRect(ba, ImVec2(ba.x + be.x + 10.0f, ba.y + be.y + 6.0f), tag, 2.0f);
            dl->AddText(h, bs, ImVec2(ba.x + 5.0f, ba.y + 3.0f), tag, badge.c_str());
        }

        // (TODO 286 d, the approved redesign) One control per kind of setting, in one column of one width at the right:
        // On / Off a switch, 2 to 4 short choices side by side, a numeric range of 5 or more a slider, anything else a
        // list that opens under its row with the current choice ticked. TF_MENU_CONTROLS=old: the "< value >" selector
        // for every row, as before. The controller is the same for each: Left / Right step, Cross holds or flips.
        const float selX = b.x - selWidth - size * 0.6f;
        const float selH = controlH;
        const float selY = a.y + (height - selH) * 0.5f;
        const ImVec2 sa(selX, selY), sb(selX + selWidth, selY + selH);
        const ImU32 valueCol = enabled ? IM_COL32(255, 255, 255, 255) : kDim;
        // (TODO 344) A row that takes no choice: its chosen value is grey too, not the live blue
        const ImU32 kOff = IM_COL32(70, 80, 96, 255);
        ImGui::BeginDisabled(!enabled || count == 0);
        if (kind == ControlKind::Switch)
        {
            const int onIndex = onIndexOf(given);
            const bool on = std::clamp(current, 0, count - 1) == onIndex;
            const float sw = selH * 1.9f, sh = selH * 0.78f;
            const ImVec2 ka(sb.x - sw, selY + (selH - sh) * 0.5f), kb(sb.x, ka.y + sh);
            ImGui::SetCursorScreenPos(ImVec2(selX, selY));
            if (ImGui::InvisibleButton("switch", ImVec2(selWidth, selH)))
                chosen = on ? 1 - onIndex : onIndex;
            const bool hot = ImGui::IsItemHovered();
            dl->AddRectFilled(ka, kb, on ? (enabled ? kBlue : kOff) : IM_COL32(30, 37, 49, 255), sh * 0.5f);
            if (!on)
                dl->AddRect(ka, kb, hot ? kBlue : kLine, sh * 0.5f);
            const float r = sh * 0.5f - 3.0f;
            const ImVec2 knob(on ? kb.x - sh * 0.5f : ka.x + sh * 0.5f, ka.y + sh * 0.5f);
            dl->AddCircleFilled(knob, r, enabled ? kText : kDim);
            const std::string &word = choices[static_cast<size_t>(std::clamp(current, 0, count - 1))];
            const float vs = size * 0.92f;
            const ImVec2 we = textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, word.c_str());
            dl->AddText(textFont, vs, ImVec2(ka.x - size * 0.5f - we.x, selY + (selH - we.y) * 0.5f), on ? valueCol : kDim, word.c_str());
        }
        else if (kind == ControlKind::Segments)
        {
            const float gap = 3.0f;
            const float segW = (selWidth - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
            for (int i = 0; i < count; ++i)
            {
                const ImVec2 pa(selX + static_cast<float>(i) * (segW + gap), selY), pb(pa.x + segW, sb.y);
                ImGui::SetCursorScreenPos(pa);
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("seg", ImVec2(segW, selH)))
                    chosen = i;
                const bool hot = ImGui::IsItemHovered();
                ImGui::PopID();
                const bool sel = i == current;
                dl->AddRectFilled(pa, pb, sel ? (enabled ? kBlue : kOff) : IM_COL32(30, 37, 49, 255), 2.0f);
                if (!sel && hot)
                    dl->AddRect(pa, pb, kBlue, 2.0f);
                const std::string &t = choices[static_cast<size_t>(i)];
                const float vs = size * 0.86f;
                const ImVec2 te = textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, t.c_str());
                dl->AddText(textFont, vs, ImVec2(pa.x + (segW - te.x) * 0.5f, selY + (selH - te.y) * 0.5f),
                            sel ? (enabled ? IM_COL32(8, 10, 15, 255) : IM_COL32(190, 196, 206, 255)) : (enabled ? kDim : IM_COL32(90, 98, 112, 255)), t.c_str());
            }
        }
        else if (kind == ControlKind::Slider)
        {
            const std::string &value = choices[static_cast<size_t>(std::clamp(current, 0, count - 1))];
            const float vs = size * 0.92f;
            // (room for the longest value, so none is written over the track: "1x (the console's)")
            float valueW = size * 4.2f;
            for (const std::string &c : choices)
                valueW = std::max(valueW, textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, c.c_str()).x + size * 0.9f);
            valueW = std::min(valueW, selWidth * 0.68f);
            const float tx0 = selX + selH * 0.4f, tx1 = sb.x - valueW;
            const float ty = selY + selH * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(selX, selY));
            const bool tapped = ImGui::InvisibleButton("slider", ImVec2(selWidth - valueW + selH * 0.4f, selH));
            const bool hot = ImGui::IsItemHovered();
            // (a finger: once it moves across, or lifted where it went down - put on it to scroll the page, it changes nothing)
            if ((touch() ? tapped || (ImGui::IsItemActive() && g_touch.across) : ImGui::IsItemActive()) && count > 1)
            {
                const float t = std::clamp((ImGui::GetIO().MousePos.x - tx0) / std::max(tx1 - tx0, 1.0f), 0.0f, 1.0f);
                const int at = static_cast<int>(std::lround(t * static_cast<float>(count - 1)));
                if (at != current)
                    chosen = at;
            }
            const float t = count > 1 ? static_cast<float>(std::clamp(current, 0, count - 1)) / static_cast<float>(count - 1) : 0.0f;
            const float kx = tx0 + (tx1 - tx0) * t;
            dl->AddRectFilled(ImVec2(tx0, ty - 3.0f), ImVec2(tx1, ty + 3.0f), IM_COL32(30, 37, 49, 255), 3.0f);
            dl->AddRectFilled(ImVec2(tx0, ty - 3.0f), ImVec2(kx, ty + 3.0f), enabled ? kBlue : kDim, 3.0f);
            dl->AddCircleFilled(ImVec2(kx, ty), selH * 0.3f, hot ? IM_COL32(255, 255, 255, 255) : kText);
            const ImVec2 ve = textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, value.c_str());
            dl->AddText(textFont, vs, ImVec2(sb.x - ve.x, selY + (selH - ve.y) * 0.5f), valueCol, value.c_str());
        }
        else
        {
            ImGui::SetCursorScreenPos(ImVec2(selX, selY));
            if (ImGui::InvisibleButton("value", ImVec2(selWidth, selH)) && count > 0)
                ImGui::OpenPopup("list");
            const bool hot = ImGui::IsItemHovered();
            dl->AddRectFilled(sa, sb, IM_COL32(30, 37, 49, 255), 2.0f);
            dl->AddRect(sa, sb, hot ? kBlue : kLine, 2.0f);
            const float caret = selH * 0.22f;
            const ImVec2 cc(sb.x - selH * 0.55f, selY + selH * 0.5f);
            dl->AddTriangleFilled(ImVec2(cc.x - caret, cc.y - caret * 0.5f), ImVec2(cc.x + caret, cc.y - caret * 0.5f),
                                  ImVec2(cc.x, cc.y + caret * 0.6f), enabled ? kDim : IM_COL32(90, 98, 112, 255));
            if (count > 0)
            {
                const std::string &value = choices[static_cast<size_t>(std::clamp(current, 0, count - 1))];
                float vs = size * 0.92f;
                const float room = selWidth - selH * 0.95f - size * 0.6f;
                std::string shown = value;
                // (a value a little too long is written smaller, down to three quarters, before any of it is left out)
                if (const float whole = textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, shown.c_str()).x; whole > room)
                    vs = std::max(vs * 0.75f, vs * room / whole * 0.995f);
                while (shown.size() > 3 && textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, shown.c_str()).x > room)
                {
                    shown.resize(shown.size() - 4);
                    while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0u) == 0x80u)
                        shown.pop_back(); // (not in the middle of an accented letter)
                    if (!shown.empty() && static_cast<unsigned char>(shown.back()) >= 0xC0u)
                        shown.pop_back();
                    shown += "...";
                }
                const ImVec2 ve = textFont->CalcTextSizeA(vs, FLT_MAX, 0.0f, shown.c_str());
                dl->AddText(textFont, vs, ImVec2(selX + size * 0.6f, selY + (selH - ve.y) * 0.5f), valueCol, shown.c_str());
            }
        }
        ImGui::EndDisabled();
        // The list, under its own row and as wide as the control (every kind opens it from the value with Enter on a held
        // row's double click; the list kind on a click).
        // (over the row where there is more room there than under it, and never out of the window: it scrolls)
        const float listGap = touch() ? size * 1.0f : ImGui::GetStyle().ItemSpacing.y;
        const float listTall = static_cast<float>(count) * (size * 1.15f + listGap) + ImGui::GetStyle().WindowPadding.y * 2.0f;
        const float under = static_cast<float>(GetScreenHeight()) - sb.y - size * 0.6f, over = sa.y - size * 0.6f;
        const bool listOver = listTall > under && over > under;
        // (as wide as its longest choice where that is wider than the control, to the left from the same right edge)
        float listWidth = selWidth;
        for (const std::string &c : choices)
            listWidth = std::max(listWidth, textFont->CalcTextSizeA(size, FLT_MAX, 0.0f, c.c_str()).x + size * 2.8f);
        listWidth = std::min(listWidth, width - size * 0.6f);
        ImGui::SetNextWindowPos(ImVec2(sb.x - listWidth, listOver ? sa.y - 2.0f : sb.y + 2.0f), ImGuiCond_Always, ImVec2(0.0f, listOver ? 1.0f : 0.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(listWidth, 0.0f), ImVec2(listWidth, std::max(size * 4.0f, std::min(size * 22.0f, listOver ? over : under))));
        if (touch())
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(size * 0.6f, size * 0.7f));
        if (ImGui::BeginPopup("list", touch() ? ImGuiWindowFlags_NoMove : ImGuiWindowFlags_None))
        {
            ImGui::PushFont(textFont, size);
            if (touch())
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, listGap)); // (a finger's width each)
            for (int i = 0; i < count; ++i)
            {
                const bool sel = i == current;
                if (ImGui::Selectable(choices[static_cast<size_t>(i)].c_str(), sel, 0, ImVec2(listWidth - size * 1.6f, 0.0f)))
                    chosen = i;
                if (sel && ImGui::IsWindowAppearing())
                    ImGui::SetScrollHereY(0.5f);
                if (sel)
                {
                    const ImVec2 ra = ImGui::GetItemRectMin(), rb = ImGui::GetItemRectMax();
                    const float cx = rb.x + size * (touch() ? 0.1f : 0.5f), cy = (ra.y + rb.y) * 0.5f;
                    ImGui::GetWindowDrawList()->AddPolyline(std::array<ImVec2, 3>{ImVec2(cx - 6.0f, cy), ImVec2(cx - 2.0f, cy + 4.0f), ImVec2(cx + 6.0f, cy - 5.0f)}.data(),
                                                          3, kBlue, 0, 2.5f);
                }
            }
            if (touch())
                ImGui::PopStyleVar();
            ImGui::PopFont();
            touchScroll();
            ImGui::EndPopup();
        }
        if (touch())
            ImGui::PopStyleVar();
        ImGui::PopID();
        ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
        ImGui::Dummy(ImVec2(width, 0.0f));
        return chosen;
    }

    bool toggleRow(const char *id, const std::string &label, bool &on, const std::string &help)
    {
        const int chosen = choiceRow(id, label, {"Off", "On"}, on ? 1 : 0, true, nullptr, help);
        if (chosen < 0)
            return false;
        on = chosen == 1;
        return true;
    }

    namespace
    {
        bool drawButton(const char *label, bool primary, float scale)
        {
        const float size = textSize() * scale;
        ImFont *font = fonts().heading;
        const float fs = size * 0.62f;
        const std::string text = upper(menu_text::t(std::string(label)));
        const ImVec2 extent = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, text.c_str());
        const ImVec2 padding(size * 0.9f, size * (touch() ? 0.75f : 0.5f));
        const ImVec2 dim(extent.x + padding.x * 2.0f, extent.y + padding.y * 2.0f);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + dim.x, a.y + dim.y);
        bool clicked = ImGui::InvisibleButton(label, dim);
        const ImGuiID navId = navItem(ImGui::GetItemID()); // (TODO 212: Cross presses the focused button)
        const bool focused = navFocused(navId);
        if (focused && navTakeConfirm())
            clicked = true;
        const bool hovered = ImGui::IsItemHovered() || focused;
        const bool disabled = false;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        if (focused)
            navMark(dl, a, b, false);
        const float cut = size * 0.35f;
        if (primary)
            chamfered(dl, a, b, cut, disabled ? kRedDark : (hovered ? IM_COL32(236, 52, 66, 255) : kRed));
        else
        {
            chamfered(dl, a, b, cut, hovered ? kPanelLift : IM_COL32(22, 27, 36, 255));
            dl->AddLine(ImVec2(a.x, b.y - 1.0f), ImVec2(b.x - cut, b.y - 1.0f), hovered ? kBlue : kLine, 2.0f);
        }
        dl->AddText(font, fs, ImVec2(a.x + padding.x, a.y + padding.y), disabled ? kDim : IM_COL32(255, 255, 255, 255), text.c_str());
        return clicked && !disabled;
        }
    }

    float buttonWidth(const char *label)
    {
        const float size = textSize();
        const std::string text = upper(menu_text::t(std::string(label)));
        return fonts().heading->CalcTextSizeA(size * 0.62f, FLT_MAX, 0.0f, text.c_str()).x + size * 1.8f;
    }

    bool button(const char *label, bool primary) { return drawButton(label, primary, 1.0f); }

    bool smallButton(const char *label) { return drawButton(label, false, 0.85f); }

    void chip(const char *text, const char *colourName)
    {
        const float size = textSize();
        ImFont *font = fonts().heading;
        const float fs = size * 0.6f;
        const std::string t = upper(menu_text::t(text));
        const ImVec2 e = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t.c_str());
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 dim(e.x + size * 0.8f, e.y + size * 0.35f);
        ImGui::Dummy(dim);
        const ImU32 c = colour(colourName);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, ImVec2(a.x + dim.x, a.y + dim.y), (c & 0x00FFFFFFu) | 0x30000000u, 2.0f);
        dl->AddRect(a, ImVec2(a.x + dim.x, a.y + dim.y), c, 2.0f);
        dl->AddText(font, fs, ImVec2(a.x + size * 0.4f, a.y + size * 0.175f), c, t.c_str());
    }

    void navBegin(bool inPage, const NavInput &input)
    {
        g_nav.inPage = inPage;
        g_nav.in = inPage ? input : NavInput{};
        g_nav.now.clear();
        g_nav.backTaken = false;
        if (!inPage)
        {
            g_nav.hold = false;
            g_nav.focusNext = false;
            return;
        }
        if (!g_nav.hold && !g_nav.before.empty())
        {
            const int step = (g_nav.in.down ? 1 : 0) - (g_nav.in.up ? 1 : 0);
            const int to = std::clamp(g_nav.place + step, 0, static_cast<int>(g_nav.before.size()) - 1);
            if (step != 0 && to != g_nav.place)
            {
                g_nav.place = to;
                g_nav.focus = g_nav.before[static_cast<size_t>(to)];
                g_nav.scroll = true;
                g_nav.returnFocus = 0u;
            }
        }
        // Circle at a widget that took the focus by itself (the Restart button): back to where it was.
        if (!g_nav.hold && g_nav.in.back && g_nav.returnFocus != 0u)
        {
            g_nav.focus = g_nav.returnFocus;
            g_nav.returnFocus = 0u;
            g_nav.scroll = true;
            g_nav.in.back = false;
            g_nav.backTaken = true;
        }
    }

    bool navEnd()
    {
        if (!g_nav.inPage)
            return false;
        // (The focused one gone - a button that did its work: the one that has its place now.)
        if (!g_nav.now.empty() && !navThere(g_nav.now, g_nav.focus))
            g_nav.focus = g_nav.now[static_cast<size_t>(std::clamp(g_nav.place, 0, static_cast<int>(g_nav.now.size()) - 1))];
        g_nav.place = static_cast<int>(std::find(g_nav.now.begin(), g_nav.now.end(), g_nav.focus) - g_nav.now.begin());
        if (g_nav.hold && !navThere(g_nav.now, g_nav.holdId))
            g_nav.hold = false;
        g_nav.before = g_nav.now;
        return g_nav.in.back && !g_nav.backTaken;
    }

    void navReset()
    {
        g_nav.focus = 0u;
        g_nav.place = 0;
        g_nav.before.clear();
        g_nav.hold = false;
        g_nav.returnFocus = 0u;
        g_nav.focusNext = false;
        g_nav.scroll = false;
        ImGui::SetScrollY(0.0f); // (the page's window: called while it is the current one)
    }

    void navFocusNext() { g_nav.focusNext = true; }

    bool navHolding() { return g_nav.hold; }

    void nextRowAsks() { g_nav.rowAsks = true; }

    void setHelp(const std::string &help) { g_help = menu_text::t(help); }
    const std::string &help() { return g_help; }
    void clearHelp() { g_help.clear(); }
}
