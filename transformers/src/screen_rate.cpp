// The screen's refresh: screen_rate.h has the long form.

#include "screen_rate.h"

#include "raylib.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>

int tfFrameCapWanted();     // (overrides.cpp)
void tfScreenRateChanged(); // (overrides.cpp)
#if defined(__ANDROID__)
int androidScreenRate(int limit); // (android_main.cpp)
#endif

namespace screen_rate
{
    namespace
    {
        std::atomic<int> g_now{0};

        int look()
        {
            // TF_SCREEN_RATE_TEST=<Hz>, or <Hz>,<Hz> (tests): that refresh, the second one after 10 seconds.
            if (static const char *test = std::getenv("TF_SCREEN_RATE_TEST"); test && *test)
            {
                static const auto start = std::chrono::steady_clock::now();
                int a = 0, b = 0;
                const int given = std::sscanf(test, "%d,%d", &a, &b);
                return given == 2 && std::chrono::steady_clock::now() - start > std::chrono::seconds(10) ? b : a;
            }
#if defined(__ANDROID__)
            return androidScreenRate(tfFrameCapWanted());
#else
            const int hz = GetMonitorRefreshRate(GetCurrentMonitor());
            // (59.94, 119.88 and 143.86 Hz are said as 59, 119 and 143)
            return hz == 59 || hz == 119 || hz == 143 || hz == 164 || hz == 239 ? hz + 1 : hz;
#endif
        }
    }

    void frame()
    {
        static std::chrono::steady_clock::time_point next{};
        const auto time = std::chrono::steady_clock::now();
        if (time < next || !IsWindowReady())
            return;
        next = time + std::chrono::seconds(1);
        const int hz = look(), was = g_now.load(std::memory_order_relaxed);
        if (hz <= 0 || hz == was)
            return;
        g_now.store(hz, std::memory_order_relaxed);
        std::fprintf(stderr, "[screen] %d Hz%s\n", hz, was ? " now" : "");
        tfScreenRateChanged();
    }

    int now() { return g_now.load(std::memory_order_relaxed); }
}
