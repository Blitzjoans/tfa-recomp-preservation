// The setup screen's way to what only Android has (transformers/src/setup_screen.h): its file picker (SDL's), and the files it
// gives, which only Java opens (SetupFiles.java). The film's encoder is the PC tool's (tools/film_to_pss/film_encoder.h), fed
// with what the phone's codecs decode.
#include "setup_screen.h"
#include "update_web.h"

#include "runtime/ps2_platform.h"

#include "../tools/film_to_pss/film_encoder.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <jni.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

namespace
{
    // ---- the picker: its answer comes on a thread of its own ----
    std::mutex g_pickLock;
    bool g_answered = false;
    std::string g_address;

    void SDLCALL onPicked(void *, const char *const *files, int)
    {
        if (!files)
            SDL_Log("[setup] the file picker: %s", SDL_GetError());
        std::lock_guard lock(g_pickLock);
        g_address = files && files[0] ? files[0] : "";
        g_answered = true;
    }

    std::string textOf(JNIEnv *env, jstring s)
    {
        const char *c = s ? env->GetStringUTFChars(s, nullptr) : nullptr;
        std::string out = c ? c : "";
        if (c)
            env->ReleaseStringUTFChars(s, c);
        return out;
    }

    // GameActivity's statics of the same names (the only class a thread of ours can find: by the activity itself).
    struct Java
    {
        JNIEnv *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
        jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
        jclass type = env && activity ? env->GetObjectClass(activity) : nullptr;
        ~Java()
        {
            if (type)
                env->DeleteLocalRef(type);
            if (activity)
                env->DeleteLocalRef(activity);
        }
        bool failed()
        {
            if (!env->ExceptionCheck())
                return false;
            env->ExceptionDescribe();
            env->ExceptionClear();
            return true;
        }
        std::string ask(const char *name, const std::string &address, const std::string &where)
        {
            const jmethodID m = type ? env->GetStaticMethodID(type, name, "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;") : nullptr;
            if (!m)
            {
                if (type)
                    failed();
                return "The file cannot be read.";
            }
            jstring a = env->NewStringUTF(address.c_str()), b = env->NewStringUTF(where.c_str());
            auto r = static_cast<jstring>(env->CallStaticObjectMethod(type, m, a, b));
            const std::string out = failed() ? "The file cannot be read." : textOf(env, r);
            env->DeleteLocalRef(a);
            env->DeleteLocalRef(b);
            if (r)
                env->DeleteLocalRef(r);
            return out;
        }
    };

    std::atomic<setup_disc::Progress *> g_progress{nullptr};
    struct Watched
    {
        explicit Watched(setup_disc::Progress &p) { g_progress = &p; }
        ~Watched() { g_progress = nullptr; }
    };

    // ---- the film being made ----
    struct Film
    {
        std::FILE *file = nullptr;
        std::unique_ptr<film::Maker> maker;
        bool soundEnded = false;
    } g_film;

    jstring answer(JNIEnv *env, const std::string &s) { return env->NewStringUTF(s.c_str()); }
}

void androidPickFile()
{
    {
        std::lock_guard lock(g_pickLock);
        g_answered = false;
    }
    // (every kind of file: what a phone says of a file's kind is often wrong)
    SDL_ShowOpenFileDialog(onPicked, nullptr, static_cast<SDL_Window *>(ps2_platform::sdlWindow()), nullptr, 0, nullptr, false);
}

bool androidPicked(std::string &address)
{
    std::lock_guard lock(g_pickLock);
    if (!g_answered)
        return false;
    g_answered = false;
    address = g_address;
    return true;
}

int androidOpenFile(const std::string &address)
{
    Java j;
    const jmethodID m = j.type ? j.env->GetStaticMethodID(j.type, "setupOpen", "(Ljava/lang/String;)I") : nullptr;
    if (!m)
        return -1;
    jstring a = j.env->NewStringUTF(address.c_str());
    const jint descriptor = j.env->CallStaticIntMethod(j.type, m, a);
    j.env->DeleteLocalRef(a);
    return j.failed() ? -1 : descriptor;
}

bool androidCanSearch()
{
    // (asked now and then: the screen looks at it while the phone's page is open)
    static std::mutex lock;
    static bool can = false;
    static Uint64 next = 0;
    std::lock_guard held(lock);
    if (const Uint64 now = SDL_GetTicks(); now >= next)
    {
        next = now + 300u;
        Java j;
        const jmethodID m = j.type ? j.env->GetStaticMethodID(j.type, "setupCanSearch", "()Z") : nullptr;
        can = m && j.env->CallStaticBooleanMethod(j.type, m) == JNI_TRUE;
        if (j.type && j.failed())
            can = false;
    }
    return can;
}

void androidAskSearch()
{
    Java j;
    if (const jmethodID m = j.type ? j.env->GetStaticMethodID(j.type, "setupAskSearch", "()V") : nullptr)
        j.env->CallStaticVoidMethod(j.type, m);
    if (j.type)
        j.failed();
}

std::filesystem::path androidPrograms()
{
    // (where this very library is: the manifest's extractNativeLibs puts the app's libraries in a folder)
    Dl_info info{};
    return dladdr(reinterpret_cast<const void *>(&androidPrograms), &info) && info.dli_fname ? std::filesystem::path(info.dli_fname).parent_path() : std::filesystem::path();
}

std::filesystem::path androidMaker()
{
    namespace fs = std::filesystem;
    const char *own = SDL_GetAndroidInternalStoragePath();
    size_t size = 0;
    const std::unique_ptr<uint8_t, void (*)(void *)> tar(own ? static_cast<uint8_t *>(SDL_LoadFile("maker.tar", &size)) : nullptr, SDL_free);
    if (!tar)
        return {};
    const fs::path folder = fs::path(own) / "maker";
    std::error_code e;
    fs::remove_all(folder, e); // (an older app's)
    // (as tools/make_package.py writes it: plain files, "ustar")
    for (size_t at = 0; at + 512 <= size && tar.get()[at] != 0;)
    {
        const char *head = reinterpret_cast<const char *>(tar.get() + at);
        const std::string name(head, strnlen(head, 100)), prefix(head + 345, strnlen(head + 345, 155));
        const size_t length = std::strtoul(std::string(head + 124, 12).c_str(), nullptr, 8);
        const char kind = head[156];
        at += 512;
        if (length > size - at)
            return {};
        const fs::path file = folder / (prefix.empty() ? name : prefix + "/" + name);
        if (kind == '0' || kind == 0)
        {
            fs::create_directories(file.parent_path(), e);
            std::FILE *f = std::fopen(file.c_str(), "wb");
            const bool good = f && std::fwrite(tar.get() + at, 1, length, f) == length;
            if (!f || std::fclose(f) != 0 || !good)
                return {};
        }
        at += (length + 511u) & ~size_t{511u};
    }
    return folder;
}

std::string androidZip(const std::string &address, const std::string &gameFolder, setup_disc::Progress &progress)
{
    Watched w(progress);
    return Java().ask("setupZip", address, gameFolder);
}

std::string androidManual(const std::string &address, const std::string &folder, setup_disc::Progress &progress)
{
    Watched w(progress);
    return Java().ask("setupManual", address, folder);
}

std::string androidFilm(const std::string &address, const std::string &file, setup_disc::Progress &progress)
{
    Watched w(progress);
    return Java().ask("setupFilm", address, file);
}

bool androidDownload(const std::string &address, const std::string &file, setup_disc::Progress &progress)
{
    Watched w(progress);
    return Java().ask("setupDownload", address, file).empty();
}

bool androidInstall()
{
    Java j;
    const jmethodID m = j.type ? j.env->GetStaticMethodID(j.type, "setupInstall", "()Z") : nullptr;
    const bool opened = m && j.env->CallStaticBooleanMethod(j.type, m) == JNI_TRUE;
    return !(j.type && j.failed()) && opened;
}

update_web::Response update_web::androidGet(const std::string &address, const std::string &accept)
{
    // (a line each: the status, where it sends on to, what was wrong)
    const std::string all = Java().ask("webGet", address, accept);
    const size_t a = all.find('\n'), b = a == std::string::npos ? a : all.find('\n', a + 1);
    Response r;
    if (b == std::string::npos)
    {
        r.error = all;
        return r;
    }
    r.status = std::atoi(all.c_str());
    r.location = all.substr(a + 1, b - a - 1);
    r.error = all.substr(b + 1);
    return r;
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_tfarmada_recomp_SetupFiles_told(JNIEnv *, jclass, jlong done, jlong total)
{
    setup_disc::Progress *p = g_progress;
    if (!p)
        return JNI_FALSE;
    p->done = static_cast<uint64_t>(done);
    p->total = static_cast<uint64_t>(total);
    return p->stop ? JNI_FALSE : JNI_TRUE;
}

extern "C" JNIEXPORT jstring JNICALL Java_org_tfarmada_recomp_SetupFiles_filmBegin(JNIEnv *env, jclass, jstring file, jint soundRate)
{
    g_film = {};
    g_film.file = std::fopen(textOf(env, file).c_str(), "wb");
    if (!g_film.file)
        return answer(env, "The game's folder cannot be written to.");
    g_film.maker = std::make_unique<film::Maker>(g_film.file, 30, 6.0);
    g_film.maker->sound.begin(soundRate > 0 ? soundRate : 48000);
    return answer(env, "");
}

extern "C" JNIEXPORT void JNICALL Java_org_tfarmada_recomp_SetupFiles_filmSound(JNIEnv *env, jclass, jobject pairs, jint count)
{
    if (const auto *p = static_cast<const float *>(env->GetDirectBufferAddress(pairs)); p && g_film.maker && count > 0)
        g_film.maker->sound.add(p, static_cast<size_t>(count));
}

extern "C" JNIEXPORT jstring JNICALL Java_org_tfarmada_recomp_SetupFiles_filmPicture(JNIEnv *env, jclass, jobject y, jint yStride, jobject u, jobject v,
                                                                                     jint uvStride, jint uvStep, jint at, jint uvAt, jint width, jint height,
                                                                                     jdouble shape, jboolean matrix709, jdouble seconds)
{
    film::Shot s;
    s.y = static_cast<const uint8_t *>(env->GetDirectBufferAddress(y));
    s.u = static_cast<const uint8_t *>(env->GetDirectBufferAddress(u));
    s.v = static_cast<const uint8_t *>(env->GetDirectBufferAddress(v));
    if (!s.y || !s.u || !s.v || !g_film.maker || width <= 0 || height <= 0)
        return answer(env, "a picture cannot be read");
    s.y += at;
    s.u += uvAt;
    s.v += uvAt;
    s.yStride = yStride;
    s.uvStride = uvStride;
    s.uvStep = uvStep;
    s.width = width;
    s.height = height;
    s.shape = shape;
    s.matrix709 = matrix709 == JNI_TRUE;
    try
    {
        if (!g_film.soundEnded)
            g_film.maker->sound.end();
        g_film.soundEnded = true;
        g_film.maker->picture(s, seconds);
    }
    catch (const std::exception &e)
    {
        return answer(env, e.what());
    }
    return answer(env, "");
}

extern "C" JNIEXPORT jstring JNICALL Java_org_tfarmada_recomp_SetupFiles_filmEnd(JNIEnv *env, jclass, jdouble lastLength, jboolean whole)
{
    std::string problem;
    try
    {
        if (whole && g_film.maker)
            g_film.maker->finish(lastLength);
    }
    catch (const std::exception &e)
    {
        problem = e.what();
    }
    g_film.maker.reset();
    if (g_film.file && std::fclose(g_film.file) != 0 && problem.empty())
        problem = "The game's folder cannot be written to: is there room left?";
    g_film = {};
    return answer(env, problem);
}
