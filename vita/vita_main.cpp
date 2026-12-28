// The Vita build's entry. --wrap=main (program.cmake): the C library's start calls __wrap_main here, which gives the game
// what a PC gives it - a current folder with its files, its variables, a log - and then runs main().
//
// Everything lives in ux0:data/TransformersArmada:
//   settings.ini, mc0 / mc1, runs (logs)
//   game/      the disc's extracted files, copied there by the player (FMV may stay behind: TF_SKIP_FMV)
//   env.txt    (optional) KEY=value lines: variables for this run, as a PC's command line would set
// Before the game a page of text says what this console has (memory, plugins, files): the same text goes to the log.
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <malloc.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#if !defined(TF_ELF_NAME)
#define TF_ELF_NAME "SLES_523.88"
#endif

unsigned int g_ps2xNextThreadStack = 0u; // (ps2_runtime.cpp: the stack of the thread it makes next; 0: the usual)

extern "C"
{
    // The program's memory: the C library's heap (guest RAM, the GS, everything C++ makes) and the main thread's stack.
    int _newlib_heap_size_user = 208 * 1024 * 1024;
    unsigned int sceUserMainThreadStackSize = 2u * 1024u * 1024u; // (main()'s own locals take half a megabyte)

    int __real_main(int argc, char *argv[]);
    int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg);
    char *__real_getcwd(char *buffer, size_t size);

    // std::thread's threads with a stack of 1 MB (the C library's own are small), the game's with more (its calls nest on it),
    // each free to run on any of the program's three cores.
    struct TfThreadStart
    {
        void *(*start)(void *);
        void *arg;
    };
    static void *tfThreadMain(void *p)
    {
        const TfThreadStart s = *static_cast<TfThreadStart *>(p);
        std::free(p);
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_ALL);
        return s.start(s.arg);
    }
    int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg)
    {
        auto *s = static_cast<TfThreadStart *>(std::malloc(sizeof(TfThreadStart)));
        *s = {start, arg};
        pthread_attr_t own;
        pthread_attr_init(&own);
        const unsigned stack = g_ps2xNextThreadStack ? g_ps2xNextThreadStack : 1024u * 1024u;
        g_ps2xNextThreadStack = 0u;
        pthread_attr_setstacksize(&own, stack);
        // (attributes of the caller's without a stack size - miniaudio's - would mean 4 KB: its mixing overflowed them)
        size_t asked = 0u;
        if (attr && pthread_attr_getstacksize(attr, &asked) == 0 && asked < 256u * 1024u)
            pthread_attr_setstacksize(const_cast<pthread_attr_t *>(attr), 256u * 1024u);
        const int result = __real_pthread_create(thread, attr ? attr : &own, tfThreadMain, s);
        pthread_attr_destroy(&own);
        if (result != 0)
        {
            std::fprintf(stderr, "[vita] a thread with a stack of %u KB could not be made (%d)\n", stack >> 10, result);
            std::free(s);
        }
        return result;
    }

    // The current folder without its drive: "/data/..." - an absolute path to std::filesystem, and to the C library one on
    // the current folder's drive. ("ux0:/data/..." is a relative one to std::filesystem, which would put it after itself.)
    char *__wrap_getcwd(char *buffer, size_t size)
    {
        char *path = __real_getcwd(buffer, size);
        if (path)
            if (const char *colon = std::strchr(path, ':'))
                std::memmove(path, colon + 1, std::strlen(colon + 1) + 1);
        return path;
    }
}

namespace
{
    constexpr const char *kFolder = "ux0:/data/TransformersArmada";

    const char *text(const char *english, const char *spanish)
    {
        static const bool es = [] {
            bool found = false;
            int n = 0;
            if (SDL_Locale **list = SDL_GetPreferredLocales(&n))
            {
                found = n > 0 && list[0]->language && std::strcmp(list[0]->language, "es") == 0;
                SDL_free(list);
            }
            return found;
        }();
        return es ? spanish : english;
    }

    // ---- a page of text, straight on the screen: SDL's 8 x 8 letters through its software renderer (no window, no GPU) ----
    class Page
    {
    public:
        Page()
        {
            m_block = sceKernelAllocMemBlock("tf page", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, (kPitch * 544u * 4u + 0x3FFFFu) & ~0x3FFFFu, nullptr);
            if (m_block < 0 || sceKernelGetMemBlockBase(m_block, &m_base) < 0)
                return;
            m_surface = SDL_CreateSurface(960, 544, SDL_PIXELFORMAT_ABGR8888);
            m_renderer = m_surface ? SDL_CreateSoftwareRenderer(m_surface) : nullptr;
            show();
        }
        ~Page()
        {
            if (m_renderer)
                SDL_DestroyRenderer(m_renderer);
            SDL_DestroySurface(m_surface);
            // (its 2 MB of video memory stay: the screen shows them until the game's first picture, and Vita3K goes on
            // reading them after sceDisplaySetFrameBuf(nullptr))
        }
        // (0 white, 1 green, 2 yellow, 3 red, 4 grey)
        void line(int colour, const char *format, ...) __attribute__((format(printf, 3, 4)))
        {
            char s[256];
            va_list args;
            va_start(args, format);
            std::vsnprintf(s, sizeof(s), format, args);
            va_end(args);
            std::fprintf(stderr, "[vita] %s\n", s);
            std::fflush(stderr);
            m_lines.push_back({colour, s});
            show();
        }

    private:
        static constexpr unsigned kPitch = 960u;
        struct Line
        {
            int colour;
            std::string text;
        };
        void show()
        {
            if (!m_renderer)
                return;
            SDL_SetRenderDrawColor(m_renderer, 12, 14, 24, 255);
            SDL_RenderClear(m_renderer);
            SDL_SetRenderScale(m_renderer, 1.5f, 1.5f);
            static const uint8_t kColours[5][3] = {{235, 235, 235}, {110, 230, 120}, {250, 215, 90}, {255, 110, 100}, {150, 155, 170}};
            float y = 10.0f;
            for (const Line &l : m_lines)
            {
                const uint8_t *c = kColours[l.colour];
                SDL_SetRenderDrawColor(m_renderer, c[0], c[1], c[2], 255);
                SDL_RenderDebugText(m_renderer, 12.0f, y, l.text.c_str());
                y += 11.0f;
            }
            SDL_RenderPresent(m_renderer);
            for (int row = 0; row < 544; ++row)
                std::memcpy(static_cast<uint8_t *>(m_base) + static_cast<size_t>(row) * kPitch * 4u,
                            static_cast<const uint8_t *>(m_surface->pixels) + static_cast<size_t>(row) * m_surface->pitch, 960u * 4u);
            SceDisplayFrameBuf frame{};
            frame.size = sizeof(frame);
            frame.base = m_base;
            frame.pitch = kPitch;
            frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
            frame.width = 960;
            frame.height = 544;
            sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
            sceDisplayWaitVblankStart();
        }
        SceUID m_block = -1;
        void *m_base = nullptr;
        SDL_Surface *m_surface = nullptr;
        SDL_Renderer *m_renderer = nullptr;
        std::vector<Line> m_lines;
    };

    bool exists(const char *path)
    {
        SceIoStat s{};
        return sceIoGetstat(path, &s) >= 0;
    }

    bool mentions(const char *file, const char *word) // (a plugin's name in taiHEN's list, not commented out)
    {
        std::ifstream in(file);
        for (std::string l; std::getline(in, l);)
            if (l.empty() || l[0] != '#')
                if (l.find(word) != std::string::npos)
                    return true;
        return false;
    }

    uint32_t waitButtons(uint32_t wanted)
    {
        SceCtrlData pad{};
        for (;;)
        {
            sceCtrlPeekBufferPositive(0, &pad, 1);
            if (!(pad.buttons & wanted))
                break;
            sceKernelDelayThread(20000);
        }
        for (;;)
        {
            sceCtrlPeekBufferPositive(0, &pad, 1);
            if (const uint32_t down = pad.buttons & wanted)
                return down;
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
            sceKernelDelayThread(20000);
        }
    }

    // What this console has: said, and logged. False: the game cannot start (its files are not there).
    bool examine(Page &page)
    {
        page.line(0, "Transformers Armada - PS Vita (%s)", text("test build", "version de prueba"));
        page.line(4, "%s", kFolder);
        SceKernelFwInfo fw{};
        fw.size = sizeof(fw);
        sceKernelGetSystemSwVersion(&fw);
        const int model = sceKernelGetModelForCDialog();
        page.line(0, "%s: %s  firmware %s", text("Console", "Consola"), model == 0x20000 ? "PlayStation TV" : "PS Vita", fw.versionString);
        SceKernelFreeMemorySizeInfo memory{};
        memory.size = sizeof(memory);
        sceKernelGetFreeMemorySize(&memory);
        page.line(memory.size_user >= 40 * 1024 * 1024 ? 1 : 3, "%s: %d MB + %d MB %s (+ %d MB %s)", text("Free memory", "Memoria libre"),
                  memory.size_user >> 20, memory.size_cdram >> 20, text("video", "de video"), _newlib_heap_size_user >> 20,
                  text("the game's own", "ya del juego"));
        const bool compiler = exists("ur0:data/libshacccg.suprx") || exists("ur0:data/external/libshacccg.suprx");
        page.line(compiler ? 1 : 2, "libshacccg.suprx: %s", compiler ? text("yes", "si") : text("no (needed later, for the 3D)", "no (hara falta mas adelante, para el 3D)"));
        const bool bridge = mentions("ur0:tai/config.txt", "kubridge") || mentions("ux0:tai/config.txt", "kubridge");
        page.line(bridge ? 1 : 2, "kubridge.skprx: %s", bridge ? text("yes", "si") : text("no (not needed for now)", "no (por ahora no hace falta)"));

        page.line(0, "%s", "");
        page.line(0, "%s:", text("The game's files (game folder)", "Archivos del juego (carpeta game)"));
        struct Wanted
        {
            const char *name;
            bool must;
        };
        static const Wanted kWanted[] = {{TF_ELF_NAME, true}, {"TFA.ZIP", true}, {"TFA2.ZIP", true}, {"TA_XTRAS.ZIP", true},
                                         {"SOUNDE.ZIP", true}, {"IOP", true}, {"SOUND", true}, {"FMV", false}};
        bool ready = true;
        for (const Wanted &w : kWanted)
        {
            const bool there = exists((std::string(kFolder) + "/game/" + w.name).c_str());
            ready &= there || !w.must;
            page.line(there ? 1 : w.must ? 3 : 2, "  %-14s %s", w.name,
                      there ? "OK" : w.must ? text("MISSING", "FALTA") : text("not there (black ones will do)", "no esta (vale: iran en negro)"));
        }
        page.line(0, "%s", "");
        return ready;
    }

    // The game stops with its fatal error screen when a film's file is not on the disc. Those left behind get a short black
    // one in their place (app0:films/black.pss; their names: app0:films/names.txt), a real one is never touched.
    void fillFilms(Page &page)
    {
        const auto whole = [](const char *path) {
            std::string all;
            if (const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0); f >= 0)
            {
                char part[8192];
                for (int n; (n = sceIoRead(f, part, sizeof(part))) > 0;)
                    all.append(part, static_cast<size_t>(n));
                sceIoClose(f);
            }
            return all;
        };
        const std::string names = whole("app0:films/names.txt"), black = whole("app0:films/black.pss");
        int made = 0, failed = 0;
        for (size_t at = 0; at < names.size() && !black.empty();)
        {
            const size_t end = std::min(names.find('\n', at), names.size());
            const std::string path = std::string(kFolder) + "/game/" + names.substr(at, end - at);
            const bool named = end > at;
            at = end + 1;
            if (!named || exists(path.c_str()))
                continue;
            for (size_t cut = std::strlen(kFolder) + 6u; (cut = path.find('/', cut)) != std::string::npos; ++cut)
                sceIoMkdir(path.substr(0, cut).c_str(), 0777);
            const SceUID f = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
            const bool done = f >= 0 && sceIoWrite(f, black.data(), black.size()) == static_cast<int>(black.size());
            if (f >= 0)
                sceIoClose(f);
            (done ? made : failed)++;
        }
        if (made || failed)
            page.line(failed ? 2 : 1, text("%d missing movies filled with a black one (%d could not be)", "%d videos que faltan, rellenados con uno negro (%d sin poder)"), made, failed);
    }

    void setDefault(const char *name, const char *value) { setenv(name, value, 0); }

    int g_folder = -1; // (0: the folder is the current one)

    // Before the program's own constructors, several of which read their variables: the folder, the log, the variables.
    // (C only here. 102: after the threads library's own start, 101.)
    __attribute__((constructor(102))) void prepare()
    {
        sceIoMkdir("ux0:/data", 0777);
        sceIoMkdir(kFolder, 0777);
        sceIoMkdir("ux0:/data/TransformersArmada/game", 0777);
        sceIoMkdir("ux0:/data/TransformersArmada/runs", 0777);
        sceIoMkdir("ux0:/data/TransformersArmada/runs/temp", 0777);
        g_folder = chdir(kFolder);
        // (everything to one log, from here on: the game's own - self_log.cpp - leaves a redirected stderr alone)
        std::freopen("runs/vita.txt", "w", stderr);
        std::freopen("runs/vita_out.txt", "w", stdout);
        std::setvbuf(stderr, nullptr, _IOLBF, 1024);

        setDefault("PS2X_PLATFORM", "sdl3");
        setDefault("PS2X_WINDOW", "960x544");
        setDefault("PS2X_MOUSE", "0");
        setDefault("PS2X_GAMEPAD_BACKEND", "glfw"); // (every pad through SDL)
        setDefault("PS2X_GUEST_RAM_MB", "32");
        setDefault("TF_PLAY_MODE", "ps2");          // (the console's own frame rate, picture and effects)
        setDefault("TF_SKIP_FMV", "1");
        setDefault("TF_LOW_END", "1");
        setDefault("PS2X_GS_THREADS", "0"); // (three cores: the game, VU1 and the GS - none left to help the GS)
        setDefault("PS2X_GS_SKIP_FRAMES", "60"); // (the picture is drawn by the processor, far behind the game: it leaves frames out)
        setDefault("TF_NATIVE_SOUND_READER_RAM_MB", "256");
        setDefault("TF_NATIVE_SOUND_READER_CACHE_MB", "8");
        setDefault("TF_DRIVER_WARN_BOX", "0");
        setDefault("TF_UPDATE_CHECK", "0");
        setDefault("TF_DISCORD", "0");
        setDefault("PS2X_EE_STATS", "1");
        setDefault("PS2X_SHOW_FPS", "1");
        setDefault("TF_SELF_LOG", "0"); // (this one already)
        setDefault("TF_LOG_UNBUFFERED", "1"); // (each line written at once: the last one before a crash is in it)
        setenv("TMPDIR", "/data/TransformersArmada/runs/temp", 1);
        setenv("HOME", "/data/TransformersArmada", 1);
        // The player's own for this run (env.txt), over these.
        if (FILE *f = std::fopen("env.txt", "r"))
        {
            char line[512];
            while (std::fgets(line, sizeof(line), f))
            {
                line[std::strcspn(line, "\r\n")] = '\0';
                if (char *eq = std::strchr(line, '='); eq && eq != line && line[0] != '#')
                {
                    *eq = '\0';
                    setenv(line, eq + 1, 1);
                    std::fprintf(stderr, "[vita] env.txt: %s=%s\n", line, eq + 1);
                }
            }
            std::fclose(f);
        }
        setenv("TRANSFORMERS_GAME_DIR", "/data/TransformersArmada/game", 1);
    }
}

// Every ten seconds, for the log: that the program lives, and its memory.
static int tfWatch(SceSize, void *)
{
    size_t most = 0;
    for (unsigned seconds = 0;; seconds += 10)
    {
        const struct mallinfo m = mallinfo();
        most = std::max(most, static_cast<size_t>(m.uordblks));
        SceKernelFreeMemorySizeInfo memory{};
        memory.size = sizeof(memory);
        sceKernelGetFreeMemorySize(&memory);
        std::fprintf(stderr, "[vita] %u s: heap %u MB used (%u at most) of %u; outside it %d MB free, %d MB of video memory\n", seconds,
                     static_cast<unsigned>(static_cast<size_t>(m.uordblks) >> 20), static_cast<unsigned>(most >> 20),
                     static_cast<unsigned>(_newlib_heap_size_user >> 20), memory.size_user >> 20, memory.size_cdram >> 20);
        std::fflush(stderr);
        sceKernelDelayThread(10 * 1000 * 1000);
    }
    return 0;
}

extern "C" int __wrap_main(int, char *[])
{
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_ALL);

    {
        Page page;
        const bool ready = examine(page);
        if (g_folder != 0)
            page.line(3, "%s", text("The folder cannot be opened", "No se puede abrir la carpeta"));
        if (!ready || g_folder != 0)
        {
            page.line(3, "%s", text("Copy the PC's \"game\" folder there, then start again.", "Copia ahi la carpeta \"game\" del PC y vuelve a abrir."));
            page.line(0, "%s", text("X: leave", "X: salir"));
            waitButtons(SCE_CTRL_CROSS);
            sceKernelExitProcess(0);
        }
        page.line(0, "%s", text("X: start the game     O: leave", "X: arrancar el juego     O: salir"));
        page.line(4, "%s", text("(the log: runs/vita.txt)", "(el registro: runs/vita.txt)"));
        // (TF_VITA_START=1 in env.txt: no waiting - for a run nobody watches)
        if (const char *start = std::getenv("TF_VITA_START"); !(start && *start == '1'))
            if (waitButtons(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE) & SCE_CTRL_CIRCLE)
                sceKernelExitProcess(0);
        fillFilms(page);
        page.line(1, "%s", text("Starting...", "Arrancando..."));
    }

    if (const SceUID watch = sceKernelCreateThread("tf watch", tfWatch, 0x10000100, 32 * 1024, 0, 0, nullptr); watch >= 0)
        sceKernelStartThread(watch, 0, nullptr);
    SDL_SetMainReady(); // (this is the program's own way in, not SDL's)
    char name[] = "/data/TransformersArmada/TransformersRecomp";
    char *argv[] = {name, nullptr};
    const int code = __real_main(1, argv);
    std::fflush(nullptr);
    sceKernelExitProcess(code);
    return code;
}
