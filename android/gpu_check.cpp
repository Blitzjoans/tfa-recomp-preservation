// What the phone's GPU offers of what the Vulkan renderer asks (nr_vulkan.cpp, canDraw), in a few lines for the start's
// screen (StartActivity.java), when the game's files are not there yet. The system's Vulkan opened by itself: the renderer's is not started.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>

#include <cstdlib>
#include <string>
#include <vector>

// One text in the phone's language, of the game's five (TF_SYSTEM_LANGUAGE, set from the phone's before any of these is asked).
std::string androidText(const char *english, const char *french, const char *spanish, const char *german, const char *italian)
{
    const char *l = std::getenv("TF_SYSTEM_LANGUAGE");
    const std::string s = l ? std::string(l).substr(0, 2) : "";
    return s == "fr" ? french : s == "es" ? spanish : s == "de" ? german : s == "it" ? italian : english;
}

std::string gpuReport()
{
    const std::string graphics = androidText("Graphics: ", "Carte graphique : ", "Gráfica: ", "Grafik: ", "Grafica: ");
    void *library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    const auto get = library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr")) : nullptr;
    const auto create = get ? reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance")) : nullptr;
    if (!create)
        return graphics + androidText("this phone has no Vulkan.", "ce téléphone n'a pas Vulkan.", "este móvil no tiene Vulkan.",
                                      "dieses Handy hat kein Vulkan.", "questo telefono non ha Vulkan.");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    if (const VkResult r = create(&ci, nullptr, &instance); r != VK_SUCCESS)
        return graphics + androidText("Vulkan does not start", "Vulkan ne démarre pas", "Vulkan no arranca", "Vulkan startet nicht", "Vulkan non si avvia") +
               " (" + std::to_string(static_cast<int>(r)) + ").";
    const auto devices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(get(instance, "vkEnumeratePhysicalDevices"));
    const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(get(instance, "vkGetPhysicalDeviceProperties"));
    const auto features = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(get(instance, "vkGetPhysicalDeviceFeatures2"));
    const auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(get(instance, "vkDestroyInstance"));
    std::string out = graphics + androidText("none with Vulkan.", "aucune avec Vulkan.", "ninguna con Vulkan.", "keine mit Vulkan.", "nessuna con Vulkan.");
    uint32_t n = 1u;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    if (devices && properties && features && devices(instance, &n, &gpu) >= 0 && n > 0u)
    {
        VkPhysicalDeviceProperties p{};
        properties(gpu, &p);
        const uint32_t v = p.apiVersion;
        out = graphics + std::string(p.deviceName) + ", Vulkan " + std::to_string(VK_API_VERSION_MAJOR(v)) + "." +
              std::to_string(VK_API_VERSION_MINOR(v)) + "." + std::to_string(VK_API_VERSION_PATCH(v)) + "\n";
        if (v < VK_API_VERSION_1_3)
            out += androidText("It will NOT do: the game needs Vulkan 1.3.", "Elle ne convient PAS : le jeu demande Vulkan 1.3.",
                               "NO sirve: el juego necesita Vulkan 1.3.", "Reicht NICHT: Das Spiel braucht Vulkan 1.3.",
                               "NON va bene: il gioco richiede Vulkan 1.3.");
        else
        {
            VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
            VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            f13.pNext = &f12;
            VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f.pNext = &f13;
            features(gpu, &f);
            std::string needed, wanted;
            const auto note = [](std::string &to, VkBool32 has, const char *name) {
                if (!has)
                    to += (to.empty() ? "" : ", ") + std::string(name);
            };
            note(needed, f13.dynamicRendering, "dynamicRendering");
            note(needed, f13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation");
            note(needed, f.features.shaderClipDistance, "shaderClipDistance");
            note(wanted, f12.timelineSemaphore, "timelineSemaphore");
            note(wanted, f12.scalarBlockLayout, "scalarBlockLayout");
            note(wanted, f.features.geometryShader, "geometryShader");
            note(wanted, f.features.textureCompressionBC, "textureCompressionBC");
            note(wanted, f.features.samplerAnisotropy, "samplerAnisotropy");
            out += needed.empty() ? androidText("It has what the game needs.", "Elle a ce qu'il faut pour le jeu.", "SÍ tiene lo imprescindible para el juego.",
                                                "Sie hat, was das Spiel braucht.", "Ha ciò che serve al gioco.")
                                  : androidText("It will NOT do, it lacks: ", "Elle ne convient PAS, il manque : ", "NO sirve, le falta: ",
                                                "Reicht NICHT, es fehlt: ", "NON va bene, manca: ") + needed + ".";
            if (!wanted.empty())
                out += "\n" + androidText("It also lacks: ", "Il manque aussi : ", "Le falta también: ", "Es fehlt auch: ", "Manca anche: ") + wanted + ".";
        }
    }
    if (destroy)
        destroy(instance, nullptr);
    __android_log_write(ANDROID_LOG_INFO, "TransformersArmada", out.c_str());
    return out; // (the library stays open: its driver may have threads of its own)
}

extern "C" JNIEXPORT jstring JNICALL Java_org_tfarmada_recomp_StartActivity_gpu(JNIEnv *env, jclass, jstring language)
{
    if (const char *l = language ? env->GetStringUTFChars(language, nullptr) : nullptr)
    {
        setenv("TF_SYSTEM_LANGUAGE", l, 0);
        env->ReleaseStringUTFChars(language, l);
    }
    return env->NewStringUTF(gpuReport().c_str());
}
