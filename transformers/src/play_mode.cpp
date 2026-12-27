// The play modes, PC, PS2 and Steam Deck: play_mode.h has the long form.

#include "play_mode.h"

#include "deck.h"
#include "menu_style.h"
#include "pc_settings_row.h"

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(PS2X_ENABLE_DEBUG_UI)
#include "imgui.h"
#endif

namespace play_mode
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr const char *kFileVariable = "PS2X_SETTINGS_FILE"; // the settings file in use (ps2_settings.h)
        constexpr const char *kBaseVariable = "TF_PLAY_MODE_BASE";  // the PC mode's file, for a game started again
        constexpr const char *kNextVariable = "TF_PLAY_MODE_NEXT";  // the mode the restart goes to: once
        constexpr const char *kResetVariable = "TF_PLAY_MODE_RESET"; // 1: that mode's file made new first: once

        // The PS2 mode's settings: what the port changed from the console, put back. Kept as the port has them, on purpose:
        // the 256 MB of RAM, the fixes of the game's own faults (TF_ACTOR_GUARD: the hang between areas, TF_KILL_LIST: enemies
        // that never came), and what keeps the console's pace above 30 frames a second (TF_ENEMY_FIRE_PACE and the like).
        struct Value
        {
            const char *key, *value;
        };
        struct Part
        {
            const char *title;
            std::vector<Value> values;
        };
        const std::vector<Part> &ps2Values()
        {
            static const std::vector<Part> parts = {
                {"The picture",
                 {{"PS2X_TEXTURE_PACK", "0"},
                  {"PS2X_WIDESCREEN", "0"},
                  {"TF_FPS_CAP", "30"},
                  {"TF_DRAW_DISTANCE", "1"},
                  {"TF_DETAIL_PS2", "1"},
                  {"TF_FOREST_DISTANCE", "1"}, // (these three: F1's Trees row on Console)
                  {"TF_FOREST_SPRITES", "0"},
                  {"TF_FOREST_FULL_DETAIL", "0"},
                  {"TF_FOREST_TRUNK_PICTURES", "0"},
                  {"TF_TREE_DITHER", "0"},
                  {"TF_OCCLUSION_CULL", "0"},
                  {"TF_SMALL_OBJECTS", "1"},
                  {"TF_CULL_MARGIN", "1"},
                  {"TF_NATIVE_SCALE_X", "100"},
                  {"TF_ENEMY_DETAIL", "0"},
                  {"TF_SMOOTH_TEXTURES", "0"},
                  {"TF_SHARP_TEXTURES", "0"},
                  {"TF_HIRES", "0"},
                  {"TF_NATIVE_AA", "0"},
                  {"PS2X_GPU_MSAA", "0"},
                  {"TF_SOFT_PARTICLES", "0"},
                  {"TF_LANDING_DUST", "ring"},
                  {"TF_MOTION_TRAILS", "original"},
                  {"TF_SUN_SAMPLES", "0"},
                  {"TF_POOL_GROW", "1"},
                  {"TF_HD_MOVIES", "0"},
                  {"TF_HD_PREVIEWS", "0"}}},
                {"On screen and menus",
                 {{"TF_SMALL_CROSSHAIR", "0"},
                  {"TF_CRISP_TEXT", "0"},
                  {"TF_WIDE_HUD", "1"},
                  {"TF_HQ_PANELS", "original"},
                  {"TF_LEGAL_SHAPE", "0"},
                  {"TF_GALLERY_SHAPE", "0"},
                  {"TF_BUTTON_SYMBOLS", "ps2"},
                  {"TF_KEY_PROMPTS", "0"},
                  {"TF_PAD_PROMPTS", "ps"},
                  {"TF_START_SCREENS", "all"},
                  {"TF_START_TURBO", "0"},
                  {"TF_PC_SETTINGS_ROW", "0"}}},
                {"The controls and the camera",
                 {{"TF_INVERT_DEFAULT", "1"},
                  {"TF_INVERT_FLIP", "0"},
                  {"TF_RUN_THRESHOLD", "0.99"},
                  {"PS2X_STICK_RESPONSE", "off"},
                  {"PS2X_STICK_VEHICLE_MODE", "original"},
                  {"TF_LOOKSPRING_LIVE", "0"},
                  {"TF_CAM_RELEASE", "0"},
                  {"TF_CAM_HEAL", "0"},
                  {"TF_CAM452", "0"},
                  {"TF_FP_STEADY_EYE", "0"},
                  {"TF_MOUSE", "0"},
                  {"TF_MENU_MOUSE", "0"},
                  {"TF_CAR_KEYS", "0"},
                  {"TF_ADAPTIVE_TRIGGERS", "0"},
                  {"TF_LIGHTBAR_ALERTS", "0"},
                  {"TF_PAD_SPEAKER", "off"}}},
                {"The sound",
                 {{"TF_SURROUND", "pl2"},
                  {"TF_ENGINE_SOFT_STOP", "0"},
                  {"TF_REVISIT_MUSIC", "0"},
                  {"TF_MUSIC_STEPS", "0"},
                  {"TF_NATIVE_SOUND_LOOPS", "0"}}},
                {"The cheats, as the console has them", {{"TF_ONEHIT_BOSSES", "1"}, {"TF_PLANET_GRAVITY_ANYWHERE", "1"}}},
                {"Nothing over the network", {{"TF_UPDATE_CHECK", "0"}, {"TF_DISCORD", "0"}}},
            };
            return parts;
        }

        // The options the game keeps in its saves, as the disc has them for a new game (read from the running European game:
        // vibration, Look Spring and R3 Recon set, the invert byte 0, the sound mode 3). Each mode has its own in its file,
        // since the saves are shared and Invert Y's byte means the opposite in each (TF_INVERT_FLIP): the disc's 0 is Yes on
        // the console (stick up looks down) and No on the PC (stick up looks up). The words are the menus' own.
        constexpr Value kGameOptions[] = {{"TF_OPT_LOOK_SPRING", "on"},
                                          {"TF_OPT_R3_RECON", "on"},
                                          {"TF_OPT_VIBRATION", "on"},
                                          {"TF_OPT_SOUND_MODE", "surround"}};
        constexpr const char *kInvertY = "TF_OPT_INVERT_Y";

        // What has nothing to do with how the game plays or looks: the screen, the volume, the language and the controller's
        // buttons. The PS2 mode takes them from the PC mode's file the first time; a mode set back to its first values keeps its own.
        constexpr const char *kPersonal[] = {"PS2X_MONITOR",      "PS2X_FULLSCREEN", "PS2X_AUDIO",           "PS2X_AUDIO_VOLUME",
                                             "TF_LANGUAGE",       "PS2X_PADMAP",     "PS2X_KEYMAP",          "PS2X_GAMEPAD_BACKEND"};

        // What the Steam Deck mode does not take from the PC mode's file: the screen, the prompts and the graphics, which it
        // has its own first values of. The rest - the crosshair, the sound, the language, the controls - is the player's.
        constexpr const char *kDeckOwn[] = {
            "PS2X_MONITOR", "PS2X_FULLSCREEN", "PS2X_WIDESCREEN", "TF_ASPECT", "TF_PAD_PROMPTS", "TF_KEY_PROMPTS",
            "TF_GFX_PRESET", "TF_RENDERER", "PS2X_GPU", "PS2X_GPU_SCALE", "PS2X_GPU_AA", "PS2X_GPU_MSAA", "PS2X_GPU_ANISOTROPY",
            "TF_NATIVE_RENDER_SCALE", "TF_NATIVE_SCALE_X", "TF_NATIVE_UPSCALER", "TF_NATIVE_UPSCALE_LINES", "TF_NATIVE_SHARPEN",
            "TF_NATIVE_MIN_LINES", "TF_EXACT_SCALE", "TF_NATIVE_AA", "TF_NATIVE_SSAA", "TF_NATIVE_QUALITY", "TF_DRAW_DISTANCE",
            "TF_SCENERY_DISTANCE", "TF_FOREST_DISTANCE", "TF_FOREST_SPRITES", "TF_FOREST_FULL_DETAIL", "TF_FOREST_ADAPTIVE",
            "TF_FOREST_TRUNK_PICTURES", "TF_FOREST_TRUNK_LEAVES", "TF_TRUNK_SOFT", "TF_NEAR_TREES", "TF_TREE_DITHER",
            "TF_GRASS_DISTANCE", "TF_TERRAIN_DETAIL", "TF_ENEMY_DETAIL", "TF_SHARP_TEXTURES", "TF_SMOOTH_TEXTURES",
            "TF_OCCLUSION_CULL", "TF_SMALL_OBJECTS", "TF_CULL_MARGIN", "TF_FPS_CAP", "TF_FRAME_RATE", "TF_FPS_LOCK",
            "TF_FRAME_PACING", "TF_NATIVE_BLOOM", "TF_NATIVE_BLOOM_STRENGTH", "TF_NATIVE_TONEMAP", "TF_NATIVE_TONE_STRENGTH",
            "TF_NATIVE_CLARITY", "TF_NATIVE_CLARITY_STRENGTH", "TF_NATIVE_SOFT_SUN", "TF_MOTION_TRAILS", "TF_SOFT_PARTICLES",
            "TF_FOG_STRENGTH"};

        enum class Mode { Pc, Ps2, Deck };
        constexpr Mode kModes[] = {Mode::Pc, Mode::Ps2, Mode::Deck};
        const char *wordOf(Mode m) { return m == Mode::Ps2 ? "ps2" : m == Mode::Deck ? "deck" : "pc"; }
        const char *nameOf(Mode m) { return m == Mode::Ps2 ? "PS2" : m == Mode::Deck ? "Steam Deck" : "PC"; }

        bool g_available = false;
        Mode g_mode = Mode::Pc;
        fs::path g_base; // the PC mode's file

        // The modes the menu offers here: Steam Deck where there may be one.
        int modesHere() { return deck::possible() || g_mode == Mode::Deck ? 3 : 2; }

        std::string trim(const std::string &s)
        {
            const size_t a = s.find_first_not_of(" \t\r\n");
            return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
        }

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        std::string variable(const char *name)
        {
            const char *v = std::getenv(name);
            return v ? trim(v) : std::string();
        }

        void setVariable(const char *name, const std::string &value)
        {
#if defined(_WIN32)
            _putenv_s(name, value.c_str()); // (an empty value removes it; the new process's environment is this one's)
#else
            if (value.empty())
                unsetenv(name);
            else
                setenv(name, value.c_str(), 1);
#endif
        }

        fs::path modeFile() { return g_base.parent_path() / "play_mode.txt"; }
        fs::path fileOf(Mode m)
        {
            return m == Mode::Pc ? g_base
                                 : g_base.parent_path() / (g_base.stem().string() + "_" + wordOf(m) + g_base.extension().string());
        }

        // A line's variable ("" for a comment or a line without one), as ps2_settings reads them.
        std::string keyOf(const std::string &line)
        {
            const std::string t = trim(line);
            const size_t equals = t.find('=');
            return t.empty() || t[0] == '#' || t[0] == ';' || equals == std::string::npos ? std::string() : trim(t.substr(0, equals));
        }

        std::vector<std::string> readLines(const fs::path &file)
        {
            std::vector<std::string> lines;
            std::ifstream in(file);
            for (std::string line; std::getline(in, line);)
                lines.push_back(line);
            return lines;
        }

        // Written beside the file, then put in its place: a file half written is never the one in use.
        bool writeLines(const fs::path &file, const std::vector<std::string> &lines)
        {
            const fs::path temporary = file.string() + ".new";
            {
                std::ofstream out(temporary, std::ios::trunc);
                for (const std::string &line : lines)
                    out << line << "\n";
                out.flush();
                if (!out)
                {
                    std::fprintf(stderr, "[play mode] cannot write %s\n", temporary.string().c_str());
                    return false;
                }
            }
            std::error_code error;
            fs::rename(temporary, file, error);
            if (error)
                std::fprintf(stderr, "[play mode] cannot write %s: %s\n", file.string().c_str(), error.message().c_str());
            return !error;
        }

        // A mode's file with its first values: `personal` is the file its screen, volume, language and buttons come from.
        // The Steam Deck mode's first file (`personal` the PC mode's) takes everything the player set there but kDeckOwn.
        std::vector<std::string> firstValues(Mode mode, const fs::path &personal)
        {
            const bool ps2 = mode == Mode::Ps2, onDeck = mode == Mode::Deck;
            std::vector<std::string> lines;
            if (onDeck)
                lines = {"# The Steam Deck mode's settings (F1 > Display > Modo), a VARIABLE=value a line. The PC mode's are in " +
                             g_base.filename().string() + ".",
                         "# The screen is not here: the mode chooses it (the Deck's own 1280x800, or the monitor or TV connected)."};
            else if (ps2)
                lines = {"# The PS2 mode's settings (F1 > Display > Modo), a VARIABLE=value a line. The PC mode's are in " +
                             g_base.filename().string() + ".",
                         "# Changes made in F1 while playing in this mode are kept here."};
            else
                lines = {"# The game's settings (F1 while playing), a VARIABLE=value a line: any variable of",
                         "# README.md or docs/DEBUGGING.md can go here too. One set when the game is started wins."};
            const auto section = [&](const std::string &title)
            {
                lines.push_back("");
                lines.push_back("# " + title);
            };
            if (ps2)
                for (const Part &part : ps2Values())
                {
                    section(part.title);
                    for (const Value &v : part.values)
                        lines.push_back(std::string(v.key) + "=" + v.value);
                }
            const std::vector<std::string> before = readLines(personal);
            const auto among = [](const auto &list, const std::string &key)
            { return std::find(std::begin(list), std::end(list), key) != std::end(list); };
            const auto done = [](const std::string &key) { return key.size() > 5u && key.compare(key.size() - 5u, 5u, "_DONE") == 0; };
            std::vector<std::string> taken; // (the variables already in the new file)
            if (onDeck && personal == g_base)
            {
                section("From the PC mode, as it was when this file was made");
                for (const std::string &line : before)
                    if (const std::string key = keyOf(line); !key.empty() && !among(kDeckOwn, key) && !done(key) && !among(taken, key))
                    {
                        lines.push_back(trim(line));
                        taken.push_back(key);
                    }
            }
            section("The options the game keeps in its saves, this mode's own");
            if (!among(taken, kInvertY))
                lines.push_back(std::string(kInvertY) + (ps2 ? "=yes" : "=no"));
            for (const Value &v : kGameOptions)
                if (!among(taken, v.key))
                    lines.push_back(std::string(v.key) + "=" + v.value);
            std::vector<std::string> kept, marks;
            for (const std::string &line : before)
            {
                const std::string key = keyOf(line);
                if (among(taken, key) || (onDeck && among(kDeckOwn, key)))
                    continue;
                if (among(kPersonal, key))
                    kept.push_back(trim(line));
                else if (mode == Mode::Pc && done(key))
                    marks.push_back(trim(line)); // (laptop_reset's and ultra_migrate's: a file they looked at is not looked at again)
            }
            if (!marks.empty())
            {
                section("Done once for this file");
                lines.insert(lines.end(), marks.begin(), marks.end());
            }
            if (!kept.empty())
            {
                section("The screen, the volume, the language and the controller's buttons");
                lines.insert(lines.end(), kept.begin(), kept.end());
            }
            return lines;
        }

        // The PS2 mode's first values that came after its file was made, put in it: once each (a line says so - the value the
        // player gives it later may be the row's own first one, which the file does not keep).
        void addLaterValues(const fs::path &file)
        {
            constexpr const char *kLater[] = {"TF_LANDING_DUST"};
            const std::vector<std::string> before = readLines(file);
            std::vector<std::string> lines = before;
            for (const char *key : kLater)
            {
                const std::string mark = std::string("# Added later, once: ") + key;
                bool there = false;
                for (const std::string &line : before)
                    there = there || trim(line) == mark || keyOf(line) == key;
                if (there)
                    continue;
                for (const Part &part : ps2Values())
                    for (const Value &v : part.values)
                        if (std::string(v.key) == key)
                        {
                            lines.push_back(mark);
                            lines.push_back(std::string(v.key) + "=" + v.value);
                        }
            }
            if (!before.empty() && lines.size() != before.size())
                writeLines(file, lines);
        }

        // `mode`'s file set back to its first values, the one there kept as <file>.bak-restaurar.
        void resetFile(Mode mode)
        {
            const fs::path file = fileOf(mode);
            std::error_code error;
            const bool there = fs::exists(file, error);
            const std::vector<std::string> lines = firstValues(mode, there ? file : g_base);
            if (there)
            {
                fs::copy_file(file, file.string() + ".bak-restaurar", fs::copy_options::overwrite_existing, error);
                if (error)
                {
                    std::fprintf(stderr, "[play mode] no copy of %s could be kept (%s): it stays as it is\n", file.string().c_str(),
                                 error.message().c_str());
                    return;
                }
            }
            if (writeLines(file, lines))
                std::fprintf(stderr, "[play mode] %s: back to its first values\n", file.string().c_str());
        }
    }

    void begin()
    {
        std::string base = variable(kBaseVariable);
        if (base.empty())
        {
            const char *given = std::getenv(kFileVariable);
            base = given ? trim(given) : "settings.ini";
            if (base.empty() || base == "0" || lower(base) == "none")
                return; // (no settings file: no modes)
        }
        std::error_code error;
        g_base = fs::absolute(base, error);
        if (error)
            return;
        g_available = true;
        setVariable(kBaseVariable, g_base.string());
        setVariable(kFileVariable, g_base.string());
    }

    void select()
    {
        const std::string next = lower(variable(kNextVariable)), only = lower(variable("TF_PLAY_MODE"));
        const bool reset = variable(kResetVariable) == "1";
        // (each is for this start alone: a later restart must not find them)
        setVariable(kNextVariable, "");
        setVariable(kResetVariable, "");
        if (!g_available)
            return;
        if (variable(kFileVariable) != g_base.string())
        {
            g_available = false; // (a play recording's replay took the settings file away since: no modes)
            return;
        }
        const auto known = [](const std::string &word, Mode &mode)
        {
            for (const Mode m : kModes)
                if (word == wordOf(m))
                {
                    mode = m;
                    return true;
                }
            return false;
        };
        std::error_code error;
        Mode mode = Mode::Pc;
        if (known(next, mode))
        {
            setVariable("TF_PLAY_MODE", ""); // (the mode asked for in the menu, over the one the game was first started in)
            writeLines(modeFile(), {wordOf(mode)});
        }
        else if (known(only, mode))
        {
        }
        else if (deck::isDeck() && !fs::exists(fileOf(Mode::Deck), error))
        {
            mode = Mode::Deck; // (the first start on a Deck, whatever mode the folder came in)
            writeLines(modeFile(), {wordOf(mode)});
        }
        else
        {
            for (const std::string &line : readLines(modeFile()))
                known(lower(trim(line)), mode);
            if (mode == Mode::Deck && !deck::possible())
                mode = Mode::Pc; // (the folder taken to a PC: the word stays for the Deck)
        }
        g_mode = mode;
        if (reset)
            resetFile(g_mode);
        const fs::path file = fileOf(g_mode);
        if (g_mode != Mode::Pc && !fs::exists(file, error))
        {
            if (!writeLines(file, firstValues(g_mode, g_base)))
            {
                g_mode = Mode::Pc; // (its file could not be made: the PC mode, not another mode with the PC's settings)
                return;
            }
            std::fprintf(stderr, "[play mode] %s made: the %s mode's first values\n", file.string().c_str(), nameOf(g_mode));
        }
        if (g_mode == Mode::Ps2)
            addLaterValues(file);
        if (g_mode != Mode::Pc)
            setVariable(kFileVariable, file.string());
        std::fprintf(stderr, "[play mode] %s\n", nameOf(g_mode));
    }

    bool available() { return g_available; }
    bool ps2() { return g_mode == Mode::Ps2; }
    bool deck() { return g_mode == Mode::Deck; }

    std::vector<std::pair<const char *, const char *>> ps2Picture()
    {
        std::vector<std::pair<const char *, const char *>> out;
        for (const Value &v : ps2Values().front().values)
            out.emplace_back(v.key, v.value);
        return out;
    }

    const char *headerText()
    {
        return !g_available ? "" : g_mode == Mode::Ps2 ? "MODO PS2" : g_mode == Mode::Deck ? "MODO STEAM DECK" : "MODO PC";
    }

#if defined(PS2X_ENABLE_DEBUG_UI)
    namespace
    {
        enum class Ask { Nothing, Switch, Reset };
        Ask g_ask = Ask::Nothing;
        Mode g_askMode = Mode::Pc; // (the mode asked for, while the question is up)
        bool g_focusYes = false, g_focusRow = false; // (the pad: to the question's button as it comes up, to the row when it goes)
        bool g_leaving = false; // the restart was asked for

        void leave(PS2Runtime &runtime, Mode to, bool reset)
        {
            // The game's own options as they are now, into this mode's file: the other mode's saves will bring other ones. Not
            // when this mode goes back to its first values: they are part of them.
            if (!reset)
                pc_settings_row::keepGameOptions(runtime.memory().getRDRAM());
            setVariable(kNextVariable, wordOf(to));
            setVariable(kResetVariable, reset ? "1" : "");
            g_leaving = true;
            std::fprintf(stderr, "[play mode] %s the %s mode: the game starts again\n", reset ? "first values of" : "to", nameOf(to));
            ps2_settings::restartNow(runtime);
        }
    }

    void frame(PS2Runtime &runtime)
    {
        // TF_PLAY_MODE_AT=<vblank>[,<vblank>...] (tests): the next mode at each of those VBlanks, as the menu's row does it.
        // The ones done are taken out of the variable: the game that starts again goes on with the next.
        if (g_available && !g_leaving && !ps2_settings::restarting())
            if (const std::string plan = variable("TF_PLAY_MODE_AT"); !plan.empty())
                if (runtime.eeScheduler().currentVSyncTick() >= std::strtoull(plan.c_str(), nullptr, 10))
                {
                    const size_t comma = plan.find(',');
                    setVariable("TF_PLAY_MODE_AT", comma == std::string::npos ? std::string() : plan.substr(comma + 1));
                    leave(runtime, kModes[(static_cast<int>(g_mode) + 1) % modesHere()], false);
                }
        // The restart was not made (a movie, a loading screen: ps2_settings::restartMessage tells the player): the next
        // restart, for a setting, must not change the mode.
        if (g_leaving && !ps2_settings::restarting() && !ps2_settings::restartMessage().empty())
        {
            g_leaving = false;
            setVariable(kNextVariable, "");
            setVariable(kResetVariable, "");
            std::fprintf(stderr, "[play mode] the game was not started again: still the %s mode\n", nameOf(g_mode));
        }
    }

    void drawRows(PS2Runtime &runtime)
    {
        if (!g_available)
            return;
        const bool busy = ps2_settings::restarting();
        menu_style::heading("Modo de juego");
        const int now = static_cast<int>(g_mode);
        const int shown = g_ask == Ask::Switch ? static_cast<int>(g_askMode) : now;
        std::vector<std::string> names;
        for (int i = 0; i < modesHere(); ++i)
            names.push_back(nameOf(kModes[i]));
        if (std::exchange(g_focusRow, false))
            menu_style::navFocusNext();
        menu_style::nextRowAsks(); // (Left / Right go past a mode without asking about it)
        const int chosen = menu_style::choiceRow(
            "play-mode", "Modo", names, shown, !busy, nullptr,
            std::string("PC: el port con sus mejoras. PS2: lo m\xC3\xA1s parecido a la consola. ") +
                (names.size() > 2u ? "Steam Deck: pantalla, resoluci\xC3\xB3n y botones se ajustan solos a la consola o a la pantalla "
                                     "que conectes. "
                                   : "") +
                "Cada modo guarda sus propios ajustes; las partidas son las mismas. Al cambiar, el juego se reinicia y vuelve a donde "
                "estabas.");
        if (chosen >= 0 && chosen != shown)
        {
            g_ask = chosen == now ? Ask::Nothing : Ask::Switch;
            g_askMode = kModes[chosen];
            g_focusYes = g_ask == Ask::Switch;
        }
        if (busy)
            return;
        const float gap = menu_style::textSize() * 0.5f;
        const auto question = [&](const char *text, const char *yes)
        {
            ImGui::Dummy(ImVec2(0.0f, gap * 0.5f));
            ImGui::TextWrapped("%s", text);
            ImGui::Dummy(ImVec2(0.0f, gap * 0.5f));
            if (std::exchange(g_focusYes, false))
                menu_style::navFocusNext();
            const bool accepted = menu_style::button(yes, true);
            ImGui::Dummy(ImVec2(0.0f, gap * 0.25f)); // (one under the other: the pad goes up and down here)
            if (menu_style::button("Cancelar", false))
            {
                g_ask = Ask::Nothing;
                g_focusRow = true;
            }
            ImGui::Dummy(ImVec2(0.0f, gap));
            return accepted;
        };
        if (g_ask == Ask::Switch)
        {
            const std::string to = nameOf(g_askMode);
            if (question(("El juego se reinicia en modo " + to + " y vuelve a donde est\xC3\xA1s.").c_str(), ("Cambiar a " + to).c_str()))
            {
                g_ask = Ask::Nothing;
                leave(runtime, g_askMode, false);
            }
            return;
        }
        if (g_ask == Ask::Reset)
        {
            if (question((std::string("El modo ") + nameOf(g_mode) +
                          " vuelve a sus valores iniciales y el juego se reinicia donde est\xC3\xA1s. Los otros modos no cambian. "
                          "Se conservan pantalla, volumen, idioma y botones del mando.").c_str(),
                         "Restaurar"))
            {
                g_ask = Ask::Nothing;
                leave(runtime, g_mode, true);
            }
            return;
        }
        ImGui::Dummy(ImVec2(0.0f, gap * 0.5f));
        if (menu_style::button("Restaurar este modo", false))
        {
            g_ask = Ask::Reset;
            g_focusYes = true;
        }
        ImGui::Dummy(ImVec2(0.0f, gap));
    }
#else
    void frame(PS2Runtime &) {}
    void drawRows(PS2Runtime &) {}
#endif
}
