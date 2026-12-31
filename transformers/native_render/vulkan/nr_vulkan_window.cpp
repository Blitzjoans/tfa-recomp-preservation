// nr_vulkan_window.cpp - the Vulkan backend presenting the game's own window (nr_vulkan_window.h).
#if defined(TF_VULKAN) && !defined(TF_VK_GAME_WINDOW)
// (a build without SDL3's platform, PS2X_SDL3 off: the backend keeps its development window - nothing here)
#include "nr_vulkan_window.h"
namespace nr::vk::window
{
    bool beforeWindow() { return false; }
    bool on() { return false; }
    SDL_Window *sdlWindow() { return nullptr; }
    std::mutex &queueMutex()
    {
        static std::mutex m;
        return m;
    }
    void deviceReady(const Device &) {}
    void deviceGone() {}
    bool takeFree(uint32_t, uint32_t, VkFormat, Target &) { return false; }
    void published(int, uint64_t, bool, uint64_t, int64_t, int64_t) {}
    void released(int, uint64_t) {}
    uint64_t nextValue() { return 0u; }
    bool latest(unsigned int &, int &, int &, uint64_t &, bool &, uint64_t &, int64_t &, int64_t &) { return false; }
    bool upscale(unsigned int, const float[4], int, int, float, bool, unsigned int &) { return false; }
    bool crt(unsigned int, int, int, const float[4], int, int, int, unsigned int &) { return false; }
    bool waitNewer(uint64_t, int64_t, int64_t &) { return false; }
    void takeCounts(uint64_t &presented, uint64_t &notPresented) { presented = notPresented = 0u; }
    double refreshMs() { return 0.0; }
}
#elif defined(TF_VULKAN)

#include "nr_vulkan_window.h"

#include "nr_hlsl_sources.h" // (generated: FSR 1's passes, kPresentShader)
#include "nr_vulkan_shaders.h"
#include "nr_crt.h"
#include "nr_crt_hlsl.h"
#include "nr_frame.h"
#include "nr_install.h"

#include "runtime/ps2_host_present.h"
#include "runtime/ps2_platform.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <thread>
#include <vector>

namespace nr::vk::window
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        // (window pictures: the newest, the one the window draws, and those the pacer holds until their moment - nr_pace.h;
        // with none free a frame's picture is left out of the window)
        constexpr int kPictures = 6, kInFlight = 2;

        int64_t nowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }

        bool ok(VkResult r, const char *what)
        {
            if (r == VK_SUCCESS)
                return true;
            std::fprintf(stderr, "[vulkan window] %s: VkResult %d\n", what, static_cast<int>(r));
            return false;
        }

        // A window picture: the render thread copies its frame's picture into it, the window samples it.
        struct Picture
        {
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation alloc = nullptr;
            VkImageView view = VK_NULL_HANDLE;
            VkFormat format = VK_FORMAT_UNDEFINED;
            uint32_t w = 0, h = 0;
            VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
            uint64_t generation = 0, value = 0, tick = 0;
            int64_t dueNs = 0, readyNs = 0;
            bool has3D = false;
            int heldBy = -1;      // (the window's frame in flight that draws it)
            bool pending = false; // (copied into, not handed over yet: the pacer holds it until its moment)
            // (the window's own: its ImGui descriptor set, for `setGeneration`)
            VkDescriptorSet set = VK_NULL_HANDLE;
            uint64_t setGeneration = 0;
        };

        struct Retired
        {
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation alloc = nullptr;
            VkImageView view = VK_NULL_HANDLE;
            VkDescriptorSet set = VK_NULL_HANDLE;
        };

        // A texture of the platform's (the GS's picture, a movie, black): its pixels kept on the CPU and copied up at
        // the present after they change.
        struct Tex
        {
            int w = 0, h = 0;
            bool linear = false, dirty = true, setStale = true;
            std::vector<uint8_t> pixels;
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation alloc = nullptr;
            VkImageView view = VK_NULL_HANDLE;
            VkDescriptorSet set = VK_NULL_HANDLE;
            VkBuffer staging = VK_NULL_HANDLE;
            VmaAllocation stagingAlloc = nullptr;
            void *mapped = nullptr;
            bool fresh = true; // (its image UNDEFINED yet)
            uint64_t version = 0; // (its pixels' - the CRT filter's: drawn again when they change)
        };

        // FSR 1 (upscale()): EASU's picture and RCAS's, made again at another size, and this frame's request.
        struct PassImage
        {
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation alloc = nullptr;
            VkImageView view = VK_NULL_HANDLE;
            uint32_t w = 0, h = 0;
        };
        struct Fsr
        {
            bool tried = false, ok = false;
            VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
            VkPipeline easu = VK_NULL_HANDLE, rcas = VK_NULL_HANDLE;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            VkDescriptorSet sets[2][2] = {}; // (a frame in flight's: EASU's, RCAS's)
            VkBuffer constants = VK_NULL_HANDLE;
            VmaAllocation constantsAlloc = nullptr;
            void *mapped = nullptr;
            PassImage mid, out;
            VkDescriptorSet outSet = VK_NULL_HANDLE; // (`out` for ImGui)
            bool outStretched = false;
            unsigned int texture = 0u; // (the platform's id of outSet)
            // this frame's request, and what `out` holds (the same picture shown again: not enlarged again)
            bool asked = false, valid = false;
            uint64_t value = 0;
            float src[4] = {}, sharp = 0.0f;
            uint64_t doneValue = 0;
            float doneSrc[4] = {}, doneSharp = 0.0f;
            // its time on the GPU (TF_NATIVE_PROFILE=1)
            VkQueryPool stamps = VK_NULL_HANDLE;
            float period = 0.0f;
            bool stamped[2] = {};
            double ms = 0.0;
            uint32_t timed = 0;
            int64_t toldNs = 0;
            uint32_t toldSizes = 0;
        };

        // The CRT filter (crt(); nr_crt.h): its passes' pictures, made again at another size, and this frame's request.
        struct Crt
        {
            bool tried = false, ok = false;
            VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
            VkPipeline pipelines[nr::crt::kPasses] = {};
            VkDescriptorPool pool = VK_NULL_HANDLE;
            VkDescriptorSet sets[2][nr::crt::kPasses] = {};
            VkBuffer constants = VK_NULL_HANDLE;
            VmaAllocation constantsAlloc = nullptr;
            void *mapped = nullptr;
            PassImage pictures[nr::crt::kPasses];
            VkDescriptorSet outSet = VK_NULL_HANDLE; // (the last picture's, for ImGui)
            unsigned int texture = 0u;               // (the platform's id of outSet)
            // this frame's request, and what the last picture holds (the same again: not drawn again)
            bool asked = false, valid = false;
            Tex *movie = nullptr; // (its source: a texture of the platform's, else the window picture this frame draws)
            uint64_t value = 0;
            nr::crt::Constants c[nr::crt::kPasses];
            // its time on the GPU (TF_NATIVE_PROFILE=1)
            VkQueryPool stamps = VK_NULL_HANDLE;
            float period = 0.0f;
            bool stamped[2] = {};
            double ms = 0.0;
            uint32_t timed = 0;
            int64_t toldNs = 0;
            uint32_t toldSizes = 0;
        };

        struct State
        {
            bool wanted = false;
            SDL_Window *window = nullptr;
            std::mutex queueMutex;
            // the device (set by the device thread)
            std::mutex devMutex;
            Device dev;
            std::atomic<bool> devReady{false};
            // the pictures (render thread <-> window)
            std::mutex picMutex;
            std::condition_variable picCv;
            Picture pics[kPictures];
            int newest = -1;
            uint64_t serial = 0, nextValue = 0;
            int64_t lastNs = 0;
            std::vector<Retired> retired; // (let go by the window after its frames in flight)
            // (waitTurn: whether the window took the newest picture and when it last took one, the last picture it submitted; the pictures
            // handed over and those of them replaced before it took them; whether the two take turns, until when, for how long next time)
            bool newestTaken = true, turns = false;
            int64_t takenNs = 0, countedNs = 0, turnsUntilNs = 0, turnsForNs = 5000000000ll;
            uint64_t submittedValue = 0u;
            uint32_t handed = 0u, replaced = 0u, fine = 0u, turnsTold = 0u;
            // the window's own (the main thread)
            bool imguiReady = false;
            void *nativeWindow = nullptr; // (Android: the window the surface was made on, and the surface lost - surfaceReady)
            bool surfaceLost = false, surfaceTold = false;
            VkSwapchainKHR swapchain = VK_NULL_HANDLE;
            VkFormat format = VK_FORMAT_UNDEFINED;
            VkExtent2D extent{};
            // (a phone's: the window the images are for, how much of its size they have, and how far they are turned - bufferFor)
            VkExtent2D madeFor{};
            int turn = 0;
            int64_t turnLookNs = 0;
            VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
            int syncAsked = -99;
            bool stale = false, transferSrc = false;
            std::vector<VkImage> images;
            std::vector<VkImageView> views;
            std::vector<VkSemaphore> renderDone;
            VkSemaphore acquired[kInFlight] = {};
            VkFence fence[kInFlight] = {};
            bool inFlight[kInFlight] = {};
            VkFence acquiredFence = VK_NULL_HANDLE; // (a phone's: the swapchain's image waited for here, not on the GPU's queue - present)
            VkQueryPool stamps = VK_NULL_HANDLE;    // (a phone's: the window's work timed, frame::g_windowGpuMs)
            float stampPeriod = 0.0f;
            bool stamped[kInFlight] = {};
            VkCommandPool pool = VK_NULL_HANDLE;
            VkCommandBuffer cmd[kInFlight] = {};
            int frame = 0;
            VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
            // (a hidden or minimised window: the overlays drawn into an image of the window's size instead - for shots)
            VkImage offscreen = VK_NULL_HANDLE;
            VmaAllocation offscreenAlloc = nullptr;
            VkImageView offscreenView = VK_NULL_HANDLE;
            VkExtent2D offscreenExtent{};
            std::vector<Tex *> textures;
            std::vector<Tex *> texRetired; // (let go once both frames in flight are done: either may draw them)
            // this frame
            bool frameOpen = false;
            int drawn = -1; // (the window picture this frame draws)
            uint64_t drawnValue = 0;
            unsigned int pictureTexture = 0u;
            VkDescriptorSet pictureSet = VK_NULL_HANDLE;
            // shots (PS2X_SHOT_KEEP=1, or after the first): each picture read back
            bool keep = false;
            VkBuffer shotBuf[kInFlight] = {};
            VmaAllocation shotAlloc[kInFlight] = {};
            void *shotMapped[kInFlight] = {};
            VkExtent2D shotExtent[kInFlight] = {};
            bool shotTaken[kInFlight] = {}, shotBgra[kInFlight] = {};
            int64_t shotNs[kInFlight] = {}; // (when it was drawn: TF_PICTURE_LOG)
            std::vector<uint8_t> last;
            int lastW = 0, lastH = 0;
            Fsr fsr;
            Crt crt;
            // presents and their times on the screen (present_wait)
            uint64_t presentId = 0;
            std::deque<int64_t> shownNs;
            std::atomic<double> refreshMs{0.0};
            std::atomic<uint64_t> presented{0}, notPresented{0};
            bool told = false;
        };
        State &S()
        {
            static State s;
            return s;
        }

        void barrier(VkCommandBuffer c, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                     VkPipelineStageFlags dstStage, VkAccessFlags dstAccess)
        {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask = srcAccess;
            b.dstAccessMask = dstAccess;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
            vkCmdPipelineBarrier(c, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
        }

        VkImageView makeView(VkImage image, VkFormat format)
        {
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
            VkImageView v = VK_NULL_HANDLE;
            ok(vkCreateImageView(S().dev.device, &vi, nullptr, &v), "vkCreateImageView");
            return v;
        }

        bool makeImage(uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImage &image, VmaAllocation &alloc)
        {
            VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ci.imageType = VK_IMAGE_TYPE_2D;
            ci.format = format;
            ci.extent = {w, h, 1u};
            ci.mipLevels = ci.arrayLayers = 1u;
            ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.tiling = VK_IMAGE_TILING_OPTIMAL;
            ci.usage = usage;
            ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            return ok(vmaCreateImage(S().dev.vma, &ci, &ai, &image, &alloc, nullptr), "vmaCreateImage (window)");
        }

        bool makeHostBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool read, VkBuffer &buf, VmaAllocation &alloc, void *&mapped)
        {
            VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bi.size = bytes;
            bi.usage = usage;
            VmaAllocationCreateInfo ai{};
            ai.usage = VMA_MEMORY_USAGE_AUTO;
            ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                       (read ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            VmaAllocationInfo info{};
            if (!ok(vmaCreateBuffer(S().dev.vma, &bi, &ai, &buf, &alloc, &info), "vmaCreateBuffer (window)"))
                return false;
            mapped = info.pMappedData;
            return mapped != nullptr;
        }

        void dropPictureObjects(Retired &r)
        {
            State &s = S();
            if (r.set)
                ImGui_ImplVulkan_RemoveTexture(r.set);
            if (r.view)
                vkDestroyImageView(s.dev.device, r.view, nullptr);
            if (r.image)
                vmaDestroyImage(s.dev.vma, r.image, r.alloc);
            r = Retired{};
        }

        void dropTex(Tex *t)
        {
            State &s = S();
            if (t->set && s.imguiReady)
                ImGui_ImplVulkan_RemoveTexture(t->set);
            if (t->view)
                vkDestroyImageView(s.dev.device, t->view, nullptr);
            if (t->image)
                vmaDestroyImage(s.dev.vma, t->image, t->alloc);
            if (t->staging)
                vmaDestroyBuffer(s.dev.vma, t->staging, t->stagingAlloc);
            delete t;
        }

        // ---- the swapchain ------------------------------------------------------------------------------------------
        void dropSwapchainParts()
        {
            State &s = S();
            for (VkSemaphore x : s.renderDone)
                vkDestroySemaphore(s.dev.device, x, nullptr);
            for (VkImageView v : s.views)
                vkDestroyImageView(s.dev.device, v, nullptr);
            s.renderDone.clear();
            s.views.clear();
            s.images.clear();
        }

        VkPresentModeKHR modeWanted()
        {
            State &s = S();
            uint32_t n = 0;
            vkGetPhysicalDeviceSurfacePresentModesKHR(s.dev.phys, s.dev.surface, &n, nullptr);
            std::vector<VkPresentModeKHR> modes(n);
            vkGetPhysicalDeviceSurfacePresentModesKHR(s.dev.phys, s.dev.surface, &n, modes.data());
            const auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
            // TF_VK_PRESENT as before; else the VSync setting (ps2_host_present::sync: 1 always, 0 never, -1 by the screen)
            const char *want = std::getenv("TF_VK_PRESENT");
            if (want && std::strcmp(want, "mailbox") == 0 && has(VK_PRESENT_MODE_MAILBOX_KHR))
                return VK_PRESENT_MODE_MAILBOX_KHR;
            if (want && std::strcmp(want, "immediate") == 0 && has(VK_PRESENT_MODE_IMMEDIATE_KHR))
                return VK_PRESENT_MODE_IMMEDIATE_KHR;
            if (want && std::strcmp(want, "fifo") == 0)
                return VK_PRESENT_MODE_FIFO_KHR;
            const int sync = ps2_host_present::sync();
            if (sync == 0)
                return has(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
                       : has(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
            if (sync < 0 && has(VK_PRESENT_MODE_FIFO_RELAXED_KHR))
                return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
            return VK_PRESENT_MODE_FIFO_KHR;
        }

        const char *modeName(VkPresentModeKHR m)
        {
            switch (m)
            {
            case VK_PRESENT_MODE_IMMEDIATE_KHR: return "immediate";
            case VK_PRESENT_MODE_MAILBOX_KHR: return "mailbox";
            case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO relaxed";
            default: return "FIFO";
            }
        }

        // ---- a phone's window ----
        // Its inner screen has five and a half million pixels, four times what the game is drawn and enlarged with, and every one of
        // them cost the GPU a write and Android a read, sixty times a second: work the phone pays for in heat, and after some
        // minutes in speed. So the window's images have two thirds of a screen with that many lines, and the screen's own hardware
        // enlarges them, for nothing. TF_WINDOW_LINES=<n>: at the most so many lines (1500; 0: the window's own size).
        float shareOf(uint32_t width, uint32_t height)
        {
            if (!onPhone())
                return 1.0f;
            static const int most = [] {
                const char *e = std::getenv("TF_WINDOW_LINES");
                return e && *e ? std::atoi(e) : 1500;
            }();
            const float lines = static_cast<float>(std::min(width, height));
            if (most <= 0 || lines <= static_cast<float>(most))
                return 1.0f;
            // (simple shares: each of its pixels falls on the screen's as its neighbours do, every second or third one)
            constexpr float kShares[] = {4.0f / 5.0f, 3.0f / 4.0f, 2.0f / 3.0f, 3.0f / 5.0f, 1.0f / 2.0f, 2.0f / 5.0f};
            for (const float share : kShares)
                if (lines * share <= static_cast<float>(most))
                    return share;
            return 1.0f / 3.0f;
        }

        // The screen refused images of another size than the window, or turned: they are the window's own from there on, as they
        // always were (makeSwapchain).
        bool g_plainImages = false;

        // How far the images are turned, clockwise. A phone's screen is made upright: with the phone on its side somebody has to turn
        // every picture, and where the game does not, Android does it on the GPU, a copy of the whole screen a picture - the game's
        // own time on the GPU, and more heat. The window is drawn from corners, so turning them costs nothing. TF_VK_TURN=0: left to
        // Android, as before; on a PC =90, 180 or 270, a test (the window's picture comes out turned).
        int turnFor(const VkSurfaceCapabilitiesKHR *caps)
        {
            static const char *asked = std::getenv("TF_VK_TURN");
#if defined(__ANDROID__)
            if (!caps || g_plainImages || (asked && *asked == '0') || !(caps->supportedTransforms & caps->currentTransform))
                return 0;
            switch (caps->currentTransform)
            {
            case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR: return 90;
            case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return 180;
            case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return 270;
            default: return 0;
            }
#else
            (void)caps;
            const int turn = asked && !g_plainImages ? std::atoi(asked) : 0;
            return turn == 90 || turn == 180 || turn == 270 ? turn : 0;
#endif
        }

        VkExtent2D bufferFor(const VkExtent2D &window, int turn)
        {
            const float share = g_plainImages ? 1.0f : shareOf(window.width, window.height);
            const auto part = [share](uint32_t n) { return std::max(1u, static_cast<uint32_t>(static_cast<float>(n) * share + 0.5f)); };
            VkExtent2D b{part(window.width), part(window.height)};
            if (turn == 90 || turn == 270)
                std::swap(b.width, b.height);
            nr::frame::g_windowShare.store(share, std::memory_order_relaxed);
            return b;
        }

        // The window's drawing made to fit images that are smaller than it, or turned: a corner at x, y of the window goes to its
        // height - y, x a quarter turn clockwise, and so on.
        void fitDrawing(ImDrawData *d, const VkExtent2D &images, int turn)
        {
            if (!d || d->DisplaySize.x <= 0.0f || d->DisplaySize.y <= 0.0f)
                return;
            if (turn != 0)
            {
                const ImVec2 at = d->DisplayPos, size = d->DisplaySize;
                const auto to = [&](float x, float y)
                {
                    x -= at.x, y -= at.y;
                    return turn == 90 ? ImVec2(size.y - y, x) : turn == 180 ? ImVec2(size.x - x, size.y - y) : ImVec2(y, size.x - x);
                };
                for (ImDrawList *list : d->CmdLists)
                {
                    for (ImDrawVert &v : list->VtxBuffer)
                        v.pos = to(v.pos.x, v.pos.y);
                    for (ImDrawCmd &cmd : list->CmdBuffer)
                    {
                        const ImVec2 a = to(cmd.ClipRect.x, cmd.ClipRect.y), b = to(cmd.ClipRect.z, cmd.ClipRect.w);
                        cmd.ClipRect = ImVec4(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
                    }
                }
                d->DisplayPos = ImVec2(0.0f, 0.0f);
                if (turn != 180)
                    d->DisplaySize = ImVec2(size.y, size.x);
            }
            // (a hundredth of a pixel over: ImGui cuts the product to whole pixels)
            d->FramebufferScale = ImVec2((static_cast<float>(images.width) + 0.01f) / d->DisplaySize.x, (static_cast<float>(images.height) + 0.01f) / d->DisplaySize.y);
        }

        // The swapchain no longer the window's best: made again. Not on Android, where it says so at every present of images that
        // are not turned as the screen is (a new size is seen by the window's own, present(); the screen turned, by lookForTurn).
        bool suboptimal(VkResult r)
        {
#if defined(__ANDROID__)
            (void)r;
            return false;
#else
            return r == VK_SUBOPTIMAL_KHR;
#endif
        }

#if defined(__ANDROID__)
        // Android takes the window's surface away when the app leaves the screen, and gives another one when it comes back
        // or the phone is folded or opened: the swapchain and its surface let go, and made again on the new one. False: there
        // is none now - nothing is presented.
        bool surfaceReady()
        {
            State &s = S();
            void *now = SDL_GetPointerProperty(SDL_GetWindowProperties(s.window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
            if (!s.nativeWindow)
                s.nativeWindow = now; // (the first: the device's own surface is on it)
            if (now && now == s.nativeWindow && !s.surfaceLost && s.dev.surface)
                return true;
            if (s.dev.surface)
            {
                {
                    std::lock_guard<std::mutex> q(s.queueMutex);
                    vkQueueWaitIdle(s.dev.queue);
                }
                dropSwapchainParts();
                if (s.swapchain)
                    vkDestroySwapchainKHR(s.dev.device, s.swapchain, nullptr);
                s.swapchain = VK_NULL_HANDLE;
                s.presentId = 0u;
                vkDestroySurfaceKHR(s.dev.instance, s.dev.surface, nullptr);
                s.dev.surface = VK_NULL_HANDLE;
                std::fprintf(stderr, "[vulkan window] the window's surface is gone\n");
            }
            if (!now)
                return false;
            VkSurfaceKHR made = VK_NULL_HANDLE;
            if (!SDL_Vulkan_CreateSurface(s.window, s.dev.instance, nullptr, &made))
            {
                if (!s.surfaceTold)
                    std::fprintf(stderr, "[vulkan window] no surface for the window: %s\n", SDL_GetError());
                s.surfaceTold = true;
                return false; // (tried again at the next picture)
            }
            s.dev.surface = made;
            s.nativeWindow = now;
            s.surfaceLost = s.surfaceTold = false;
            std::fprintf(stderr, "[vulkan window] a new surface for the window\n");
            return true;
        }
#endif

        bool makeSwapchain(uint32_t width, uint32_t height)
        {
            State &s = S();
            VkSurfaceCapabilitiesKHR caps{};
            if (const VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.dev.phys, s.dev.surface, &caps); !ok(r, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
            {
                s.surfaceLost = s.surfaceLost || r == VK_ERROR_SURFACE_LOST_KHR;
                return false;
            }
            VkExtent2D window = caps.currentExtent.width != 0xFFFFFFFFu ? caps.currentExtent : VkExtent2D{width, height};
#if defined(__ANDROID__)
            window = {width, height}; // (what present() compares it with)
#endif
            if (window.width == 0u || window.height == 0u)
                return false; // (minimised)
            const int turn = turnFor(&caps);
            const VkExtent2D extent = bufferFor(window, turn);
            if (s.format == VK_FORMAT_UNDEFINED)
            {
                uint32_t n = 0;
                vkGetPhysicalDeviceSurfaceFormatsKHR(s.dev.phys, s.dev.surface, &n, nullptr);
                std::vector<VkSurfaceFormatKHR> formats(n);
                vkGetPhysicalDeviceSurfaceFormatsKHR(s.dev.phys, s.dev.surface, &n, formats.data());
                // (UNORM, not sRGB: the picture's values go to the screen as they are, as with the blit and D3D12's)
                for (const VkSurfaceFormatKHR &f : formats)
                    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                    {
                        s.format = f.format;
                        break;
                    }
                if (s.format == VK_FORMAT_UNDEFINED && !formats.empty())
                    s.format = formats[0].format;
            }
            s.mode = modeWanted();
            s.syncAsked = ps2_host_present::sync();
            uint32_t count = std::max(caps.minImageCount + 1u, 3u);
            if (caps.maxImageCount)
                count = std::min(count, caps.maxImageCount);
            s.transferSrc = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
            VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
            ci.surface = s.dev.surface;
            ci.minImageCount = count;
            ci.imageFormat = s.format;
            ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
            ci.imageExtent = extent;
            ci.imageArrayLayers = 1u;
            ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (s.transferSrc ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
            ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
#if defined(__ANDROID__)
            // (turned as the screen is: turnFor)
            ci.preTransform = turn != 0 ? caps.currentTransform
                              : (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
#else
            ci.preTransform = caps.currentTransform;
#endif
            ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                                    : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            ci.presentMode = s.mode;
            ci.clipped = VK_TRUE;
            ci.oldSwapchain = s.swapchain;
            VkSwapchainKHR made = VK_NULL_HANDLE;
            const bool fitted = turn != 0 || extent.width != window.width || extent.height != window.height;
            static const bool refuse = std::getenv("TF_VK_REFUSE") && *std::getenv("TF_VK_REFUSE") == '1'; // (a test of what follows)
            const VkResult r = refuse && fitted ? VK_ERROR_INITIALIZATION_FAILED : vkCreateSwapchainKHR(s.dev.device, &ci, nullptr, &made);
            if (s.swapchain)
            {
                {
                    std::lock_guard<std::mutex> q(s.queueMutex);
                    vkQueueWaitIdle(s.dev.queue); // (the old one's presents done before it goes)
                }
                dropSwapchainParts();
                vkDestroySwapchainKHR(s.dev.device, s.swapchain, nullptr);
                s.swapchain = VK_NULL_HANDLE;
            }
            if (!ok(r, "vkCreateSwapchainKHR"))
            {
                s.surfaceLost = s.surfaceLost || r == VK_ERROR_SURFACE_LOST_KHR;
                if (fitted && (r == VK_ERROR_INITIALIZATION_FAILED || r == VK_ERROR_FEATURE_NOT_PRESENT || r == VK_ERROR_UNKNOWN))
                {
                    std::fprintf(stderr, "[vulkan window] images of %ux%u, turned %d degrees, refused: the window's own size\n", extent.width, extent.height, turn);
                    g_plainImages = true;
                    return makeSwapchain(width, height);
                }
                return false;
            }
            s.swapchain = made;
            uint32_t n = 0;
            vkGetSwapchainImagesKHR(s.dev.device, made, &n, nullptr);
            s.images.resize(n);
            vkGetSwapchainImagesKHR(s.dev.device, made, &n, s.images.data());
            VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            for (VkImage im : s.images)
            {
                s.views.push_back(makeView(im, s.format));
                VkSemaphore x = VK_NULL_HANDLE;
                ok(vkCreateSemaphore(s.dev.device, &si, nullptr, &x), "vkCreateSemaphore (window)");
                s.renderDone.push_back(x);
            }
            s.extent = extent;
            s.madeFor = window;
            s.turn = turn;
            s.stale = false;
            char what[80] = "";
            if (fitted)
                std::snprintf(what, sizeof(what), " for a window of %ux%u, turned %d degrees", window.width, window.height, turn);
            std::fprintf(stderr, "[vulkan window] swapchain %ux%u%s, %u images, %s%s\n", extent.width, extent.height, what, n, modeName(s.mode),
                         s.dev.presentWait ? ", present_wait" : "");
            if (s.imguiReady)
                ImGui_ImplVulkan_SetMinImageCount(std::max(2u, caps.minImageCount));
            return true;
        }

        // The phone turned over, from one side to the other: the window keeps its size and only the screen's turn changes. The images
        // are still shown the right way up, but Android turns them again: made anew. Asked for now and then, and sooner when a
        // present said that they do not suit the screen.
        void lookForTurn(bool said)
        {
#if defined(__ANDROID__)
            State &s = S();
            const int64_t t = nowNs();
            if (t - s.turnLookNs < (said ? 1000000000ll : 5000000000ll))
                return;
            s.turnLookNs = t;
            VkSurfaceCapabilitiesKHR caps{};
            if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.dev.phys, s.dev.surface, &caps) == VK_SUCCESS && turnFor(&caps) != s.turn)
                s.stale = true;
#else
            (void)said;
#endif
        }

        // ---- the window's own objects, once the device is there ---------------------------------------------------
        bool ready()
        {
            State &s = S();
            if (s.imguiReady)
                return true;
            if (!s.devReady.load(std::memory_order_acquire))
                return false;
            if (s.told)
                return false;
            s.told = true; // (one try)
            VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pi.queueFamilyIndex = s.dev.family;
            if (!ok(vkCreateCommandPool(s.dev.device, &pi, nullptr, &s.pool), "vkCreateCommandPool (window)"))
                return false;
            VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ai.commandPool = s.pool;
            ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            ai.commandBufferCount = kInFlight;
            if (!ok(vkAllocateCommandBuffers(s.dev.device, &ai, s.cmd), "vkAllocateCommandBuffers (window)"))
                return false;
            VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            for (int i = 0; i < kInFlight; ++i)
                if (!ok(vkCreateSemaphore(s.dev.device, &si, nullptr, &s.acquired[i]), "vkCreateSemaphore (window)") ||
                    !ok(vkCreateFence(s.dev.device, &fi, nullptr, &s.fence[i]), "vkCreateFence (window)"))
                    return false;
            static const bool timed = onPhone() || (std::getenv("TF_NATIVE_PROFILE") && *std::getenv("TF_NATIVE_PROFILE") == '1');
            if (timed)
            {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(s.dev.phys, &props);
                VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
                qi.queryCount = 2u * kInFlight;
                if (props.limits.timestampPeriod > 0.0f && ok(vkCreateQueryPool(s.dev.device, &qi, nullptr, &s.stamps), "vkCreateQueryPool (window)"))
                    s.stampPeriod = props.limits.timestampPeriod;
            }
            VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
            sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sc.maxLod = 0.0f;
            ok(vkCreateSampler(s.dev.device, &sc, nullptr, &s.linear), "vkCreateSampler (window)");
            sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
            ok(vkCreateSampler(s.dev.device, &sc, nullptr, &s.nearest), "vkCreateSampler (window)");
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(s.window, &pw, &ph);
            if (!makeSwapchain(static_cast<uint32_t>(std::max(pw, 1)), static_cast<uint32_t>(std::max(ph, 1))) && s.format == VK_FORMAT_UNDEFINED)
                s.format = VK_FORMAT_B8G8R8A8_UNORM; // (minimised at the start: the overlays' pipeline for the usual format)
            ImGui_ImplVulkan_InitInfo ii{};
            ii.ApiVersion = s.dev.apiVersion;
            ii.Instance = s.dev.instance;
            ii.PhysicalDevice = s.dev.phys;
            ii.Device = s.dev.device;
            ii.QueueFamily = s.dev.family;
            ii.Queue = s.dev.queue;
            ii.DescriptorPoolSize = 256u;
            ii.MinImageCount = 2u;
            ii.ImageCount = std::max<uint32_t>(2u, static_cast<uint32_t>(s.images.size()));
            ii.UseDynamicRendering = true;
            ii.PipelineInfoMain.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
            ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1u;
            ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &s.format;
            ii.CheckVkResultFn = [](VkResult r) { if (r != VK_SUCCESS) std::fprintf(stderr, "[vulkan window] ImGui's Vulkan: VkResult %d\n", static_cast<int>(r)); };
            {
                std::lock_guard<std::mutex> q(s.queueMutex);
                if (!ImGui_ImplVulkan_Init(&ii))
                {
                    std::fprintf(stderr, "[vulkan window] ImGui's Vulkan renderer could not start: no pictures in the window\n");
                    return false;
                }
            }
            const char *keep = std::getenv("PS2X_SHOT_KEEP");
            s.keep = keep && *keep == '1';
            s.imguiReady = true;
            std::fprintf(stderr, "[vulkan window] the game's window is presented by Vulkan (ImGui %s for the overlays, dynamic rendering)\n", IMGUI_VERSION);
            return true;
        }

        // TF_PICTURE_LOG=<file> (tests, with PS2X_SHOT_KEEP=1): every picture of the window, small - 128 x 72 means of its
        // blocks, 3 bytes each, after the moment it was drawn (ns, 8 bytes) - to find a thing gone for a picture or two.
        void logPicture(const uint8_t *rgba, uint32_t w, uint32_t h, int64_t ns)
        {
            static std::FILE *out = [] {
                const char *name = std::getenv("TF_PICTURE_LOG");
                return name && *name ? std::fopen(name, "wb") : nullptr;
            }();
            constexpr uint32_t kW = 128u, kH = 72u;
            if (!out || w < kW || h < kH)
                return;
            uint8_t small[8u + kW * kH * 3u];
            std::memcpy(small, &ns, 8u);
            for (uint32_t y = 0; y < kH; ++y)
                for (uint32_t x = 0; x < kW; ++x)
                {
                    uint32_t sum[3] = {}, n = 0u;
                    for (uint32_t py = y * h / kH; py < (y + 1u) * h / kH; ++py)
                        for (uint32_t px = x * w / kW; px < (x + 1u) * w / kW; ++px, ++n)
                            for (int c = 0; c < 3; ++c)
                                sum[c] += rgba[(static_cast<size_t>(py) * w + px) * 4u + c];
                    for (int c = 0; c < 3; ++c)
                        small[8u + (y * kW + x) * 3u + c] = static_cast<uint8_t>(sum[c] / std::max(n, 1u));
                }
            std::fwrite(small, 1, sizeof(small), out);
            std::fflush(out);
        }

        // A frame's objects free again: its fence passed - what it drew may be written, what it let go of goes.
        void frameDone(int f)
        {
            State &s = S();
            if (s.inFlight[f])
            {
                vkWaitForFences(s.dev.device, 1, &s.fence[f], VK_TRUE, 5ull * 1000000000ull);
                vkResetFences(s.dev.device, 1, &s.fence[f]);
                s.inFlight[f] = false;
            }
            {
                std::lock_guard<std::mutex> lock(s.picMutex);
                for (Picture &p : s.pics)
                    if (p.heldBy == f)
                        p.heldBy = -1;
            }
            if (s.stamped[f])
            {
                s.stamped[f] = false;
                uint64_t t[2] = {};
                if (vkGetQueryPoolResults(s.dev.device, s.stamps, 2u * f, 2u, sizeof(t), t, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] >= t[0])
                {
                    const float ms = static_cast<float>(static_cast<double>(t[1] - t[0]) * s.stampPeriod / 1.0e6), was = nr::frame::g_windowGpuMs.load(std::memory_order_relaxed);
                    if (ms < 200.0f)
                        nr::frame::g_windowGpuMs.store(was > 0.0f ? was + 0.1f * (ms - was) : ms, std::memory_order_relaxed);
                }
            }
            if (s.fsr.stamped[f])
            {
                s.fsr.stamped[f] = false;
                uint64_t t[2] = {};
                if (vkGetQueryPoolResults(s.dev.device, s.fsr.stamps, 2u * f, 2u, sizeof(t), t, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] >= t[0])
                {
                    s.fsr.ms += static_cast<double>(t[1] - t[0]) * s.fsr.period / 1.0e6;
                    ++s.fsr.timed;
                }
                if (const int64_t now = nowNs(); s.fsr.timed && now - s.fsr.toldNs > 10000000000ll)
                {
                    if (s.fsr.toldNs)
                        std::fprintf(stderr, "[vulkan window] FSR 1: %.3f ms a picture on the GPU (%u pictures, %ux%u)\n", s.fsr.ms / s.fsr.timed, s.fsr.timed, s.fsr.out.w, s.fsr.out.h);
                    s.fsr.toldNs = now;
                    s.fsr.ms = 0.0;
                    s.fsr.timed = 0u;
                }
            }
            if (Crt &u = s.crt; u.stamped[f])
            {
                u.stamped[f] = false;
                uint64_t t[2] = {};
                if (vkGetQueryPoolResults(s.dev.device, u.stamps, 2u * f, 2u, sizeof(t), t, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] >= t[0])
                {
                    u.ms += static_cast<double>(t[1] - t[0]) * u.period / 1.0e6;
                    ++u.timed;
                }
                if (const int64_t now = nowNs(); u.timed && now - u.toldNs > 10000000000ll)
                {
                    if (u.toldNs)
                        std::fprintf(stderr, "[vulkan window] CRT filter: %.3f ms a picture on the GPU (%u pictures, %ux%u)\n", u.ms / u.timed, u.timed,
                                     u.pictures[nr::crt::kScreen].w, u.pictures[nr::crt::kScreen].h);
                    u.toldNs = now;
                    u.ms = 0.0;
                    u.timed = 0u;
                }
            }
            // (the shot this frame read back, as RGBA rows)
            if (s.shotTaken[f] && s.shotMapped[f])
            {
                s.shotTaken[f] = false;
                const uint32_t w = s.shotExtent[f].width, h = s.shotExtent[f].height;
                vmaInvalidateAllocation(s.dev.vma, s.shotAlloc[f], 0, VK_WHOLE_SIZE);
                s.last.resize(static_cast<size_t>(w) * h * 4u);
                std::memcpy(s.last.data(), s.shotMapped[f], s.last.size());
                if (s.shotBgra[f])
                    for (size_t i = 0; i < s.last.size(); i += 4u)
                        std::swap(s.last[i], s.last[i + 2u]);
                for (size_t i = 3; i < s.last.size(); i += 4u)
                    s.last[i] = 255u;
                s.lastW = static_cast<int>(w);
                s.lastH = static_cast<int>(h);
                logPicture(s.last.data(), w, h, s.shotNs[f]);
            }
        }

        // ---- FSR 1 (TODO 295): nr_swapchain.cpp's EASU and RCAS, each a triangle over a picture of the output's size -----
        void dropPass(PassImage &p)
        {
            State &s = S();
            if (p.view)
                vkDestroyImageView(s.dev.device, p.view, nullptr);
            if (p.image)
                vmaDestroyImage(s.dev.vma, p.image, p.alloc);
            p = PassImage{};
        }

        void dropFsr()
        {
            State &s = S();
            Fsr &u = s.fsr;
            if (u.outSet && s.imguiReady)
                ImGui_ImplVulkan_RemoveTexture(u.outSet);
            dropPass(u.mid);
            dropPass(u.out);
            if (u.constants)
                vmaDestroyBuffer(s.dev.vma, u.constants, u.constantsAlloc);
            if (u.stamps)
                vkDestroyQueryPool(s.dev.device, u.stamps, nullptr);
            for (VkPipeline x : {u.easu, u.rcas})
                if (x)
                    vkDestroyPipeline(s.dev.device, x, nullptr);
            if (u.pool)
                vkDestroyDescriptorPool(s.dev.device, u.pool, nullptr);
            if (u.layout)
                vkDestroyPipelineLayout(s.dev.device, u.layout, nullptr);
            if (u.setLayout)
                vkDestroyDescriptorSetLayout(s.dev.device, u.setLayout, nullptr);
            u = Fsr{};
            u.tried = true; // (the window is going: not made again)
        }

        VkShaderModule fsrModule(const char *entry, const char *profile)
        {
            namespace sh = nr::vulkan::shaders;
            using nr::vulkan::hlsl::kPresentShader;
            const sh::Baked *b = sh::find(sh::keyOf(kPresentShader, sizeof(kPresentShader) - 1u, entry, profile, {}));
            VkShaderModule m = VK_NULL_HANDLE;
            if (!b)
            {
                std::fprintf(stderr, "[vulkan window] FSR 1: its shader %s is not built in\n", entry);
                return m;
            }
            VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            ci.codeSize = static_cast<size_t>(b->count) * 4u;
            ci.pCode = b->words;
            ok(vkCreateShaderModule(S().dev.device, &ci, nullptr, &m), "vkCreateShaderModule (FSR 1)");
            return m;
        }

        VkPipeline fsrPipeline(VkShaderModule vs, VkShaderModule ps, const char *entry, VkPipelineLayout layout = VK_NULL_HANDLE, const char *vsEntry = "vsMain")
        {
            State &s = S();
            VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            stages[0].module = vs;
            stages[0].pName = vsEntry;
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[1].module = ps;
            stages[1].pName = entry;
            VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vp.viewportCount = vp.scissorCount = 1u;
            VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState ba{};
            ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            cb.attachmentCount = 1u;
            cb.pAttachments = &ba;
            const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            ds.dynamicStateCount = 2u;
            ds.pDynamicStates = dyn;
            const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
            VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            ri.colorAttachmentCount = 1u;
            ri.pColorAttachmentFormats = &format;
            VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            ci.pNext = &ri;
            ci.stageCount = 2u;
            ci.pStages = stages;
            ci.pVertexInputState = &vi;
            ci.pInputAssemblyState = &ia;
            ci.pViewportState = &vp;
            ci.pRasterizationState = &rs;
            ci.pMultisampleState = &ms;
            ci.pColorBlendState = &cb;
            ci.pDynamicState = &ds;
            ci.layout = layout ? layout : s.fsr.layout;
            VkPipeline p = VK_NULL_HANDLE;
            ok(vkCreateGraphicsPipelines(s.dev.device, VK_NULL_HANDLE, 1, &ci, nullptr, &p), "vkCreateGraphicsPipelines (FSR 1)");
            return p;
        }

        // The passes' constants (cbuffer PresentPass) of a frame in flight's pass, a uniform buffer's largest alignment apart.
        constexpr VkDeviceSize kFsrConstants = 256u;

        bool fsrReady()
        {
            State &s = S();
            Fsr &u = s.fsr;
            if (u.tried)
                return u.ok;
            u.tried = true;
            // (the registers as the backend's shaders have them - nr_vulkan_shaders.h: b0 at 0, t0 at 10)
            VkDescriptorSetLayoutBinding b[2] = {};
            b[0].binding = 0u;
            b[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            b[1].binding = 10u;
            b[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            for (VkDescriptorSetLayoutBinding &x : b)
            {
                x.descriptorCount = 1u;
                x.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            }
            VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            li.bindingCount = 2u;
            li.pBindings = b;
            const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2u * kInFlight}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2u * kInFlight}};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets = 2u * kInFlight;
            pi.poolSizeCount = 2u;
            pi.pPoolSizes = sizes;
            bool good = ok(vkCreateDescriptorSetLayout(s.dev.device, &li, nullptr, &u.setLayout), "vkCreateDescriptorSetLayout (FSR 1)") &&
                        ok(vkCreateDescriptorPool(s.dev.device, &pi, nullptr, &u.pool), "vkCreateDescriptorPool (FSR 1)");
            VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            pl.setLayoutCount = 1u;
            pl.pSetLayouts = &u.setLayout;
            good = good && ok(vkCreatePipelineLayout(s.dev.device, &pl, nullptr, &u.layout), "vkCreatePipelineLayout (FSR 1)") &&
                   makeHostBuffer(kFsrConstants * 2u * kInFlight, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, false, u.constants, u.constantsAlloc, u.mapped);
            for (int f = 0; good && f < kInFlight; ++f)
            {
                const VkDescriptorSetLayout two[2] = {u.setLayout, u.setLayout};
                VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                ai.descriptorPool = u.pool;
                ai.descriptorSetCount = 2u;
                ai.pSetLayouts = two;
                good = ok(vkAllocateDescriptorSets(s.dev.device, &ai, u.sets[f]), "vkAllocateDescriptorSets (FSR 1)");
            }
            if (good)
            {
                const VkShaderModule vs = fsrModule("vsMain", "vs_6_0"), easu = fsrModule("psEasu", "ps_6_0"), rcas = fsrModule("psRcas", "ps_6_0");
                if (vs && easu && rcas)
                {
                    u.easu = fsrPipeline(vs, easu, "psEasu");
                    u.rcas = fsrPipeline(vs, rcas, "psRcas");
                }
                for (VkShaderModule m : {vs, easu, rcas})
                    if (m)
                        vkDestroyShaderModule(s.dev.device, m, nullptr);
            }
            u.ok = good && u.easu && u.rcas;
            const char *profile = std::getenv("TF_NATIVE_PROFILE");
            if (u.ok && profile && *profile == '1')
            {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(s.dev.phys, &props);
                VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
                qi.queryCount = 2u * kInFlight;
                if (props.limits.timestampPeriod > 0.0f && ok(vkCreateQueryPool(s.dev.device, &qi, nullptr, &u.stamps), "vkCreateQueryPool (FSR 1)"))
                    u.period = props.limits.timestampPeriod;
            }
            std::fprintf(stderr, "[vulkan window] FSR 1 upscaler: %s\n", u.ok ? "ready (EASU + RCAS)" : "its passes could not be made - the window's stretch is used");
            return u.ok;
        }

        bool fsrImage(PassImage &p, uint32_t w, uint32_t h)
        {
            if (p.image && p.w == w && p.h == h)
                return true;
            dropPass(p); // (in a frame just begun: the frames before are done - newFrame)
            S().fsr.valid = false;
            if (!makeImage(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, p.image, p.alloc))
            {
                p = PassImage{};
                return false;
            }
            p.view = makeView(p.image, VK_FORMAT_R8G8B8A8_UNORM);
            p.w = w;
            p.h = h;
            return p.view != VK_NULL_HANDLE;
        }

        // A triangle over the whole of `to`, which is then ready to be read.
        void drawPass(VkCommandBuffer c, VkPipeline pipeline, VkPipelineLayout layout, VkDescriptorSet set, PassImage &to)
        {
            barrier(c, to.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            att.imageView = to.view;
            att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea = {{0, 0}, {to.w, to.h}};
            ri.layerCount = 1u;
            ri.colorAttachmentCount = 1u;
            ri.pColorAttachments = &att;
            vkCmdBeginRendering(c, &ri);
            // (Direct3D's Y up in the shader: the viewport turned over, as the backend's own - nr_vulkan.cpp setViewport)
            const VkViewport vp{0.0f, static_cast<float>(to.h), static_cast<float>(to.w), -static_cast<float>(to.h), 0.0f, 1.0f};
            vkCmdSetViewport(c, 0u, 1u, &vp);
            vkCmdSetScissor(c, 0u, 1u, &ri.renderArea);
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0u, 1u, &set, 0u, nullptr);
            vkCmdDraw(c, 3u, 1u, 0u, 0u);
            vkCmdEndRendering(c);
            barrier(c, to.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }

        void fsrPass(VkCommandBuffer c, int f, int which, VkPipeline pipeline, VkImageView from, const float src[4], PassImage &to)
        {
            State &s = S();
            Fsr &u = s.fsr;
            const VkDeviceSize at = kFsrConstants * static_cast<VkDeviceSize>(2 * f + which);
            const float constants[8] = {src[0], src[1], src[2], src[3], u.sharp, 0.0f, 0.0f, 0.0f};
            std::memcpy(static_cast<uint8_t *>(u.mapped) + at, constants, sizeof(constants));
            vmaFlushAllocation(s.dev.vma, u.constantsAlloc, at, sizeof(constants));
            const VkDescriptorBufferInfo bi{u.constants, at, sizeof(constants)};
            const VkDescriptorImageInfo ii{VK_NULL_HANDLE, from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
            w[0].dstSet = w[1].dstSet = u.sets[f][which];
            w[0].descriptorCount = w[1].descriptorCount = 1u;
            w[0].dstBinding = 0u;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w[0].pBufferInfo = &bi;
            w[1].dstBinding = 10u;
            w[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w[1].pImageInfo = &ii;
            vkUpdateDescriptorSets(s.dev.device, 2u, w, 0u, nullptr);
            drawPass(c, pipeline, u.layout, u.sets[f][which], to);
        }

        // This frame's request, recorded before the window's drawing (the submit waits for the picture at the fragment shader).
        void fsrRecord(VkCommandBuffer c, int f)
        {
            State &s = S();
            Fsr &u = s.fsr;
            if (!u.asked || s.drawn < 0)
                return;
            u.asked = false;
            if (u.valid && u.doneValue == u.value && u.doneSharp == u.sharp && std::memcmp(u.doneSrc, u.src, sizeof(u.src)) == 0)
                return; // (the same picture again: its enlarged one is still there)
            VkImageView from = VK_NULL_HANDLE;
            {
                std::lock_guard<std::mutex> lock(s.picMutex);
                from = s.pics[s.drawn].view;
            }
            if (u.stamps)
            {
                vkCmdResetQueryPool(c, u.stamps, 2u * f, 2u);
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, u.stamps, 2u * f);
            }
            const float whole[4] = {0.0f, 0.0f, static_cast<float>(u.mid.w), static_cast<float>(u.mid.h)};
            fsrPass(c, f, 0, u.easu, from, u.src, u.mid);
            fsrPass(c, f, 1, u.rcas, u.mid.view, whole, u.out);
            if (u.stamps)
            {
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, u.stamps, 2u * f + 1u);
                u.stamped[f] = true;
            }
            u.valid = true;
            u.doneValue = u.value;
            u.doneSharp = u.sharp;
            std::memcpy(u.doneSrc, u.src, sizeof(u.src));
        }

        // ---- The CRT filter (nr_crt.h): five passes, each a triangle over a picture of its size ----------------------------
        void dropCrt()
        {
            State &s = S();
            Crt &u = s.crt;
            if (u.outSet && s.imguiReady)
                ImGui_ImplVulkan_RemoveTexture(u.outSet);
            for (PassImage &p : u.pictures)
                dropPass(p);
            if (u.constants)
                vmaDestroyBuffer(s.dev.vma, u.constants, u.constantsAlloc);
            if (u.stamps)
                vkDestroyQueryPool(s.dev.device, u.stamps, nullptr);
            for (VkPipeline x : u.pipelines)
                if (x)
                    vkDestroyPipeline(s.dev.device, x, nullptr);
            if (u.pool)
                vkDestroyDescriptorPool(s.dev.device, u.pool, nullptr);
            if (u.layout)
                vkDestroyPipelineLayout(s.dev.device, u.layout, nullptr);
            if (u.setLayout)
                vkDestroyDescriptorSetLayout(s.dev.device, u.setLayout, nullptr);
            u = Crt{};
            u.tried = true; // (the window is going: not made again)
        }

        VkShaderModule crtModule(const char *entry, const char *profile)
        {
            namespace sh = nr::vulkan::shaders;
            const sh::Baked *b = sh::find(sh::keyOf(nr::crt::kHlsl, sizeof(nr::crt::kHlsl) - 1u, entry, profile, {}));
            VkShaderModule m = VK_NULL_HANDLE;
            if (!b)
            {
                std::fprintf(stderr, "[vulkan window] CRT filter: its shader %s is not built in\n", entry);
                return m;
            }
            VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            ci.codeSize = static_cast<size_t>(b->count) * 4u;
            ci.pCode = b->words;
            ok(vkCreateShaderModule(S().dev.device, &ci, nullptr, &m), "vkCreateShaderModule (CRT filter)");
            return m;
        }

        bool crtReady()
        {
            State &s = S();
            Crt &u = s.crt;
            constexpr uint32_t kPasses = nr::crt::kPasses;
            static_assert(sizeof(nr::crt::Constants) == kFsrConstants);
            if (u.tried)
                return u.ok;
            u.tried = true;
            // (nr_vulkan_shaders.h's registers: b0 at 0, t0 and t1 at 10 and 11, s0 at 20)
            VkDescriptorSetLayoutBinding b[4] = {};
            const uint32_t at[4] = {0u, 10u, 11u, 20u};
            const VkDescriptorType kinds[4] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
            for (int i = 0; i < 4; ++i)
            {
                b[i].binding = at[i];
                b[i].descriptorType = kinds[i];
                b[i].descriptorCount = 1u;
                b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            }
            b[3].pImmutableSamplers = &s.linear;
            VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            li.bindingCount = 4u;
            li.pBindings = b;
            const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kPasses * kInFlight},
                                                   {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2u * kPasses * kInFlight},
                                                   {VK_DESCRIPTOR_TYPE_SAMPLER, kPasses * kInFlight}};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets = kPasses * kInFlight;
            pi.poolSizeCount = 3u;
            pi.pPoolSizes = sizes;
            bool good = ok(vkCreateDescriptorSetLayout(s.dev.device, &li, nullptr, &u.setLayout), "vkCreateDescriptorSetLayout (CRT filter)") &&
                        ok(vkCreateDescriptorPool(s.dev.device, &pi, nullptr, &u.pool), "vkCreateDescriptorPool (CRT filter)");
            VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            pl.setLayoutCount = 1u;
            pl.pSetLayouts = &u.setLayout;
            good = good && ok(vkCreatePipelineLayout(s.dev.device, &pl, nullptr, &u.layout), "vkCreatePipelineLayout (CRT filter)") &&
                   makeHostBuffer(kFsrConstants * kPasses * kInFlight, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, false, u.constants, u.constantsAlloc, u.mapped);
            for (int f = 0; good && f < kInFlight; ++f)
            {
                VkDescriptorSetLayout all[kPasses];
                for (VkDescriptorSetLayout &x : all)
                    x = u.setLayout;
                VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                ai.descriptorPool = u.pool;
                ai.descriptorSetCount = kPasses;
                ai.pSetLayouts = all;
                good = ok(vkAllocateDescriptorSets(s.dev.device, &ai, u.sets[f]), "vkAllocateDescriptorSets (CRT filter)");
            }
            const VkShaderModule vs = good ? crtModule("crtVs", "vs_6_0") : VK_NULL_HANDLE;
            good = good && vs;
            for (uint32_t p = 0; good && p < kPasses; ++p)
            {
                const VkShaderModule ps = crtModule(nr::crt::kHlslEntries[p], "ps_6_0");
                if (ps)
                {
                    u.pipelines[p] = fsrPipeline(vs, ps, nr::crt::kHlslEntries[p], u.layout, "crtVs");
                    vkDestroyShaderModule(s.dev.device, ps, nullptr);
                }
                good = u.pipelines[p] != VK_NULL_HANDLE;
            }
            if (vs)
                vkDestroyShaderModule(s.dev.device, vs, nullptr);
            u.ok = good;
            const char *profile = std::getenv("TF_NATIVE_PROFILE");
            if (u.ok && profile && *profile == '1')
            {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(s.dev.phys, &props);
                VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
                qi.queryCount = 2u * kInFlight;
                if (props.limits.timestampPeriod > 0.0f && ok(vkCreateQueryPool(s.dev.device, &qi, nullptr, &u.stamps), "vkCreateQueryPool (CRT filter)"))
                    u.period = props.limits.timestampPeriod;
            }
            std::fprintf(stderr, "[vulkan window] CRT filter: %s\n", u.ok ? "ready" : "its passes could not be made - the picture is shown without it");
            return u.ok;
        }

        void crtPass(VkCommandBuffer c, int f, int which, VkImageView from, VkImageView halo, PassImage &to)
        {
            State &s = S();
            Crt &u = s.crt;
            const VkDeviceSize at = kFsrConstants * static_cast<VkDeviceSize>(nr::crt::kPasses * f + which);
            std::memcpy(static_cast<uint8_t *>(u.mapped) + at, u.c[which].k, sizeof(u.c[which].k));
            vmaFlushAllocation(s.dev.vma, u.constantsAlloc, at, sizeof(u.c[which].k));
            const VkDescriptorBufferInfo bi{u.constants, at, sizeof(u.c[which].k)};
            const VkDescriptorImageInfo ii[2] = {{VK_NULL_HANDLE, from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, halo, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
            VkWriteDescriptorSet w[3] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
            for (int i = 0; i < 3; ++i)
            {
                w[i].dstSet = u.sets[f][which];
                w[i].descriptorCount = 1u;
                w[i].dstBinding = i == 0 ? 0u : 9u + static_cast<uint32_t>(i);
                w[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            }
            w[0].pBufferInfo = &bi;
            w[1].pImageInfo = &ii[0];
            w[2].pImageInfo = &ii[1];
            vkUpdateDescriptorSets(s.dev.device, 3u, w, 0u, nullptr);
            drawPass(c, u.pipelines[which], u.layout, u.sets[f][which], to);
        }

        // This frame's request, recorded before the window's drawing (after the platform's textures are copied up).
        void crtRecord(VkCommandBuffer c, int f)
        {
            State &s = S();
            Crt &u = s.crt;
            if (!u.asked)
                return;
            u.asked = false;
            if (u.valid)
                return;
            VkImageView from = VK_NULL_HANDLE;
            if (u.movie)
                from = u.movie->view;
            else if (s.drawn >= 0)
            {
                std::lock_guard<std::mutex> lock(s.picMutex);
                from = s.pics[s.drawn].view;
            }
            if (!from)
                return;
            if (u.stamps)
            {
                vkCmdResetQueryPool(c, u.stamps, 2u * f, 2u);
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, u.stamps, 2u * f);
            }
            for (int p = 0; p < nr::crt::kPasses; ++p)
            {
                // (the glow is made from the signal's picture, and the tube reads both)
                const VkImageView source = p == nr::crt::kTv ? from : u.pictures[p == nr::crt::kScreen ? nr::crt::kSignal : p - 1].view;
                crtPass(c, f, p, source, p == nr::crt::kScreen ? u.pictures[nr::crt::kGlowDown].view : source, u.pictures[p]);
            }
            if (u.stamps)
            {
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, u.stamps, 2u * f + 1u);
                u.stamped[f] = true;
            }
            u.valid = true;
        }

        // ---- the platform's presenter -------------------------------------------------------------------------------
        bool open(void *window)
        {
            S().window = static_cast<SDL_Window *>(window);
            return true; // (the device comes later: until then no picture is drawn)
        }

        void close()
        {
            deviceGone();
        }

        bool newFrame()
        {
            State &s = S();
            if (!ready())
                return false;
            // Both frames' work done before this one changes the textures' pixels or the pictures held (the window's
            // work is small: a copy and the overlays).
            for (int f = 0; f < kInFlight; ++f)
                frameDone(f);
            for (Tex *t : s.texRetired)
                dropTex(t);
            s.texRetired.clear();
            // Window pictures let go by the render thread (made again at another size): their sets go now.
            {
                std::lock_guard<std::mutex> lock(s.picMutex);
                for (Retired &r : s.retired)
                    dropPictureObjects(r);
                s.retired.clear();
            }
            s.drawn = -1;
            s.drawnValue = 0;
            s.fsr.asked = false;
            s.crt.asked = false;
            s.frameOpen = true;
            ImGui_ImplVulkan_NewFrame();
            return true;
        }

        void uploadTextures(VkCommandBuffer c)
        {
            State &s = S();
            for (Tex *t : s.textures)
            {
                if (!t->dirty || !t->image || !t->mapped)
                    continue;
                t->dirty = false;
                std::memcpy(t->mapped, t->pixels.data(), t->pixels.size());
                vmaFlushAllocation(s.dev.vma, t->stagingAlloc, 0, VK_WHOLE_SIZE);
                barrier(c, t->image, t->fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
                t->fresh = false;
                VkBufferImageCopy region{};
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
                region.imageExtent = {static_cast<uint32_t>(t->w), static_cast<uint32_t>(t->h), 1u};
                vkCmdCopyBufferToImage(c, t->staging, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                barrier(c, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            }
        }

        bool ensureOffscreen(uint32_t w, uint32_t h)
        {
            State &s = S();
            if (s.offscreen && s.offscreenExtent.width == w && s.offscreenExtent.height == h)
                return true;
            if (s.offscreen)
            {
                {
                    std::lock_guard<std::mutex> q(s.queueMutex);
                    vkQueueWaitIdle(s.dev.queue);
                }
                vkDestroyImageView(s.dev.device, s.offscreenView, nullptr);
                vmaDestroyImage(s.dev.vma, s.offscreen, s.offscreenAlloc);
                s.offscreen = VK_NULL_HANDLE;
            }
            if (!makeImage(w, h, s.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, s.offscreen, s.offscreenAlloc))
                return false;
            s.offscreenView = makeView(s.offscreen, s.format);
            s.offscreenExtent = {w, h};
            return true;
        }

        void present(void *drawData)
        {
            State &s = S();
            if (!s.frameOpen)
                return;
            s.frameOpen = false;
            const int f = s.frame;
            s.frame = (s.frame + 1) % kInFlight;
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(s.window, &pw, &ph);
            const SDL_WindowFlags wf = SDL_GetWindowFlags(s.window);
            // A hidden or minimised window (PS2X_WINDOW_HIDDEN test runs): no present - with FIFO its acquire would wait
            // for the screen - the overlays drawn into an image of the window's size instead, for the shots.
            const bool unseen = (wf & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) != 0 || pw <= 0 || ph <= 0;
            uint32_t imageIndex = 0u;
            VkImage target = VK_NULL_HANDLE;
            VkImageView targetView = VK_NULL_HANDLE;
            VkExtent2D extent{};
            int turn = 0;
            bool acquired = false, waited = false;
#if defined(__ANDROID__)
            if (!unseen && !surfaceReady())
            {
                ++s.notPresented;
                return;
            }
#endif
            if (!unseen)
            {
                if (s.swapchain && (s.stale || s.madeFor.width != static_cast<uint32_t>(pw) || s.madeFor.height != static_cast<uint32_t>(ph) ||
                                    s.syncAsked != ps2_host_present::sync()))
                    makeSwapchain(static_cast<uint32_t>(pw), static_cast<uint32_t>(ph));
                else if (!s.swapchain)
                    makeSwapchain(static_cast<uint32_t>(pw), static_cast<uint32_t>(ph));
                // (present_wait: the picture before the last on the screen first - at most one picture waiting in the queue)
                if (s.swapchain && s.dev.presentWait && s.presentId >= 2u)
                {
                    const VkResult w = vkWaitForPresentKHR(s.dev.device, s.swapchain, s.presentId - 1u, 100ull * 1000000ull);
                    if (w == VK_SUCCESS)
                    {
                        const int64_t t = nowNs();
                        s.shownNs.push_back(t);
                        while (s.shownNs.size() > 120u)
                            s.shownNs.pop_front();
                        // (the shortest gap between two pictures reaching the screen, over the last ones: the refresh,
                        // when the pictures come at least as often as the screen refreshes)
                        double best = 0.0;
                        for (size_t i = 1; i < s.shownNs.size(); ++i)
                        {
                            const double ms = static_cast<double>(s.shownNs[i] - s.shownNs[i - 1u]) / 1.0e6;
                            if (ms > 2.0 && (best == 0.0 || ms < best))
                                best = ms;
                        }
                        s.refreshMs.store(best, std::memory_order_relaxed);
                    }
                    else if (w == VK_ERROR_OUT_OF_DATE_KHR)
                        s.stale = true;
                }
                if (s.swapchain && !s.stale)
                {
                    // A phone gives an image that its screen is still showing, and the submit that waits for it holds the GPU's one queue:
                    // the game's next frames wait behind it, and the pictures come at a whole number of the screen's refreshes - a phone
                    // at 90 Hz gave 45 a second, to the hundredth of a millisecond, where its GPU had room for 60. So the image is waited
                    // for here, before the submit, while the GPU goes on with the game's frames. (TF_VK_ACQUIRE=gpu: as before.)
                    static const bool here = onPhone() && !(std::getenv("TF_VK_ACQUIRE") && std::strcmp(std::getenv("TF_VK_ACQUIRE"), "gpu") == 0);
                    if (here && !s.acquiredFence)
                    {
                        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
                        ok(vkCreateFence(s.dev.device, &fi, nullptr, &s.acquiredFence), "vkCreateFence (window)");
                    }
                    waited = here && s.acquiredFence;
                    const VkResult r = vkAcquireNextImageKHR(s.dev.device, s.swapchain, 100ull * 1000000ull, waited ? VK_NULL_HANDLE : s.acquired[f],
                                                             waited ? s.acquiredFence : VK_NULL_HANDLE, &imageIndex);
                    if ((r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) && waited)
                    {
                        if (vkWaitForFences(s.dev.device, 1, &s.acquiredFence, VK_TRUE, 1000ull * 1000000ull) != VK_SUCCESS)
                        {
                            s.acquiredFence = VK_NULL_HANDLE; // (still to be signalled: another one the next time, and another swapchain)
                            s.stale = true;
                            ++s.notPresented;
                            return;
                        }
                        vkResetFences(s.dev.device, 1, &s.acquiredFence);
                    }
                    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR)
                    {
                        acquired = true;
                        s.stale = suboptimal(r);
                        target = s.images[imageIndex];
                        targetView = s.views[imageIndex];
                        extent = s.extent;
                        turn = s.turn;
                    }
                    else if (r == VK_ERROR_OUT_OF_DATE_KHR)
                        s.stale = true;
                    else if (r != VK_TIMEOUT && r != VK_NOT_READY)
                    {
                        ok(r, "vkAcquireNextImageKHR (window)");
                        s.surfaceLost = s.surfaceLost || r == VK_ERROR_SURFACE_LOST_KHR;
                    }
                }
                if (!acquired)
                {
                    ++s.notPresented;
                    return;
                }
            }
            else
            {
                turn = turnFor(nullptr);
                const VkExtent2D images = bufferFor({static_cast<uint32_t>(std::max(pw, 1)), static_cast<uint32_t>(std::max(ph, 1))}, turn);
                if (!s.keep || !ensureOffscreen(images.width, images.height))
                {
                    ++s.notPresented;
                    return;
                }
                target = s.offscreen;
                targetView = s.offscreenView;
                extent = s.offscreenExtent;
                ++s.notPresented; // (drawn for the shots, not shown)
            }
            VkCommandBuffer c = s.cmd[f];
            vkResetCommandBuffer(c, 0);
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkBeginCommandBuffer(c, &bi);
            if (s.stamps)
            {
                // (from the frames before it done to its own: BOTTOM_OF_PIPE both)
                vkCmdResetQueryPool(c, s.stamps, 2u * f, 2u);
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.stamps, 2u * f);
            }
            uploadTextures(c);
            fsrRecord(c, f);
            crtRecord(c, f);
            barrier(c, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo att{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            att.imageView = targetView;
            att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            att.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
            VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
            ri.renderArea = {{0, 0}, extent};
            ri.layerCount = 1u;
            ri.colorAttachmentCount = 1u;
            ri.pColorAttachments = &att;
            if (turn != 0 || nr::frame::windowShare() != 1.0f)
                fitDrawing(static_cast<ImDrawData *>(drawData), extent, turn);
            std::unique_lock<std::mutex> q(s.queueMutex); // (ImGui's Vulkan may submit its texture changes while drawing)
            vkCmdBeginRendering(c, &ri);
            ImGui_ImplVulkan_RenderDrawData(static_cast<ImDrawData *>(drawData), c);
            vkCmdEndRendering(c);
            const bool shot = s.keep && (s.transferSrc || unseen);
            if (shot)
            {
                const VkDeviceSize bytes = static_cast<VkDeviceSize>(extent.width) * extent.height * 4u;
                if (!s.shotBuf[f] || s.shotExtent[f].width != extent.width || s.shotExtent[f].height != extent.height)
                {
                    if (s.shotBuf[f])
                        vmaDestroyBuffer(s.dev.vma, s.shotBuf[f], s.shotAlloc[f]);
                    s.shotBuf[f] = VK_NULL_HANDLE;
                    makeHostBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, s.shotBuf[f], s.shotAlloc[f], s.shotMapped[f]);
                    s.shotExtent[f] = extent;
                }
                if (s.shotBuf[f])
                {
                    barrier(c, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                    VkBufferImageCopy region{};
                    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
                    region.imageExtent = {extent.width, extent.height, 1u};
                    vkCmdCopyImageToBuffer(c, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.shotBuf[f], 1, &region);
                    VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                    toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
                    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
                    if (acquired)
                        barrier(c, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
                    s.shotTaken[f] = true;
                    s.shotNs[f] = nowNs();
                    s.shotBgra[f] = s.format == VK_FORMAT_B8G8R8A8_UNORM;
                }
                else if (acquired)
                    barrier(c, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
            }
            else if (acquired)
                barrier(c, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
            if (s.stamps)
            {
                vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.stamps, 2u * f + 1u);
                s.stamped[f] = true;
            }
            vkEndCommandBuffer(c);
            // The submit: after the acquire (the swapchain image free), and - on the GPU - after the frame that copied
            // the window picture it draws (the timeline's value). The CPU never waits for the frame.
            VkSemaphore waits[2];
            VkPipelineStageFlags stages[2];
            uint64_t values[2] = {0u, 0u};
            uint32_t nWaits = 0u;
            if (acquired && !waited)
            {
                waits[nWaits] = s.acquired[f];
                stages[nWaits] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
                values[nWaits++] = 0u;
            }
            if (s.drawn >= 0 && s.drawnValue && s.dev.timeline)
            {
                waits[nWaits] = s.dev.timeline;
                stages[nWaits] = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
                values[nWaits++] = s.drawnValue;
                std::lock_guard<std::mutex> lock(s.picMutex);
                s.pics[s.drawn].heldBy = f;
            }
            VkTimelineSemaphoreSubmitInfo ts{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
            ts.waitSemaphoreValueCount = nWaits;
            ts.pWaitSemaphoreValues = values;
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            si.pNext = &ts;
            si.waitSemaphoreCount = nWaits;
            si.pWaitSemaphores = waits;
            si.pWaitDstStageMask = stages;
            si.commandBufferCount = 1u;
            si.pCommandBuffers = &c;
            if (acquired)
            {
                si.signalSemaphoreCount = 1u;
                si.pSignalSemaphores = &s.renderDone[imageIndex];
            }
            if (!ok(vkQueueSubmit(s.dev.queue, 1, &si, s.fence[f]), "vkQueueSubmit (window)"))
            {
                s.stamped[f] = false;
                return;
            }
            s.inFlight[f] = true;
            {
                std::lock_guard<std::mutex> lock(s.picMutex);
                s.submittedValue = std::max(s.submittedValue, s.drawnValue);
            }
            s.picCv.notify_all(); // (waitTurn: the game's next frame may go behind this one)
            if (acquired)
            {
                VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
                pi.waitSemaphoreCount = 1u;
                pi.pWaitSemaphores = &s.renderDone[imageIndex];
                pi.swapchainCount = 1u;
                pi.pSwapchains = &s.swapchain;
                pi.pImageIndices = &imageIndex;
                VkPresentIdKHR pid{VK_STRUCTURE_TYPE_PRESENT_ID_KHR};
                const uint64_t id = s.presentId + 1u;
                if (s.dev.presentId)
                {
                    pid.swapchainCount = 1u;
                    pid.pPresentIds = &id;
                    pi.pNext = &pid;
                }
                const VkResult r = vkQueuePresentKHR(s.dev.queue, &pi);
                if (s.dev.presentId)
                    s.presentId = id;
                if (r == VK_ERROR_OUT_OF_DATE_KHR || suboptimal(r))
                    s.stale = true;
                else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
                {
                    ok(r, "vkQueuePresentKHR (window)");
                    s.surfaceLost = s.surfaceLost || r == VK_ERROR_SURFACE_LOST_KHR;
                }
                else
                    lookForTurn(r == VK_SUBOPTIMAL_KHR);
                ++s.presented;
            }
        }

        uint64_t makeTexture(int width, int height, bool linear)
        {
            if (width <= 0 || height <= 0)
                return 0u;
            Tex *t = new Tex;
            t->w = width;
            t->h = height;
            t->linear = linear;
            t->pixels.assign(static_cast<size_t>(width) * height * 4u, 0u);
            S().textures.push_back(t);
            return reinterpret_cast<uint64_t>(t);
        }

        void updateTexture(uint64_t texture, const void *pixels, int pitch)
        {
            Tex *t = reinterpret_cast<Tex *>(texture);
            if (!t || !pixels)
                return;
            const size_t row = static_cast<size_t>(t->w) * 4u;
            for (int y = 0; y < t->h; ++y)
                std::memcpy(t->pixels.data() + y * row, static_cast<const uint8_t *>(pixels) + static_cast<size_t>(y) * pitch, row);
            t->dirty = true;
            ++t->version;
        }

        void setTextureFilter(uint64_t texture, bool linear)
        {
            Tex *t = reinterpret_cast<Tex *>(texture);
            if (t && t->linear != linear)
            {
                t->linear = linear;
                t->setStale = true;
            }
        }

        void dropTexture(uint64_t texture)
        {
            State &s = S();
            Tex *t = reinterpret_cast<Tex *>(texture);
            if (!t)
                return;
            s.textures.erase(std::remove(s.textures.begin(), s.textures.end(), t), s.textures.end());
            if (s.crt.movie == t)
            {
                s.crt.movie = nullptr;
                s.crt.asked = s.crt.valid = false;
            }
            if (!s.imguiReady)
            {
                delete t;
                return;
            }
            s.texRetired.push_back(t); // (after the frames that may draw it)
        }

        // The texture's ImGui descriptor set, its image made on first use (the device exists by then: in a frame).
        uint64_t imguiTexture(uint64_t texture)
        {
            State &s = S();
            Tex *t = reinterpret_cast<Tex *>(texture);
            if (!t || !s.imguiReady)
                return 0u;
            if (!t->image)
            {
                if (!makeImage(static_cast<uint32_t>(t->w), static_cast<uint32_t>(t->h), VK_FORMAT_R8G8B8A8_UNORM,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, t->image, t->alloc) ||
                    !makeHostBuffer(t->pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false, t->staging, t->stagingAlloc, t->mapped))
                    return 0u;
                t->view = makeView(t->image, VK_FORMAT_R8G8B8A8_UNORM);
                t->dirty = t->fresh = t->setStale = true;
            }
            if (t->setStale)
            {
                if (t->set)
                    ImGui_ImplVulkan_RemoveTexture(t->set); // (not drawn since: the frames before are done)
                t->set = ImGui_ImplVulkan_AddTexture(t->linear ? s.linear : s.nearest, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                t->setStale = false;
            }
            return reinterpret_cast<uint64_t>(t->set);
        }

        bool readLastPicture(void *rgba, int width, int height)
        {
            State &s = S();
            if (!s.keep)
            {
                s.keep = true;
                std::fprintf(stderr, "[vulkan window] a shot of the window: each picture kept from now on (PS2X_SHOT_KEEP=1 from the start)\n");
            }
            if (s.last.empty() || width <= 0 || height <= 0)
                return false;
            const bool sideways = s.turn == 90 || s.turn == 270;
            if (s.lastW == width && s.lastH == height && s.turn == 0)
            {
                std::memcpy(rgba, s.last.data(), s.last.size());
                return true;
            }
            if (!onPhone() && s.turn == 0) // (a window whose size changed meanwhile: the next picture's)
                return false;
            // (a phone's: its images are smaller than the window and turned as the screen is, shareOf and turnFor - told as the window)
            if (std::abs(static_cast<int64_t>(sideways ? s.lastH : s.lastW) * height - static_cast<int64_t>(sideways ? s.lastW : s.lastH) * width) >
                static_cast<int64_t>(2 * (width + height)) * 2)
                return false;
            const auto *from = reinterpret_cast<const uint8_t *>(s.last.data());
            auto *to = static_cast<uint8_t *>(rgba);
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x, to += 4)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width), v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
                    const float px = s.turn == 90 ? 1.0f - v : s.turn == 180 ? 1.0f - u : s.turn == 270 ? v : u;
                    const float py = s.turn == 90 ? u : s.turn == 180 ? 1.0f - v : s.turn == 270 ? 1.0f - u : v;
                    const float fx = std::max(0.0f, px * static_cast<float>(s.lastW) - 0.5f), fy = std::max(0.0f, py * static_cast<float>(s.lastH) - 0.5f);
                    const int x0 = std::min(static_cast<int>(fx), static_cast<int>(s.lastW) - 1), y0 = std::min(static_cast<int>(fy), static_cast<int>(s.lastH) - 1);
                    const int x1 = std::min(x0 + 1, static_cast<int>(s.lastW) - 1), y1 = std::min(y0 + 1, static_cast<int>(s.lastH) - 1);
                    const float ax = fx - static_cast<float>(x0), ay = fy - static_cast<float>(y0);
                    const auto at = [&](int cx, int cy, int k) { return static_cast<float>(from[(static_cast<size_t>(cy) * s.lastW + cx) * 4u + k]); };
                    for (int k = 0; k < 4; ++k)
                        to[k] = static_cast<uint8_t>((at(x0, y0, k) * (1.0f - ax) + at(x1, y0, k) * ax) * (1.0f - ay) +
                                                     (at(x0, y1, k) * (1.0f - ax) + at(x1, y1, k) * ax) * ay + 0.5f);
                }
            return true;
        }
    }

    // ---- the API ----------------------------------------------------------------------------------------------------
    bool beforeWindow()
    {
        if (!ps2_platform::sdl3())
            return false;
        ps2_platform::Presenter p;
        p.name = "Vulkan";
        p.windowFlags = SDL_WINDOW_VULKAN;
        p.open = open;
        p.close = close;
        p.newFrame = newFrame;
        p.present = present;
        p.makeTexture = makeTexture;
        p.updateTexture = updateTexture;
        p.setTextureFilter = setTextureFilter;
        p.dropTexture = dropTexture;
        p.imguiTexture = imguiTexture;
        p.readLastPicture = readLastPicture;
        ps2_platform::setPresenter(p);
        S().wanted = true;
        std::fprintf(stderr, "[vulkan window] Vulkan presents the game's window (SDL3's)\n");
        return true;
    }

    bool on() { return S().wanted; }
    SDL_Window *sdlWindow()
    {
        if (!S().wanted)
            return nullptr;
        // (the device may be made on its thread before the main thread has made the window: waited for, 15 s at most)
        const auto until = Clock::now() + std::chrono::seconds(15);
        void *w = ps2_platform::sdlWindow();
        while (!w && Clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            w = ps2_platform::sdlWindow();
        }
        if (!w)
            std::fprintf(stderr, "[vulkan window] no window from the platform after 15 s\n");
        return static_cast<SDL_Window *>(w);
    }
    std::mutex &queueMutex() { return S().queueMutex; }

    void deviceReady(const Device &device)
    {
        State &s = S();
        {
            std::lock_guard<std::mutex> lock(s.devMutex);
            s.dev = device;
        }
        s.devReady.store(true, std::memory_order_release);
    }

    void deviceGone()
    {
        // The window is going (the game's end): no more pictures taken or presented. What the render thread may still
        // copy into - the window pictures - and the platform's textures stay until the process ends (the backend's
        // device does too); the window's own objects go before SDL's window does.
        State &s = S();
        {
            std::lock_guard<std::mutex> lock(s.picMutex);
            if (!s.devReady.load(std::memory_order_acquire))
                return;
            s.devReady.store(false, std::memory_order_release);
        }
        {
            std::lock_guard<std::mutex> q(s.queueMutex);
            vkQueueWaitIdle(s.dev.queue);
        }
        for (int f = 0; f < kInFlight; ++f)
            frameDone(f);
        dropFsr();
        dropCrt();
        if (s.imguiReady)
            ImGui_ImplVulkan_Shutdown(); // (its descriptor sets go with its pool: nothing is drawn any more)
        s.imguiReady = false;
        if (s.offscreen)
        {
            vkDestroyImageView(s.dev.device, s.offscreenView, nullptr);
            vmaDestroyImage(s.dev.vma, s.offscreen, s.offscreenAlloc);
            s.offscreen = VK_NULL_HANDLE;
        }
        for (int f = 0; f < kInFlight; ++f)
        {
            if (s.shotBuf[f])
                vmaDestroyBuffer(s.dev.vma, s.shotBuf[f], s.shotAlloc[f]);
            s.shotBuf[f] = VK_NULL_HANDLE;
            if (s.fence[f])
                vkDestroyFence(s.dev.device, s.fence[f], nullptr);
            if (s.acquired[f])
                vkDestroySemaphore(s.dev.device, s.acquired[f], nullptr);
            s.fence[f] = VK_NULL_HANDLE;
            s.acquired[f] = VK_NULL_HANDLE;
        }
        if (s.stamps)
            vkDestroyQueryPool(s.dev.device, s.stamps, nullptr);
        s.stamps = VK_NULL_HANDLE;
        if (s.acquiredFence)
            vkDestroyFence(s.dev.device, s.acquiredFence, nullptr);
        s.acquiredFence = VK_NULL_HANDLE;
        dropSwapchainParts();
        if (s.swapchain)
            vkDestroySwapchainKHR(s.dev.device, s.swapchain, nullptr);
        s.swapchain = VK_NULL_HANDLE;
        if (s.pool)
            vkDestroyCommandPool(s.dev.device, s.pool, nullptr);
        s.pool = VK_NULL_HANDLE;
        if (s.linear)
            vkDestroySampler(s.dev.device, s.linear, nullptr);
        if (s.nearest)
            vkDestroySampler(s.dev.device, s.nearest, nullptr);
        s.linear = s.nearest = VK_NULL_HANDLE;
    }

    bool takeFree(uint32_t width, uint32_t height, VkFormat format, Target &out)
    {
        State &s = S();
        if (!width || !height)
            return false;
        std::lock_guard<std::mutex> lock(s.picMutex);
        if (!s.devReady.load(std::memory_order_acquire))
            return false;
        int pick = -1;
        for (int i = 0; i < kPictures; ++i)
            if (i != s.newest && s.pics[i].heldBy < 0 && !s.pics[i].pending && (pick < 0 || s.pics[i].value < s.pics[pick].value))
                pick = i;
        if (pick < 0)
            return false;
        Picture &p = s.pics[pick];
        if (!p.image || p.w != width || p.h != height || p.format != format)
        {
            if (p.image)
                s.retired.push_back(Retired{p.image, p.alloc, p.view, p.set}); // (its set is the window's: let go there)
            p.image = VK_NULL_HANDLE;
            p.view = VK_NULL_HANDLE;
            p.set = VK_NULL_HANDLE;
            p.alloc = nullptr;
            if (!makeImage(width, height, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, p.image, p.alloc))
            {
                p = Picture{};
                return false;
            }
            p.view = makeView(p.image, format);
            p.w = width;
            p.h = height;
            p.format = format;
            p.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            ++p.generation;
        }
        out.index = pick;
        out.image = p.image;
        out.layout = p.layout;
        p.pending = true;
        p.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; // (where the frame's copy leaves it)
        return true;
    }

    uint64_t nextValue()
    {
        return ++S().nextValue;
    }

    void published(int index, uint64_t value, bool has3D, uint64_t tick, int64_t dueNs, int64_t readyNs)
    {
        State &s = S();
        {
            std::lock_guard<std::mutex> lock(s.picMutex);
            if (index < 0 || index >= kPictures)
                return;
            Picture &p = s.pics[index];
            p.pending = false;
            p.value = value;
            p.has3D = has3D;
            p.tick = tick;
            p.dueNs = dueNs;
            // (the pacer's: when the GPU was seen done with it; without the pacer, the submit - the window's own submit then
            // waits for it on the GPU)
            p.readyNs = readyNs ? readyNs : nowNs();
            ++s.handed;
            if (!s.newestTaken)
                ++s.replaced;
            s.newestTaken = false;
            s.newest = index;
            ++s.serial;
            s.lastNs = p.readyNs;
        }
        s.picCv.notify_all();
    }

    void released(int index, uint64_t value)
    {
        State &s = S();
        std::lock_guard<std::mutex> lock(s.picMutex);
        if (index < 0 || index >= kPictures)
            return;
        Picture &p = s.pics[index];
        p.pending = false;
        if (value)
            p.value = value;
        else
            p.layout = VK_IMAGE_LAYOUT_UNDEFINED; // (its copy never ran)
        s.picCv.notify_all();
    }

    bool latest(unsigned int &texture, int &width, int &height, uint64_t &serial, bool &has3D, uint64_t &tick, int64_t &dueNs, int64_t &readyNs)
    {
        State &s = S();
        if (!s.imguiReady || !s.frameOpen)
            return false;
        int index = -1;
        Picture copy;
        {
            std::lock_guard<std::mutex> lock(s.picMutex);
            if (s.newest < 0)
                return false;
            index = s.newest;
            Picture &p = s.pics[index];
            if (!p.set || p.setGeneration != p.generation)
            {
                // (the window's thread: ImGui's descriptor sets are made here only; the old set's image is a retired one)
                p.set = ImGui_ImplVulkan_AddTexture(s.linear, p.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                p.setGeneration = p.generation;
            }
            p.heldBy = s.frame; // (the frame about to be presented draws it: never written until that frame is done)
            if (!s.newestTaken)
            {
                s.newestTaken = true;
                s.takenNs = nowNs();
            }
            copy = p;
            serial = s.serial;
        }
        s.drawn = index;
        s.drawnValue = copy.value;
        const uint64_t set = reinterpret_cast<uint64_t>(copy.set);
        if (!s.pictureTexture)
            s.pictureTexture = ps2_platform::registerExternalTexture(set, static_cast<int>(copy.w), static_cast<int>(copy.h));
        else
            ps2_platform::updateExternalTexture(s.pictureTexture, set, static_cast<int>(copy.w), static_cast<int>(copy.h));
        texture = s.pictureTexture;
        width = static_cast<int>(copy.w);
        height = static_cast<int>(copy.h);
        has3D = copy.has3D;
        tick = copy.tick;
        dueNs = copy.dueNs;
        readyNs = copy.readyNs;
        return texture != 0u;
    }

    bool upscale(unsigned int texture, const float src[4], int outWidth, int outHeight, float sharpness, bool stretched, unsigned int &out)
    {
        State &s = S();
        Fsr &u = s.fsr;
        // (only the picture this frame draws, on the window's thread, between its newFrame and its present)
        if (!s.imguiReady || !s.frameOpen || s.drawn < 0 || !texture || texture != s.pictureTexture || outWidth <= 0 || outHeight <= 0 || !fsrReady())
            return false;
        const uint32_t w = static_cast<uint32_t>(outWidth), h = static_cast<uint32_t>(outHeight);
        const bool again = !u.out.image || u.out.w != w || u.out.h != h || u.outStretched != stretched || !u.outSet;
        if (again && u.outSet)
        {
            ImGui_ImplVulkan_RemoveTexture(u.outSet);
            u.outSet = VK_NULL_HANDLE;
        }
        if (!fsrImage(u.mid, w, h) || !fsrImage(u.out, w, h))
            return false;
        if (again)
        {
            u.outSet = ImGui_ImplVulkan_AddTexture(stretched ? s.linear : s.nearest, u.out.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            u.outStretched = stretched;
            const uint64_t set = reinterpret_cast<uint64_t>(u.outSet);
            if (!u.texture)
                u.texture = ps2_platform::registerExternalTexture(set, outWidth, outHeight);
            else
                ps2_platform::updateExternalTexture(u.texture, set, outWidth, outHeight);
        }
        u.asked = true;
        u.value = s.drawnValue;
        std::memcpy(u.src, src, sizeof(u.src));
        u.sharp = sharpness;
        if (again && u.toldSizes < 8u)
        {
            ++u.toldSizes;
            std::fprintf(stderr, "[vulkan window] FSR 1: %.0fx%.0f -> %dx%d%s\n", src[2], src[3], outWidth, outHeight, stretched ? " (stretched to the window)" : "");
        }
        out = u.texture;
        return out != 0u;
    }

    bool crt(unsigned int texture, int width, int height, const float src[4], int outWidth, int outHeight, int lines, unsigned int &out)
    {
        State &s = S();
        Crt &u = s.crt;
        if (!s.imguiReady || !s.frameOpen || !texture || outWidth <= 0 || outHeight <= 0 || !crtReady())
            return false;
        Tex *movie = nullptr;
        uint64_t value = s.drawnValue;
        if (texture != s.pictureTexture)
        {
            movie = reinterpret_cast<Tex *>(ps2_platform::textureHandle(texture));
            if (std::find(s.textures.begin(), s.textures.end(), movie) == s.textures.end() || !imguiTexture(reinterpret_cast<uint64_t>(movie)))
                return false;
            value = movie->version;
        }
        else if (s.drawn < 0)
            return false;
        nr::crt::Size sizes[nr::crt::kPasses];
        bool again = !u.outSet;
        for (int p = 0; p < nr::crt::kPasses; ++p)
        {
            sizes[p] = nr::crt::sizeOf(static_cast<nr::crt::Pass>(p), outWidth, outHeight, lines);
            const PassImage &i = u.pictures[p];
            again = again || !i.image || i.w != static_cast<uint32_t>(sizes[p].w) || i.h != static_cast<uint32_t>(sizes[p].h);
        }
        if (again && u.asked) // (this frame draws the pictures as they are already)
            return false;
        if (again)
        {
            if (u.outSet)
                ImGui_ImplVulkan_RemoveTexture(u.outSet);
            u.outSet = VK_NULL_HANDLE;
            u.valid = false;
            for (int p = 0; p < nr::crt::kPasses; ++p)
                if (!fsrImage(u.pictures[p], static_cast<uint32_t>(sizes[p].w), static_cast<uint32_t>(sizes[p].h)))
                    return false;
            u.outSet = ImGui_ImplVulkan_AddTexture(s.nearest, u.pictures[nr::crt::kScreen].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            const uint64_t set = reinterpret_cast<uint64_t>(u.outSet);
            if (!u.texture)
                u.texture = ps2_platform::registerExternalTexture(set, outWidth, outHeight);
            else
                ps2_platform::updateExternalTexture(u.texture, set, outWidth, outHeight);
            if (u.toldSizes < 8u)
            {
                ++u.toldSizes;
                std::fprintf(stderr, "[vulkan window] CRT filter: %.0fx%.0f -> %dx%d, by %d lines\n", src[2], src[3], outWidth, outHeight, lines);
            }
        }
        // (the same picture with the same settings: the one drawn last is still there)
        const bool same = u.valid && u.movie == movie && u.value == value;
        nr::crt::Constants c[nr::crt::kPasses];
        nr::crt::constants(src, width, height, outWidth, outHeight, lines, false, onPhone(), nr::frame::windowShare(), c);
        u.valid = same && std::memcmp(c, u.c, sizeof(c)) == 0;
        std::memcpy(u.c, c, sizeof(c));
        u.movie = movie;
        u.value = value;
        u.asked = true;
        out = u.texture;
        return out != 0u;
    }

    bool waitNewer(uint64_t serial, int64_t untilNs, int64_t &lastNs)
    {
        State &s = S();
        std::unique_lock<std::mutex> lock(s.picMutex);
        const auto until = Clock::time_point(std::chrono::nanoseconds(untilNs));
        s.picCv.wait_until(lock, until, [&] { return s.serial != serial; });
        lastNs = s.lastNs;
        return s.serial != serial;
    }

    bool onPhone()
    {
        static const bool is = [] {
            if (const char *e = std::getenv("TF_PHONE"); e && *e)
                return *e == '1';
#if defined(__ANDROID__)
            return true;
#else
            return false;
#endif
        }();
        return is;
    }

    // With the graphics chip full, the game's frames fill its queue two deep, and each of the window's waits behind them: every other
    // picture is drawn for nothing - a phone drew 36 a second and showed 18. Once a quarter of the pictures handed over (of 16) were
    // replaced before the window drew them, the two take turns: a frame is submitted once the window has submitted the picture before
    // the last, so the queue holds one of each, and its picture is handed over as soon as it is ready (the pacer's steady delay would
    // leave the chip idle meanwhile). With time to spare there are more pictures on their way and none is wasted, so it is tried without
    // again after 5 seconds - and after 10, 20, up to 60 while it still needs it.
    bool waitTurn(int index)
    {
        static const bool on = [] {
            const char *e = std::getenv("TF_VK_TURNS");
            return e && *e ? *e == '1' : onPhone();
        }();
        if (!on)
            return false;
        State &s = S();
        const int64_t now = nowNs();
        std::unique_lock<std::mutex> lock(s.picMutex);
        if (now - s.takenNs >= 250000000ll) // (a window that takes nothing: hidden, a film, a load)
        {
            s.turns = false;
            s.handed = s.replaced = 0u;
            s.countedNs = now;
            return false;
        }
        if (s.turns && now >= s.turnsUntilNs)
        {
            s.turns = false;
            s.handed = s.replaced = s.fine = 0u;
            s.countedNs = now;
        }
        if (!s.turns && s.handed >= 16u)
        {
            // (full: these frames' time on the GPU and the window's, against the time they took. With time to spare the pictures go to
            // waste for another reason - a screen slower than the limit chosen - and turns would mend nothing.)
            const double busyMs = s.handed * nr::gpuFrameMs(0.50, 16u) + (s.handed - s.replaced) * static_cast<double>(nr::frame::g_windowGpuMs.load(std::memory_order_relaxed));
            const bool wasted = 4u * s.replaced >= s.handed && busyMs > 0.70 * static_cast<double>(now - s.countedNs) / 1.0e6;
            if (wasted)
            {
                s.turns = true;
                s.turnsUntilNs = now + s.turnsForNs;
                if (s.turnsTold++ < 6u)
                    std::fprintf(stderr, "[vulkan window] the graphics chip is full: %u of %u pictures drawn and not shown - the game and the window take turns for %.0f s\n",
                                 s.replaced, s.handed, static_cast<double>(s.turnsForNs) / 1.0e9);
                s.turnsForNs = std::min<int64_t>(2 * s.turnsForNs, 60000000000ll);
            }
            else if (++s.fine >= 8u)
                s.turnsForNs = 5000000000ll;
            s.handed = s.replaced = 0u;
            s.countedNs = now;
        }
        if (!s.turns)
            return false;
        s.picCv.wait_until(lock, Clock::time_point(std::chrono::nanoseconds(now + 30000000ll)), [&] {
            int coming = s.newest >= 0 && s.pics[s.newest].value > s.submittedValue ? 1 : 0;
            for (int i = 0; i < kPictures; ++i)
                coming += i != index && s.pics[i].pending ? 1 : 0;
            return coming <= 1;
        });
        return true;
    }

    void takeCounts(uint64_t &presented, uint64_t &notPresented)
    {
        presented = S().presented.exchange(0u);
        notPresented = S().notPresented.exchange(0u);
    }

    double refreshMs() { return S().refreshMs.load(std::memory_order_relaxed); }
}

#endif
