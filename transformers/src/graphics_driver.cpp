// The graphics card's driver: which one, and whether it is known to be too old (graphics_driver.h, TODO 290).

#include "graphics_driver.h"
#include "phone.h"
#include "play_mode.h"
#include "nr_uma.h" // (TODO 471)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <shellapi.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#endif

#define INTEL_DSA "https://www.intel.com/content/www/us/en/support/detect.html"

namespace graphics_driver
{
    namespace
    {
        struct Info
        {
            uint32_t vendor = 0;
            std::string name;
            uint64_t dedicatedMB = 0;             // (its own video memory; built-in graphics: a token 128 MB or so)
            // (TODO 471) The memory the HD tools are told of: dedicatedMB, or on built-in graphics (UMA) the shared memory
            // Windows lets it have (nr_uma.h). Low end is still judged by dedicatedMB: built-in graphics stay low end.
            uint64_t policyMB = 0;
            bool builtIn = false;
            uint32_t version[4] = {0, 0, 0, 0}; // (the user-mode driver's: 27.20.100.9565)
            bool known = false;                  // (the version could be read)
            // (TODO 356) No real graphics card was found: only Microsoft's own display adapters (the Basic Render
            // Driver, the Remote Desktop one - vendor 1414h or DXGI's software flag, 0 MB). Not a judgement of the
            // PC's graphics: such a session is never "low end".
            bool softwareOnly = false;
            std::string warning;
        };

        const Info &info()
        {
            static const Info i = [] {
                Info out;
#if defined(_WIN32)
                IDXGIFactory1 *factory = nullptr;
                if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
                {
                    // (TODO 356) The first adapter that is a real card: the first one listed as a rule; over Remote
                    // Desktop, or with no driver installed, Microsoft's own adapter comes first and is passed over.
                    IDXGIAdapter1 *adapter = nullptr;
                    // TF_SOFTWARE_ADAPTER_TEST=1 (tests, TODO 356): a faked adapter list - every real card counts as
                    // Microsoft's own, so the list holds none, as over Remote Desktop or with no graphics driver.
                    const char *fake = std::getenv("TF_SOFTWARE_ADAPTER_TEST");
                    const bool noRealCard = fake && *fake == '1';
                    bool passedOver = false;
                    for (UINT n = 0; n < 8u; ++n)
                    {
                        IDXGIAdapter1 *candidate = nullptr;
                        if (FAILED(factory->EnumAdapters1(n, &candidate)))
                            break;
                        DXGI_ADAPTER_DESC1 d{};
                        const bool software = SUCCEEDED(candidate->GetDesc1(&d)) &&
                                              ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u || d.VendorId == 0x1414u || noRealCard);
                        if (!software)
                        {
                            adapter = candidate;
                            break;
                        }
                        passedOver = true;
                        candidate->Release();
                    }
                    out.softwareOnly = passedOver && !adapter;
                    if (out.softwareOnly)
                        factory->EnumAdapters1(0, &adapter); // (named in the log all the same)
                    if (adapter)
                    {
                        DXGI_ADAPTER_DESC1 desc{};
                        if (SUCCEEDED(adapter->GetDesc1(&desc)))
                        {
                            out.vendor = desc.VendorId;
                            char name[256] = {};
                            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
                            out.name = name;
                            out.dedicatedMB = static_cast<uint64_t>(desc.DedicatedVideoMemory) >> 20;
                        }
                        {
                            const nr::uma::Adapter a = nr::uma::read(adapter);
                            out.builtIn = nr::uma::isUma(a);
                            out.policyMB = nr::uma::policyMB(a);
                            if (std::getenv("TF_UMA_TEST"))
                                out.dedicatedMB = a.dedicatedMB; // (tests: the faked adapter's own memory too)
                        }
                        LARGE_INTEGER umd{};
                        // (DXGI answers this one question with the user-mode driver's version: major.minor in the high
                        // part, build.revision in the low part)
                        if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd)))
                        {
                            out.version[0] = static_cast<uint32_t>(umd.HighPart) >> 16;
                            out.version[1] = static_cast<uint32_t>(umd.HighPart) & 0xFFFFu;
                            out.version[2] = static_cast<uint32_t>(umd.LowPart) >> 16;
                            out.version[3] = static_cast<uint32_t>(umd.LowPart) & 0xFFFFu;
                            out.known = true;
                        }
                        adapter->Release();
                    }
                    factory->Release();
                }
#endif
                // (TF_SOFTWARE_ADAPTER_TEST=1 leaves the first adapter's maker and memory as they are: the test PC still
                // draws on its real card, and what depends on the maker - Intel's picture hand-over - must stay right)
                // Intel's driver numbers: 26.x / 27.x (2019-2021), 30.0.100 / 30.0.101 (2021-2022), 31.0.101 (2023 on).
                // TF_DRIVER_WARN_TEST=1: the warning as if the driver were that old (tests of the menu).
                const bool test = std::getenv("TF_DRIVER_WARN_TEST") && *std::getenv("TF_DRIVER_WARN_TEST") == '1';
                if (test || (out.vendor == 0x8086u && out.known && out.version[0] < 31u))
                {
                    char text[768];
                    std::snprintf(text, sizeof(text),
                                  "Your graphics driver is very old (%s, version %u.%u.%u.%u). Intel's drivers from before 2023 "
                                  "draw this game wrong: menus as outlines, garbled pictures and noise. Update it with Intel's "
                                  "Driver & Support Assistant (Windows' Device Manager may say the best driver is already "
                                  "installed even when a much newer one exists):\n" INTEL_DSA,
                                  out.name.empty() ? "unknown card" : out.name.c_str(), out.version[0], out.version[1], out.version[2],
                                  out.version[3]);
                    out.warning = text;
                }
                return out;
            }();
            return i;
        }
    }

    uint32_t vendor() { return info().vendor; }
    bool softwareOnly() { return info().softwareOnly; }

    bool lowEnd()
    {
        static const char *const said = std::getenv("TF_LOW_END");
        if (play_mode::deck() && !(said && *said)) // (whatever memory Proton gives its graphics chip)
            return true;
        if (play_mode::machine() && !(said && *said)) // (its card has 8 GB of its own, however Proton tells it)
            return false;
        static const bool low = [] {
            if (const char *e = said; e && *e)
                return *e == '1';
            const Info &i = info();
            // (Unknown card - no DXGI, another system: not low end, nothing changes.) 3.5 GB: a 4 GB card reports a little
            // under 4096 MB; built-in graphics report their token share (Iris Xe 128 MB, an AMD APU 512 MB - 2 GB).
            // (TODO 356) Not Microsoft's basic or remote display adapter with no real card behind it: that says nothing
            // of the PC (a game started once over Remote Desktop had its settings reset for good).
            return i.vendor != 0u && !i.softwareOnly && i.dedicatedMB < 3584u;
        }();
        return low;
    }

    namespace
    {
        // (TODO 295, the user's laptop target: a steady 60, sharper than the PS2) The Low preset's values that differ from
        // the defaults (mod_menu.cpp's presets: Medium is the default) - draw distance 1x (the console's), enemy detail 1,
        // no MSAA, no edge smoothing (FXAA: 1.2 ms of the UHD 620's frame - the user's choice, 2026-11-13; FSR 1's sharpening
        // stays) - and the picture drawn at 67% and enlarged by FSR 1 (the ThinkPad's UHD 620 at 720p: 29 -> 40 fps). Texture
        // quality (already Low from the card's memory) stays. While that render scale is the default the picture keeps at
        // least 480 lines (TF_NATIVE_MIN_LINES; the PS2 shows 448), so it is never softer.
        struct LowEndDefault
        {
            const char *key;
            const char *value;
        };
        // (TODO 295, the ThinkPad's UHD 620: 67% hit a GPU wall in Deep Amazon - 18.8-22 ms a frame, a locked 60 at 50%) true: the
        // scale starts at 67% and the dynamic render scale (dynamic_scale.h) holds the rate between 67 and 50%; false (the
        // fallback): a fixed 54%.
        constexpr bool kLowEndDynamic = true;
        // On a Steam Deck the dynamic scale starts at the whole of its small screen (Low at 1280x800: 11.4 ms of a chip like
        // the Deck's in the widest view of Amazon, where 1920x1080 took 22.9), with every step below it down to 50%.
        constexpr const char *kDeckScale = "100";
        // The variables below that are no setting of the menu's: a restart leaves them in the new game's environment.
        constexpr const char *kLowEndOwn[] = {"TF_NATIVE_MIN_LINES", "TF_DYNAMIC_SCALE", "TF_DYNAMIC_SCALE_START"};
        constexpr const char *kLowEndSet = "TF_LOW_END_SET"; // (those of them set here, a letter each)
        void setVariable(const char *name, const char *value)
        {
#if defined(_WIN32)
            _putenv_s(name, value); // (an empty value removes it)
#else
            if (*value)
                setenv(name, value, 1);
            else
                unsetenv(name);
#endif
        }
        // (TODO 476) and the Trees row's cheapest step, Console (Forest distance 1x, Far trees flat), as the F1 Low preset
        // sets it.
        constexpr LowEndDefault kLowEndDefaults[] = {{"TF_DRAW_DISTANCE", "1"}, {"TF_FOREST_DISTANCE", "1"}, {"TF_FOREST_SPRITES", "0"},
                                                   {"TF_ENEMY_DETAIL", "1"}, {"PS2X_GPU_MSAA", "0"},
                                                   {"TF_NATIVE_AA", "0"}, {"TF_NATIVE_RENDER_SCALE", kLowEndDynamic ? "67" : "54"},
                                                   {"TF_NATIVE_UPSCALER", "fsr1"},
                                                   // (perf/core-igpu: FSR 1's output held to 1080 lines, the screen stretching the
                                                   // rest - its two passes at a 1440p window's full size cost the UHD 630 several ms)
                                                   {"TF_NATIVE_UPSCALE_LINES", "1080"},
                                                   // (TODO 476) the Low preset's quality by name: Automatic picks Low on these anyway, but
                                                   // F1 read "auto" as not the Low preset and showed Preset "Custom"
                                                   {"TF_NATIVE_QUALITY", "low"},
                                                   // (the Low preset's own economies, each a row of F1's Graphics page: the buffers
                                                   // at the window's size, no dithered trees, no margin beyond the picture, hidden
                                                   // and tiny far things left out, three quarters of the pixels across - which
                                                   // only counts once the render scale above is raised over 75%)
                                                   {"TF_EXACT_SCALE", "1"}, {"TF_NATIVE_SCALE_X", "75"},
                                                   {"TF_TREE_DITHER", "0"}, {"TF_LOD_DITHER", "1"}, {"TF_SOFT_SHOTS", "0"}, {"TF_CULL_MARGIN", "1"},
                                                   {"TF_OCCLUSION_CULL", "1"}, {"TF_SMALL_OBJECTS", "2"}};
    }

    // (a phone's Auto render scale counts the pixels itself, both ways: no width of its own - phone.h)
    static const char *lowEndValue(const LowEndDefault &d)
    {
        return phone::on() && std::strcmp(d.key, "TF_NATIVE_SCALE_X") == 0 ? "100" : d.value;
    }

    const char *defaultFor(const char *key, const char *normal)
    {
        if (lowEnd())
            for (const LowEndDefault &d : kLowEndDefaults)
                if (std::strcmp(d.key, key) == 0)
                    return lowEndValue(d);
        return normal;
    }

    void forgetInherited()
    {
        const char *marks = std::getenv(kLowEndSet);
        if (!marks || !*marks)
            return;
        const std::string set = marks;
        for (size_t i = 0; i < std::size(kLowEndOwn); ++i)
            if (set.find(static_cast<char>('a' + i)) != std::string::npos)
                setVariable(kLowEndOwn[i], "");
        setVariable(kLowEndSet, "");
    }

    void applyLowEndDefaults()
    {
        if (!lowEnd())
        {
            // (TODO 295) "auto" (the Render scale row's Auto, in a settings.ini copied from a low-end PC): unset here - this
            // card's own default, 100%
            if (const char *s = std::getenv("TF_NATIVE_RENDER_SCALE"); s && std::strcmp(s, "auto") == 0)
            {
#if defined(_WIN32)
                _putenv_s("TF_NATIVE_RENDER_SCALE", "");
#else
                unsetenv("TF_NATIVE_RENDER_SCALE");
#endif
            }
            return;
        }
        std::string applied, own;
        const auto setOwn = [&own](size_t which, const char *value)
        {
            const char *there = std::getenv(kLowEndOwn[which]);
            if (there && *there)
                return false;
            setVariable(kLowEndOwn[which], value);
            own += static_cast<char>('a' + which);
            return true;
        };
        // (A preset of the player's other than Low: its trees are on Auto, which the settings file cannot say - a line without
        // a value counts as none - and the Low preset's came back at the next start.)
        const char *preset = std::getenv("TF_GFX_PRESET");
        const bool otherPreset = preset && *preset && std::strcmp(preset, "low") != 0;
        for (const LowEndDefault &d : kLowEndDefaults)
        {
            const char *set = std::getenv(d.key);
            // (settings.ini or the environment: the player's - but "auto", the F1 row's Render scale Auto kept in the file, is
            // the low-end default's dynamic scale again, TODO 295)
            const bool autoScale = set && std::strcmp(d.key, "TF_NATIVE_RENDER_SCALE") == 0 && std::strcmp(set, "auto") == 0;
            if (set && *set && !autoScale)
                continue;
            if (otherPreset && (std::strcmp(d.key, "TF_FOREST_DISTANCE") == 0 || std::strcmp(d.key, "TF_FOREST_SPRITES") == 0))
                continue;
            const bool scaleRow = std::strcmp(d.key, "TF_NATIVE_RENDER_SCALE") == 0;
            const char *value = scaleRow && play_mode::deck() ? kDeckScale : lowEndValue(d);
            // (the PS2 mode draws all the console drew: it does not take these from the Low preset, its own defaults hold)
            if (play_mode::ps2() && (std::strcmp(d.key, "TF_NATIVE_SCALE_X") == 0 || std::strcmp(d.key, "TF_OCCLUSION_CULL") == 0 ||
                                     std::strcmp(d.key, "TF_SMALL_OBJECTS") == 0))
                continue;
            setVariable(d.key, value);
            applied += (applied.empty() ? "" : ", ") + std::string(d.key) + "=" + value;
            if (scaleRow && setOwn(0, "480"))
                applied += " (at least 480 lines)";
            if (scaleRow && kLowEndDynamic && setOwn(1, "1"))
                applied += std::string(" (dynamic: ") + value + "-50% to hold the rate)";
        }
        if (play_mode::deck())
            setOwn(2, kDeckScale); // (where the Render scale's Auto starts again when it is chosen back)
        if (!own.empty())
            setVariable(kLowEndSet, own.c_str());
        if (!applied.empty())
            std::fprintf(stderr, "[graphics] built-in or low-end graphics: the Low preset's %s (not set in settings.ini)\n", applied.c_str());
    }

    void writeGpuFile(const std::string &hdDir)
    {
        const Info &i = info();
        // (TODO 356) Only Microsoft's basic or remote display adapter in this session: the file stays as the last start
        // on the real card wrote it. Written as "low end" it made the HD tools remove a finished HD set, for good.
        if (i.softwareOnly)
            return;
        std::string name;
        for (char c : i.name)
            if (c != '"' && c != '\\')
                name += c;
        char text[512];
        // (TODO 471: built-in graphics' shared memory, not the BIOS's token share; "own_video_memory_mb" the token share)
        std::snprintf(text, sizeof(text),
                      "{\"card\": \"%s\", \"vendor\": %u, \"video_memory_mb\": %llu, \"own_video_memory_mb\": %llu, \"built_in\": %s, \"low_end\": %s}\n",
                      name.c_str(), i.vendor, static_cast<unsigned long long>(i.builtIn ? i.policyMB : i.dedicatedMB),
                      static_cast<unsigned long long>(i.dedicatedMB), i.builtIn ? "true" : "false", lowEnd() ? "true" : "false");
        const std::string path = hdDir + "/.gpu.json";
        if (FILE *f = std::fopen(path.c_str(), "wb"))
        {
            std::fputs(text, f);
            std::fclose(f);
        }
    }

    const std::string &warning() { return info().warning; }

    void logOnce()
    {
        static bool done = false;
        if (done)
            return;
        done = true;
        const Info &i = info();
        if (i.known && i.builtIn && !i.softwareOnly)
            std::fprintf(stderr, "[graphics] %s, driver %u.%u.%u.%u, built-in graphics: %llu MB of shared memory counted (%llu MB its own)%s\n",
                         i.name.empty() ? "unknown card" : i.name.c_str(), i.version[0], i.version[1], i.version[2], i.version[3],
                         static_cast<unsigned long long>(i.policyMB), static_cast<unsigned long long>(i.dedicatedMB),
                         lowEnd() ? ": built-in or low-end graphics, no HD textures made here" : "");
        else if (i.known)
            std::fprintf(stderr, "[graphics] %s, driver %u.%u.%u.%u, %llu MB of its own video memory%s\n",
                         i.name.empty() ? "unknown card" : i.name.c_str(), i.version[0], i.version[1], i.version[2], i.version[3],
                         static_cast<unsigned long long>(i.dedicatedMB),
                         i.softwareOnly ? ": Microsoft's basic or remote display adapter, not this PC's graphics card (settings and HD "
                                          "textures are left as they are)"
                                        : lowEnd() ? ": built-in or low-end graphics, no HD textures made here" : "");
        if (!i.warning.empty())
            std::fprintf(stderr, "[graphics] warning: %s\n", i.warning.c_str());
    }

    void showOnce()
    {
#if defined(_WIN32)
        const Info &i = info();
        if (i.warning.empty())
            return;
        // (Hidden test runs never stop on a question; TF_DRIVER_WARN_BOX=0: no box.)
        const char *hidden = std::getenv("PS2X_WINDOW_HIDDEN");
        const char *box = std::getenv("TF_DRIVER_WARN_BOX");
        if ((hidden && *hidden == '1') || (box && *box == '0'))
            return;
        // Once for each driver version: the file keeps the version it was shown for.
        char version[64];
        std::snprintf(version, sizeof(version), "%u.%u.%u.%u", i.version[0], i.version[1], i.version[2], i.version[3]);
        const char *mark = "runs\\driver_warning_shown.txt";
        if (FILE *f = std::fopen(mark, "rb"))
        {
            char seen[64] = {};
            const size_t n = std::fread(seen, 1, sizeof(seen) - 1, f);
            std::fclose(f);
            seen[n] = 0;
            if (std::string(seen).find(version) != std::string::npos)
                return;
        }
        CreateDirectoryA("runs", nullptr);
        if (FILE *f = std::fopen(mark, "wb"))
        {
            std::fputs(version, f);
            std::fclose(f);
        }
        // A plain Windows message box: Windows draws it, not the graphics driver, so it reads clean even where the
        // driver breaks the game's own picture and its F1 menu (TODO 290: the title as outlines, F1 garbled).
        // (A game started with its window hidden - a launcher's or a test's STARTUPINFO SW_HIDE - would have the box hidden
        // too: Windows applies that to the process's first ShowWindow. A throwaway window takes it first; tested on the
        // T480s, where the box otherwise never showed and the game waited for it.)
        if (HWND dummy = CreateWindowExA(0, "STATIC", "", 0, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr))
        {
            ShowWindow(dummy, SW_HIDE);
            DestroyWindow(dummy);
        }
        // (The link without "https://www.": the box is narrow and splits a long word mid-way - seen on the Vostro,
        // "detect.ht" / "ml". Yes opens it anyway.)
        std::string text = i.warning;
        if (const size_t at = text.find("https://www."); at != std::string::npos)
            text.erase(at, 12);
        text += "\n\nOpen Intel's Driver & Support Assistant page now?";
        wchar_t wtext[2048] = {};
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wtext, 2047);
        if (MessageBoxW(nullptr, wtext, L"Transformers - update your graphics driver",
                        MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST) == IDYES)
            ShellExecuteW(nullptr, L"open", L"" INTEL_DSA, nullptr, nullptr, SW_SHOWNORMAL);
#endif
    }
}
