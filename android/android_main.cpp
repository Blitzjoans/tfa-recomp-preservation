// The Android build's entry: SDL's activity (android/java) loads libmain.so and calls SDL_main on a thread of its own. This
// file gives the game what a PC gives it - a current folder with its files, its variables, a log - and then runs main().
//
// Everything lives in the app's own folder on the shared storage, which a PC sees over USB (no permission needed):
//   Android/data/<the app>/files/      the game folder: settings.ini, Saves, mc0 / mc1, runs (logs)
//                               game/  the disc's files, copied there from its image by the setup screen (setup_screen.h)
//   env.txt                            (optional) KEY=value lines: variables for this run, as a PC's command line would set
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#include <unwind.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "camera_mode.h"
#include "film_player.h"
#include "mod_menu.h"
#include "phone.h"
#include "setup_screen.h"
#include "runtime/ps2_android.h"
#include "runtime/ps2_platform.h"

std::string gpuReport(); // (gpu_check.cpp)
std::string androidText(const char *english, const char *french, const char *spanish, const char *german, const char *italian); // (the same)
extern int gameMain(int argc, char *argv[]) __asm__("main"); // (main.cpp's: C++ has no other way to name it)

#if !defined(TF_ELF_NAME)
#define TF_ELF_NAME "SLUS_206.68"
#endif

namespace fs = std::filesystem;

namespace
{
    constexpr const char *kTag = "TransformersArmada";
    std::string g_folder; // the app's files folder
    std::string g_crashFile;

    // ---- the log: what the game writes to stderr goes to runs/play_<date>.err (self_log.cpp), and here to logcat too ----
    // (the start's own lines, before the game's log is open)
    void say(const char *text)
    {
        __android_log_write(ANDROID_LOG_INFO, kTag, text);
        std::fprintf(stderr, "%s\n", text);
    }

    // ---- a crash: its signal and the return addresses into runs/crash.txt (and logcat), then Android's own handler ----
    struct sigaction g_before[NSIG];

    struct Frames
    {
        uintptr_t pc[64];
        int n = 0;
    };

    _Unwind_Reason_Code onFrame(_Unwind_Context *context, void *arg)
    {
        Frames &f = *static_cast<Frames *>(arg);
        if (f.n == 64)
            return _URC_END_OF_STACK;
        if (const uintptr_t pc = _Unwind_GetIP(context))
            f.pc[f.n++] = pc;
        return _URC_NO_REASON;
    }

    void line(FILE *f, const char *text)
    {
        __android_log_write(ANDROID_LOG_ERROR, kTag, text);
        if (f)
            std::fprintf(f, "%s\n", text);
    }

    void address(FILE *f, const char *what, uintptr_t pc)
    {
        char text[512];
        Dl_info info{};
        if (dladdr(reinterpret_cast<void *>(pc), &info) && info.dli_fname)
        {
            const char *file = std::strrchr(info.dli_fname, '/');
            std::snprintf(text, sizeof(text), "%s %s+0x%llx %s", what, file ? file + 1 : info.dli_fname,
                          static_cast<unsigned long long>(pc - reinterpret_cast<uintptr_t>(info.dli_fbase)), info.dli_sname ? info.dli_sname : "");
        }
        else
            std::snprintf(text, sizeof(text), "%s 0x%llx", what, static_cast<unsigned long long>(pc));
        line(f, text);
    }

    void onCrash(int sig, siginfo_t *info, void *context)
    {
        static std::atomic<bool> once{false};
        if (!once.exchange(true))
        {
            FILE *f = std::fopen(g_crashFile.c_str(), "w");
            char text[256], thread[32] = {};
            pthread_getname_np(pthread_self(), thread, sizeof(thread));
            std::snprintf(text, sizeof(text), "[crash] signal %d (code %d) at address %p, thread %s", sig, info ? info->si_code : 0,
                          info ? info->si_addr : nullptr, thread);
            line(f, text);
            const auto *u = static_cast<const ucontext_t *>(context);
            address(f, "pc", static_cast<uintptr_t>(u->uc_mcontext.pc));
            address(f, "lr", static_cast<uintptr_t>(u->uc_mcontext.regs[30]));
            Frames frames;
            _Unwind_Backtrace(onFrame, &frames);
            for (int i = 0; i < frames.n; ++i)
                address(f, "  #", frames.pc[i]);
            if (f)
                std::fclose(f);
            alarm(5); // (the log's last lines out, unless this thread stopped inside its lock: the process ends then)
            std::fflush(nullptr);
            alarm(0);
        }
        sigaction(sig, &g_before[sig], nullptr);
        // (returned to the same instruction: it fails again, in Android's own handler - its report, and the process ends)
    }

    void watchCrashes()
    {
        static uint8_t stack[64 * 1024];
        stack_t alt{};
        alt.ss_sp = stack;
        alt.ss_size = sizeof(stack);
        sigaltstack(&alt, nullptr);
        struct sigaction a{};
        a.sa_sigaction = onCrash;
        a.sa_flags = SA_SIGINFO | SA_ONSTACK;
        for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
            sigaction(sig, &a, &g_before[sig]);
    }

    // ---- variables ----
    void setDefault(const char *name, const char *value) { setenv(name, value, 0); }

    void readVariables(const fs::path &file)
    {
        std::ifstream in(file);
        for (std::string l; std::getline(in, l);)
        {
            while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
                l.pop_back();
            const size_t eq = l.find('=');
            if (l.empty() || l[0] == '#' || eq == std::string::npos || eq == 0)
                continue;
            setenv(l.substr(0, eq).c_str(), l.c_str() + eq + 1, 1);
        }
    }

    // A file of the APK's assets into the app's folder, unless it is there already (newer: the APK's takes its place when it is
    // another size, for what is the app's and not the player's).
    void fromAssets(const char *name, bool newer = false)
    {
        std::error_code ec;
        if (fs::exists(name, ec) && !newer)
            return;
        size_t size = 0;
        if (void *data = SDL_LoadFile(name, &size))
        {
            if (!fs::exists(name, ec) || fs::file_size(name, ec) != size)
                std::ofstream(name, std::ios::binary).write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
            SDL_free(data);
        }
    }

    // ---- the activity (android/java/.../GameActivity.java): static void leave(boolean again) ----
    void leave(bool again)
    {
        std::fflush(nullptr);
        auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
        auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (env && activity)
        {
            jclass c = env->GetObjectClass(activity);
            if (jmethodID m = env->GetStaticMethodID(c, "leave", "(Z)V"))
                env->CallStaticVoidMethod(c, m, again ? JNI_TRUE : JNI_FALSE);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            // (it ends the process on Android's main thread: this one waits for that)
            std::this_thread::sleep_for(std::chrono::seconds(3));
        }
        _exit(0);
    }

    // The game started again (a setting that needs it): its variables kept for the new process, which reads them first.
    bool g_again = false;
    fs::path againFile() { return fs::path(g_folder) / "runs" / "temp" / "again.env"; }

    bool startAgain(const std::vector<std::string> &variables)
    {
        std::error_code ec;
        fs::create_directories(againFile().parent_path(), ec);
        std::ofstream out(againFile(), std::ios::binary);
        for (const std::string &v : variables)
            if (v.rfind("TF_", 0) == 0 || v.rfind("PS2X_", 0) == 0)
                out << v << '\n';
        g_again = static_cast<bool>(out.flush());
        return g_again;
    }

    // The app left the screen or is back (SDL's events, seen as they are made: its event loop then stands still).
    bool onEvent(void *, SDL_Event *e)
    {
        if (e->type == SDL_EVENT_DID_ENTER_BACKGROUND || e->type == SDL_EVENT_WILL_ENTER_FOREGROUND)
        {
            const bool away = e->type == SDL_EVENT_DID_ENTER_BACKGROUND;
            ps2_android::background.store(away, std::memory_order_release);
            say(away ? "[android] off the screen: the game waits" : "[android] on the screen again");
        }
        return true;
    }

    void message(const std::string &title, const std::string &text)
    {
        say(text.c_str());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title.c_str(), text.c_str(), nullptr);
    }
}

// The game's end (main.cpp, which never returns: its threads are still there).
void androidLeave()
{
    __android_log_print(ANDROID_LOG_INFO, kTag, "the game ended%s", g_again ? ", to start again" : "");
    leave(g_again);
}

// The screen's density: pixels in one of Android's density-independent ones (menu_style.cpp's text).
float androidDensity()
{
    SDL_Window *w = static_cast<SDL_Window *>(ps2_platform::sdlWindow());
    return w ? SDL_GetWindowDisplayScale(w) : 0.0f;
}

// The screen's refresh, asked for by the frame rate limit (screen_rate.cpp, once a second, the window's thread).
int androidScreenRate(int limit)
{
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity)
        return 0;
    jint rate = 0;
    jclass c = env->GetObjectClass(activity);
    if (jmethodID m = env->GetStaticMethodID(c, "screenRate", "(I)I"))
        rate = env->CallStaticIntMethod(c, m, static_cast<jint>(limit));
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        rate = 0;
    }
    // (said in the log each time it changes: what was asked for, the screen's own mode, the rate the app is given)
    if (jmethodID m = env->GetStaticMethodID(c, "screenText", "()Ljava/lang/String;"))
    {
        if (auto text = static_cast<jstring>(env->CallStaticObjectMethod(c, m)); text && !env->ExceptionCheck())
        {
            static std::string told;
            if (const char *now = env->GetStringUTFChars(text, nullptr))
            {
                if (told != now)
                {
                    told = now;
                    std::fprintf(stderr, "[screen] %s\n", now);
                }
                env->ReleaseStringUTFChars(text, now);
            }
            env->DeleteLocalRef(text);
        }
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    // (the same of the keyboard and the mouse connected: which they are, and whether what they send reaches the game)
    if (jmethodID m = env->GetStaticMethodID(c, "deskText", "()Ljava/lang/String;"))
    {
        if (auto text = static_cast<jstring>(env->CallStaticObjectMethod(c, m)); text && !env->ExceptionCheck())
        {
            static std::string told;
            if (const char *now = env->GetStringUTFChars(text, nullptr))
            {
                if (told != now)
                {
                    told = now;
                    std::fprintf(stderr, "[desk] %s\n", *now ? now : "no keyboard or mouse connected");
                }
                env->ReleaseStringUTFChars(text, now);
            }
            env->DeleteLocalRef(text);
        }
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    // (and what the phone says of itself, every ten seconds: phone::note, in the log's line of how it goes)
    if (jmethodID m = env->GetStaticMethodID(c, "phoneText", "()Ljava/lang/String;"))
    {
        if (auto text = static_cast<jstring>(env->CallStaticObjectMethod(c, m)); text && !env->ExceptionCheck())
        {
            if (const char *now = env->GetStringUTFChars(text, nullptr))
            {
                phone::setNote(now);
                env->ReleaseStringUTFChars(text, now);
            }
            env->DeleteLocalRef(text);
        }
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef(c);
    env->DeleteLocalRef(activity);
    return rate;
}

// For the touch controls (android/java/.../GameActivity.java): 1 the window is there, 2 the F1 menu or the setup
// screen is open, 4 the setup screen or the making of (no menu to open there: every touch is theirs), 8 R3 zooms by clicks.
extern "C" JNIEXPORT jint JNICALL Java_org_tfarmada_recomp_GameActivity_nativeState(JNIEnv *, jclass)
{
    if (!ps2_platform::sdlWindow())
        return 0;
    return 1 | (setup_screen::isOpen() || film_player::isOpen() ? 6 : mod_menu::isOpen() ? 2 : 0) | (camera_mode::zoomByClicks() ? 8 : 0);
}

extern "C" __attribute__((visibility("default"))) int SDL_main(int, char *[])
{
    // (the phone's language: Gameplay > Language on Auto follows it, language.cpp)
    int languages = 0;
    if (SDL_Locale **list = SDL_GetPreferredLocales(&languages))
    {
        if (languages > 0 && list[0]->language)
            setDefault("TF_SYSTEM_LANGUAGE", list[0]->language);
        SDL_free(list);
    }

    if (const char *path = SDL_GetAndroidExternalStoragePath())
        g_folder = path;
    if (g_folder.empty() || chdir(g_folder.c_str()) != 0)
    {
        message("Transformers Armada", androidText("The app's folder cannot be opened: ", "Impossible d'ouvrir le dossier de l'application : ",
                                                   "No se puede abrir la carpeta de la aplicación: ", "Der Ordner der App lässt sich nicht öffnen: ",
                                                   "Impossibile aprire la cartella dell'app: ") + g_folder);
        leave(false);
    }
    std::error_code ec;
    fs::create_directories("runs/temp", ec);
    fs::create_directories("game", ec);
    g_crashFile = g_folder + "/runs/crash.txt";
    watchCrashes();

    // (the renderer: Vulkan on SDL's window. The menus and the movies are the emulated GS's, on the CPU under SDL3's window)
    setDefault("PS2X_PLATFORM", "sdl3");
    setDefault("TF_GFX_API", "vulkan");
    setDefault("PS2X_FULLSCREEN", "1");
    setDefault("PS2X_GAMEPAD_BACKEND", "glfw"); // (every pad through SDL: nothing here reads Sony's by its USB reports)
    setDefault("TF_LOW_END", "1");              // (the Low preset's values where settings.ini has none)
    setDefault("TF_HIRES_DEFAULT", "0");        // (HD textures only when the player turns them on: a phone's memory does not hold them)
    setDefault("PS2X_AUDIO_VOLUME_DEFAULT", "1.5"); // (a phone's speakers, beside other apps: ps2_audio_stream.h)
    setDefault("TF_DRIVER_WARN_BOX", "0");
    setenv("TMPDIR", (g_folder + "/runs/temp").c_str(), 1);
    setenv("HOME", g_folder.c_str(), 1);
    if (fs::exists(againFile(), ec)) // (started again by a setting: that process's variables, once; or StartActivity's TF_SETUP=1)
    {
        readVariables(againFile());
        fs::remove(againFile(), ec);
    }
    readVariables("env.txt");
    fromAssets("settings.example.ini");
    // (the setup screen's pictures, from the disc of whoever built the APK: tools/setup_screen)
    // Which ones they are, build_apk.py writes down: without one of its background's the screen draws none of it.
    fs::create_directories("setup_screen", ec);
    size_t length = 0;
    if (void *data = SDL_LoadFile("setup_screen.txt", &length))
    {
        std::istringstream names(std::string(static_cast<const char *>(data), length));
        SDL_free(data);
        for (std::string f; names >> f;)
            fromAssets(("setup_screen/" + f).c_str(), true);
    }
    fs::remove("setup_screen/levels.m2v", ec); // (the background until 0.14)
    // The button prompts of each pad and the sharp letters, the same way (tools/hd_textures): only the disc's files are copied
    // from the PC, so without these every pad had the PlayStation 2's. A set the player put there is left as it is.
    const bool ours = fs::exists("hd_textures/.from_the_app", ec);
    if (ours || !fs::exists("hd_textures/crisp_fonts", ec))
        if (void *data = SDL_LoadFile("fonts.txt", &length))
        {
            std::istringstream names(std::string(static_cast<const char *>(data), length));
            SDL_free(data);
            for (std::string f; names >> f;)
            {
                fs::create_directories(fs::path(f).parent_path(), ec);
                fromAssets(f.c_str(), true);
            }
            std::ofstream("hd_textures/.from_the_app") << "";
        }

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");

    setenv("TRANSFORMERS_GAME_DIR", (g_folder + "/game").c_str(), 1);
    // (an app without the game in it: the game's code, made on the phone - only from the app's own storage does Android run it)
    if (const char *own = SDL_GetAndroidInternalStoragePath())
        setenv("TF_CODE_DIR", (std::string(own) + "/CODE").c_str(), 1);

    ps2_android::startAgain = startAgain;
    SDL_AddEventWatch(onEvent, nullptr);
    setpriority(PRIO_PROCESS, 0, -4);
    std::string name = g_folder + "/TransformersRecomp";
    char *argv[] = {name.data(), nullptr};
    gameMain(1, argv);
    androidLeave();
    return 0;
}
