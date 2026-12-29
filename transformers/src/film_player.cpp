// A film with a time line (film_player.h has the long form).
//
// The film is an MPEG program stream in packs of 16 KB: MPEG-2 video with a whole picture every half second and one stereo
// track of PS2 ADPCM, both with their times. Going somewhere is a search of the file by those times, then decoding from the
// whole picture before the moment asked for. The sound card's calls are the clock; without one, the time that goes by.

#include "film_player.h"

#if defined(PS2X_ENABLE_DEBUG_UI)

#include "../../PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Mpeg2Decoder.h"
#include "hd_movies.h"
#include "imgui.h"
#include "menu_style.h"
#include "menu_text.h"
#include "mod_menu.h"
#include "raylib.h"
#include "runtime/ps2_audio_stream.h"
#include "runtime/ps2_limiter.h"
#include "runtime/ps2_settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace film_player
{
    namespace
    {
        namespace fs = std::filesystem;
        using Clock = std::chrono::steady_clock;

        constexpr double kRate = 48000.0;
        constexpr uint64_t kPack = 16384u;
        constexpr double kLoudness = -16.0; // (LUFS: what films and music are given on phones and televisions)

        // ---- the file's packets, from any place on ----
        struct Packet
        {
            bool video = false;
            int64_t pts = -1;
            const uint8_t *data = nullptr; // (until the next one is asked for)
            size_t size = 0;
        };
        class Packets
        {
        public:
            uint64_t size = 0;

            bool open(const fs::path &file)
            {
                m_file.open(file, std::ios::binary);
                std::error_code e;
                size = fs::file_size(file, e);
                return m_file.is_open() && !e && size > kPack;
            }
            void go(uint64_t where)
            {
                m_file.clear();
                m_file.seekg(static_cast<std::streamoff>(where));
                m_have.clear();
                m_at = 0;
                m_inStep = false;
            }
            bool next(Packet &p)
            {
                for (;;)
                {
                    if (!fill(20))
                        return false;
                    const uint8_t *b = m_have.data() + m_at;
                    if (b[0] || b[1] || b[2] != 1u || (!m_inStep && b[3] != 0xBAu)) // (from the middle of a pack: on to the next)
                    {
                        ++m_at;
                        continue;
                    }
                    const uint8_t code = b[3];
                    if (code == 0xBA)
                    {
                        m_inStep = true;
                        m_at += (b[4] & 0xC0u) == 0x40u ? 14u + (b[13] & 7u) : 12u;
                        continue;
                    }
                    if (code < 0xBB)
                    {
                        m_at += 4u;
                        continue;
                    }
                    const size_t n = 6u + (static_cast<size_t>(b[4]) << 8 | b[5]);
                    if (!fill(n))
                        return false;
                    b = m_have.data() + m_at;
                    m_at += n;
                    const bool video = (code & 0xF0u) == 0xE0u;
                    if ((!video && code != 0xBD) || n < 9u || (b[6] & 0xC0u) != 0x80u || 9u + b[8] > n)
                        continue;
                    p.video = video;
                    p.pts = -1;
                    if ((b[7] & 0x80u) && b[8] >= 5u)
                        p.pts = static_cast<int64_t>(b[9] >> 1 & 7) << 30 | static_cast<int64_t>(b[10]) << 22 | static_cast<int64_t>(b[11] >> 1) << 15 |
                                static_cast<int64_t>(b[12]) << 7 | b[13] >> 1;
                    p.data = b + 9u + b[8];
                    p.size = n - 9u - b[8];
                    return true;
                }
            }

        private:
            bool fill(size_t need)
            {
                while (m_have.size() - m_at < need)
                {
                    m_have.erase(m_have.begin(), m_have.begin() + static_cast<std::ptrdiff_t>(m_at));
                    m_at = 0;
                    const size_t had = m_have.size();
                    m_have.resize(had + 8u * kPack);
                    m_file.read(reinterpret_cast<char *>(m_have.data() + had), static_cast<std::streamsize>(8u * kPack));
                    const size_t got = static_cast<size_t>(m_file.gcount());
                    m_have.resize(had + got);
                    if (got == 0u)
                        return false;
                }
                return true;
            }
            std::ifstream m_file;
            std::vector<uint8_t> m_have;
            size_t m_at = 0;
            bool m_inStep = false;
        };

        // ---- the track: blocks of 28 samples in 16 bytes, 32 bytes of each side in turn ----
        constexpr double kBytesASecond = kRate / 28.0 * 32.0;
        class Track
        {
        public:
            bool there = false; // (its header said it is one this reads)

            // The start of the film: the track's header is in the first packet.
            void begin(const Packet &p)
            {
                const uint8_t *d = p.data + 4;
                const auto word = [d](size_t at) { uint32_t v; std::memcpy(&v, d + at, 4); return v; };
                there = p.size > 44u + 64u && std::memcmp(d, "SShd", 4) == 0 && word(8) == 16u && word(12) == 48000u && word(16) == 2u && word(20) == 32u;
                m_first = p.pts;
            }
            // From another place on: the next packet says which part of the track it has.
            void lost()
            {
                m_placed = false;
                m_left.clear();
                std::memset(m_old, 0, sizeof(m_old));
            }
            // The packet's samples (`to` gets them, -1 to 1), and when the first of them is heard, in 1/90000 s from the track's start.
            void add(const Packet &p, std::vector<float> &to, double &at)
            {
                to.clear();
                if (!there || p.size <= 4u)
                    return;
                const uint8_t *d = p.data + 4;
                size_t n = p.size - 4u;
                if (!m_placed)
                {
                    if (p.pts < 0)
                        return;
                    size_t skip = 0;
                    if (n > 40u && std::memcmp(d, "SShd", 4) == 0)
                        skip = 40u, m_byte = 0;
                    else
                    {
                        // (its time is a whole number of 1/90000 s, 0.6 bytes: the blocks' own first bytes settle which one it is)
                        const int64_t about = std::llround(static_cast<double>(p.pts - m_first) / 90000.0 * kBytesASecond);
                        int64_t found = -1;
                        for (const int off : {0, 1, -1, 2, -2, 3, -3})
                            if (about + off >= 0 && blocksAt(d, n, about + off))
                            {
                                found = about + off;
                                break;
                            }
                        if (found < 0)
                            return;
                        skip = static_cast<size_t>((64 - found % 64) % 64);
                        m_byte = found + static_cast<int64_t>(skip);
                    }
                    if (skip >= n)
                        return;
                    d += skip, n -= skip;
                    m_placed = true;
                }
                m_left.insert(m_left.end(), d, d + n);
                const size_t pairs = m_left.size() / 64u;
                at = static_cast<double>(m_byte) / kBytesASecond * 90000.0;
                to.resize(pairs * 112u);
                for (size_t i = 0; i < pairs; ++i)
                    for (size_t side = 0; side < 2u; ++side)
                        for (size_t b = 0; b < 2u; ++b)
                            block(m_left.data() + i * 64u + side * 32u + b * 16u, m_old[side], to.data() + (i * 56u + b * 28u) * 2u + side);
                m_byte += static_cast<int64_t>(pairs * 64u);
                m_left.erase(m_left.begin(), m_left.begin() + static_cast<std::ptrdiff_t>(pairs * 64u));
            }

        private:
            static bool blocksAt(const uint8_t *d, size_t n, int64_t byte)
            {
                for (size_t i = static_cast<size_t>((16 - byte % 16) % 16); i + 1u < n; i += 16u)
                    if ((d[i] & 15u) > 12u || d[i] >> 4 > 4u || d[i + 1u] > 7u)
                        return false;
                return true;
            }
            static void block(const uint8_t *b, float old[2], float *to)
            {
                static constexpr float k1[5] = {0.0f, 60.0f / 64, 115.0f / 64, 98.0f / 64, 122.0f / 64}, k2[5] = {0.0f, 0.0f, -52.0f / 64, -55.0f / 64, -60.0f / 64};
                const int filter = std::min(b[0] >> 4, 4), shift = std::min(b[0] & 15, 12);
                const float unit = static_cast<float>(4096 >> shift);
                for (int i = 0; i < 28; ++i)
                {
                    const int q = (b[2 + i / 2] >> (i & 1 ? 4 : 0) & 15) ^ 8;
                    const float v = std::clamp(static_cast<float>(q - 8) * unit + old[0] * k1[filter] + old[1] * k2[filter], -32768.0f, 32767.0f);
                    old[1] = old[0], old[0] = v;
                    to[2 * i] = v / 32768.0f;
                }
            }
            int64_t m_first = 0, m_byte = 0;
            bool m_placed = false;
            std::vector<uint8_t> m_left;
            float m_old[2][2] = {};
        };

        // ---- how loud it is (ITU-R BS.1770: what is heard more counts more; the quiet parts are left out) ----
        class Loudness
        {
        public:
            void part() { std::memset(m_z, 0, sizeof(m_z)), m_sum = 0.0, m_n = 0; } // (another place of the film)
            void add(const std::vector<float> &s)
            {
                static constexpr double a[2][5] = {{1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585},
                                                   {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621}};
                for (size_t i = 0; i + 1u < s.size(); i += 2u)
                {
                    for (size_t c = 0; c < 2u; ++c)
                    {
                        double x = s[i + c];
                        for (int f = 0; f < 2; ++f)
                        {
                            double *z = m_z[c][f];
                            const double y = a[f][0] * x + z[0];
                            z[0] = a[f][1] * x - a[f][3] * y + z[1];
                            z[1] = a[f][2] * x - a[f][4] * y;
                            x = y;
                        }
                        m_sum += x * x;
                    }
                    if (++m_n == 19200)
                        m_blocks.push_back(m_sum / m_n), m_sum = 0.0, m_n = 0;
                }
            }
            double lufs() const
            {
                const auto level = [](double power) { return -0.691 + 10.0 * std::log10(power + 1e-12); };
                double over = -70.0, mean = -99.0;
                for (int pass = 0; pass < 2; ++pass)
                {
                    double sum = 0.0;
                    size_t n = 0;
                    for (const double b : m_blocks)
                        if (level(b) > over)
                            sum += b, ++n;
                    if (n == 0u)
                        return -99.0;
                    mean = level(sum / static_cast<double>(n));
                    over = std::max(over, mean - 10.0);
                }
                return mean;
            }

        private:
            double m_z[2][2][2] = {}, m_sum = 0.0;
            int m_n = 0;
            std::vector<double> m_blocks;
        };

        // ---- what the threads share ----
        struct Picture
        {
            double time = 0.0;
            int width = 0, height = 0;
            std::vector<uint32_t> pixels;
        };
        struct Shared
        {
            std::mutex mutex;
            std::condition_variable wake;
            bool quit = false, ready = false, failed = false;
            double length = 0.0, step = 1.0 / 30.0;
            Rectangle lit{0, 0, 0, 0}; // (the film's picture without the black it was made with)

            bool seekAsked = true, seeking = true; // (asked for; not there yet)
            double seekTo = 0.0;

            std::deque<Picture> pictures;
            std::vector<std::vector<uint32_t>> spare;
            std::deque<int16_t> sound;
            double at = 0.0; // (the moment of the next sample to be played)
            bool hasSound = false, over = false; // (over: the file read to its end)
            bool playing = true;
            Clock::time_point stamp{};
            uint64_t starved = 0;
        };
        Shared &g = *new Shared; // (the sound card's thread may outlive the program's statics)
        std::thread g_thread;
        std::atomic<bool> g_open{false}, g_begin{false}, g_device{false};
        std::atomic<float> g_boost{1.0f};  // (the volume's part over 100%)
        std::atomic<int64_t> g_drawnAt{0}; // (the window's last drawing: none for a while, no sound either)
        std::vector<std::pair<std::string, double>> g_left; // (where each film was left)
        std::mutex g_fileMutex;
        fs::path g_asked, g_file; // (asked for; the one playing)

        int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

        std::FILE *g_dump = nullptr;
        uint32_t g_dumped = 0;
        void dump(const int16_t *samples, unsigned frames)
        {
            static const char *name = std::getenv("TF_FILM_DUMP");
            if (!name || !*name)
                return;
            if (!g_dump && (g_dump = std::fopen(name, "wb")) != nullptr)
            {
                const uint32_t head[11] = {0x46464952u, 0xFFFFFFFFu, 0x45564157u, 0x20746D66u, 16u, 0x00020001u, 48000u, 192000u, 0x00100004u, 0x61746164u, 0xFFFFFFFFu};
                std::fwrite(head, 4, 11, g_dump);
            }
            if (g_dump)
                std::fwrite(samples, 4, frames, g_dump), g_dumped += frames;
        }
        void dumpDone()
        {
            if (!g_dump)
                return;
            const uint32_t data = g_dumped * 4u, all = data + 36u;
            std::fseek(g_dump, 4, SEEK_SET), std::fwrite(&all, 4, 1, g_dump);
            std::fseek(g_dump, 40, SEEK_SET), std::fwrite(&data, 4, 1, g_dump);
            std::fclose(g_dump);
            g_dump = nullptr, g_dumped = 0;
        }

        // The next frames of sound, and with them the film's clock.
        void take(void *buffer, unsigned int frames)
        {
            int16_t *out = static_cast<int16_t *>(buffer);
            std::memset(out, 0, static_cast<size_t>(frames) * 4u);
            std::lock_guard<std::mutex> lock(g.mutex);
            g.stamp = Clock::now();
            if (!g.ready || g.quit || !g.playing || g.seeking || nowMs() - g_drawnAt.load(std::memory_order_relaxed) > 400)
                return;
            unsigned played = 0;
            const unsigned have = std::min<unsigned>(frames, static_cast<unsigned>(g.sound.size() / 2u));
            for (; played < have; ++played)
            {
                out[2u * played] = g.sound.front(), g.sound.pop_front();
                out[2u * played + 1u] = g.sound.front(), g.sound.pop_front();
            }
            if (played < frames && (g.over || (!g.hasSound && !g.pictures.empty()))) // (no sound left, or none at all: the pictures go on)
                played = frames;
            g.starved += frames - played;
            g.at = std::min(g.at + played / kRate, g.length);
            dump(out, frames);
            g.wake.notify_one();
        }

        // The moment to show. (While it plays: the sound just given is heard some 40 ms later.)
        double momentLocked()
        {
            if (!g.playing || g.seeking || g.stamp == Clock::time_point{})
                return g.at;
            return std::max(0.0, g.at - 0.04 + std::min(0.04, std::chrono::duration<double>(Clock::now() - g.stamp).count()));
        }

        // ---- the reading thread ----
        class Film
        {
        public:
            bool open(const fs::path &file)
            {
                if (!m_packets.open(file))
                    return false;
                // The start: the track's header, the pictures' (kept, to begin anywhere with it).
                m_packets.go(0);
                std::vector<uint8_t> video;
                Packet p;
                bool sound = false;
                for (int i = 0; i < 200 && !(sound && video.size() > 65536u) && m_packets.next(p); ++i)
                    if (p.video)
                    {
                        if (m_start < 0 && p.pts >= 0)
                            m_start = p.pts;
                        video.insert(video.end(), p.data, p.data + p.size);
                    }
                    else if (!sound && p.size > 44u)
                    {
                        sound = true;
                        m_track.begin(p);
                        m_soundStart = p.pts;
                    }
                const size_t head = find(video, 0, 0xB3), group = head == kNone ? kNone : std::min(find(video, head, 0xB8), find(video, head, 0x00));
                if (group == kNone || m_start < 0)
                    return false;
                m_head.assign(video.begin() + static_cast<std::ptrdiff_t>(head), video.begin() + static_cast<std::ptrdiff_t>(group));
                static constexpr double rates[9] = {0.0, 24000.0 / 1001, 24.0, 25.0, 30000.0 / 1001, 30.0, 50.0, 60000.0 / 1001, 60.0};
                const int code = m_head.size() > 7u ? m_head[7] & 15 : 0;
                m_step = 90000.0 / (code >= 1 && code <= 8 ? rates[code] : 30.0);
                // The end: the last picture's time.
                m_packets.go((m_packets.size - std::min<uint64_t>(m_packets.size, 2u << 20)) / kPack * kPack);
                int64_t last = m_start;
                while (m_packets.next(p))
                    if (p.video)
                        last = std::max(last, p.pts);
                m_length = (static_cast<double>(last - m_start) + m_step) / 90000.0;
                survey();
                return true;
            }

            // Everything from `seconds` on is what read() gives next.
            void go(double seconds)
            {
                const double from = std::max(0.0, seconds - 0.75) * 90000.0 + static_cast<double>(m_start); // (a whole picture lies in between)
                uint64_t low = 0, high = m_packets.size / kPack;
                while (low + 1u < high && seconds > 0.75)
                {
                    const uint64_t middle = (low + high) / 2u;
                    m_packets.go(middle * kPack);
                    Packet p;
                    int64_t at = -1;
                    for (int i = 0; i < 64 && at < 0 && m_packets.next(p); ++i)
                        at = p.pts;
                    (at >= 0 && static_cast<double>(at) <= from ? low : high) = middle;
                }
                m_packets.go(low * kPack);
                m_decoder = std::make_unique<ps2_mpeg2::Decoder>();
                m_track.lost();
                m_begun = false;
                m_video.clear();
                m_marks.clear();
                m_from = seconds;
                m_last = -1.0;
                m_over = false;
                m_limiter = Ps2Limiter{};
            }

            // One packet more, into the pictures and the sound.
            void read()
            {
                Packet p;
                if (m_over)
                    return;
                const auto sink = [this](const ps2_mpeg2::Picture &picture) { shown(picture); };
                if (!m_packets.next(p))
                {
                    m_decoder->flush(sink);
                    m_over = true;
                    std::lock_guard<std::mutex> lock(g.mutex);
                    if (!g.seekAsked)
                        g.over = true, g.seeking = false;
                    return;
                }
                if (!p.video)
                    heard(p);
                else if (m_begun)
                    m_decoder->feed(p.data, p.size, p.pts, sink);
                else
                    begin(p, sink);
            }

            double length() const { return m_length; }
            double step() const { return m_step / 90000.0; }
            bool hasSound() const { return m_track.there; }
            double loud() const { return m_loud; }
            double gain() const { return m_gain; }
            Rectangle lit() const { return m_lit; }

        private:
            static constexpr size_t kNone = ~size_t{0};
            static size_t find(const std::vector<uint8_t> &v, size_t from, uint8_t code)
            {
                for (size_t i = from; i + 4u <= v.size(); ++i)
                    if (!v[i] && !v[i + 1u] && v[i + 2u] == 1u && v[i + 3u] == code)
                        return i;
                return kNone;
            }

            // The pictures from the first whole one on: what is before it needs others that were not read.
            void begin(const Packet &p, const ps2_mpeg2::Sink &sink)
            {
                if (p.pts >= 0)
                    m_marks.emplace_back(m_video.size(), p.pts);
                m_video.insert(m_video.end(), p.data, p.data + p.size);
                size_t at = find(m_video, 0, 0xB3);
                const bool head = at != kNone;
                if (!head && (at = find(m_video, 0, 0xB8)) == kNone)
                {
                    if (m_video.size() < (4u << 20))
                        return;
                    at = 0;
                }
                // Its time: a packet's is of the first picture that starts in it, which may be one before.
                int64_t time = -1;
                for (const auto &[where, pts] : m_marks)
                {
                    if (where > at && time >= 0)
                        break;
                    double t = static_cast<double>(pts);
                    for (size_t i = find(m_video, where, 0x00); i != kNone && i < at; i = find(m_video, i + 4u, 0x00))
                        t += m_step;
                    time = std::llround(t);
                }
                if (!head)
                    m_decoder->feed(m_head.data(), m_head.size(), -1, sink);
                m_begun = true;
                m_decoder->feed(m_video.data() + at, m_video.size() - at, time, sink);
                m_video.clear();
                m_marks.clear();
            }

            void shown(const ps2_mpeg2::Picture &p)
            {
                const double time = p.pts90k >= 0 ? static_cast<double>(p.pts90k - m_start) / 90000.0 : m_last < 0.0 ? m_from : m_last + m_step / 90000.0;
                m_last = time;
                if (time < m_from - m_step / 180000.0)
                    return;
                Picture made;
                {
                    std::lock_guard<std::mutex> lock(g.mutex);
                    if (!g.spare.empty())
                        made.pixels = std::move(g.spare.back()), g.spare.pop_back();
                }
                made.time = time, made.width = p.width, made.height = p.height;
                made.pixels.resize(static_cast<size_t>(p.width) * static_cast<size_t>(p.height));
                ps2_mpeg2::toRgba(p, reinterpret_cast<uint8_t *>(made.pixels.data()), true);
                std::lock_guard<std::mutex> lock(g.mutex);
                if (!g.seekAsked)
                    g.pictures.push_back(std::move(made));
            }

            void heard(const Packet &p)
            {
                double at = 0.0;
                m_track.add(p, m_samples, at);
                if (m_samples.empty())
                    return;
                const double time = (at + static_cast<double>(m_soundStart - m_start)) / 90000.0;
                const size_t skip = time >= m_from ? 0u : std::min(m_samples.size() / 2u, static_cast<size_t>((m_from - time) * kRate + 0.5));
                const float gain = static_cast<float>(std::pow(10.0, m_gain / 20.0)) * g_boost.load(std::memory_order_relaxed);
                m_out.clear();
                for (size_t i = skip * 2u; i < m_samples.size(); i += 2u)
                {
                    float l = m_samples[i] * gain, r = m_samples[i + 1u] * gain;
                    m_limiter.run(l, r);
                    m_out.push_back(static_cast<int16_t>(std::lround(l * 32767.0f)));
                    m_out.push_back(static_cast<int16_t>(std::lround(r * 32767.0f)));
                }
                std::lock_guard<std::mutex> lock(g.mutex);
                if (!g.seekAsked)
                    g.sound.insert(g.sound.end(), m_out.begin(), m_out.end());
            }

            // A look at places all over the film: how loud it is, and which part of its picture is ever lit.
            void survey()
            {
                constexpr int kPlaces = 32;
                Loudness loudness;
                int left = 1 << 30, top = 1 << 30, right = 0, bottom = 0, width = 0, height = 0;
                const auto look = [&](const ps2_mpeg2::Picture &p)
                {
                    width = p.width, height = p.height;
                    const auto lit = [&p](int x, int y) { return p.plane[0][y * p.stride[0] + x] > 34u; };
                    for (int y = 0; y < p.height; ++y)
                    {
                        int n = 0;
                        for (int x = 0; x < p.width; ++x)
                            n += lit(x, y);
                        if (n * 50 > p.width) // (more than specks)
                            top = std::min(top, y), bottom = std::max(bottom, y + 1);
                    }
                    for (int x = 0; x < p.width; ++x)
                    {
                        int n = 0;
                        for (int y = 0; y < p.height; ++y)
                            n += lit(x, y);
                        if (n * 50 > p.height)
                            left = std::min(left, x), right = std::max(right, x + 1);
                    }
                };
                for (int i = 0; i < kPlaces && !quits(); ++i)
                {
                    m_packets.go(static_cast<uint64_t>((i + 0.5) / kPlaces * static_cast<double>(m_packets.size / kPack)) * kPack);
                    m_track.lost();
                    loudness.part();
                    std::vector<uint8_t> video;
                    size_t pairs = 0;
                    bool looked = false;
                    Packet p;
                    for (int n = 0; n < 600 && (pairs < 40000u || !looked) && m_packets.next(p); ++n)
                    {
                        if (!p.video)
                        {
                            double at = 0.0;
                            m_track.add(p, m_samples, at);
                            loudness.add(m_samples);
                            pairs += m_samples.size() / 2u;
                        }
                        else if (!looked)
                        {
                            video.insert(video.end(), p.data, p.data + p.size);
                            const size_t head = find(video, 0, 0xB3), picture = head == kNone ? kNone : find(video, head, 0x00);
                            const size_t after = picture == kNone ? kNone : std::min(find(video, picture + 4u, 0x00), find(video, picture + 4u, 0xB3));
                            if (after == kNone)
                                continue;
                            ps2_mpeg2::Decoder decoder;
                            decoder.feed(video.data() + head, after - head, 0, look);
                            decoder.flush(look);
                            looked = true;
                        }
                        if (!m_track.there)
                            pairs = 40000u;
                    }
                }
                m_loud = loudness.lufs();
                m_gain = m_loud < -60.0 ? 0.0 : std::clamp(kLoudness - m_loud, -10.0, 14.0);
                if (width == 0 || right <= left || bottom <= top)
                    return;
                const auto side = [](int bar, int size) { return bar * 40 > size && bar * 3 < size ? (bar + 2) & ~1 : 0; }; // (a film mostly dark is left alone)
                const int l = side(left, width), r = side(width - right, width), a = side(top, height), b = side(height - bottom, height);
                m_lit = Rectangle{static_cast<float>(l), static_cast<float>(a), static_cast<float>(width - l - r), static_cast<float>(height - a - b)};
            }

            static bool quits()
            {
                std::lock_guard<std::mutex> lock(g.mutex);
                return g.quit;
            }

            Packets m_packets;
            Track m_track;
            std::unique_ptr<ps2_mpeg2::Decoder> m_decoder;
            Ps2Limiter m_limiter;
            std::vector<uint8_t> m_head, m_video;
            std::vector<std::pair<size_t, int64_t>> m_marks;
            std::vector<float> m_samples;
            std::vector<int16_t> m_out;
            int64_t m_start = -1, m_soundStart = 0;
            double m_step = 3000.0, m_length = 0.0, m_from = 0.0, m_last = -1.0, m_loud = -99.0, m_gain = 0.0;
            Rectangle m_lit{0, 0, 0, 0};
            bool m_begun = false, m_over = false;
        };

        void readerLoop(fs::path file)
        {
            Film film;
            const auto t0 = Clock::now();
            const bool good = film.open(file);
            {
                std::lock_guard<std::mutex> lock(g.mutex);
                g.failed = !good;
                g.ready = good;
                g.length = film.length();
                g.step = film.step();
                g.hasSound = film.hasSound();
                g.lit = film.lit();
            }
            if (!good)
            {
                std::fprintf(stderr, "[film] not a film this can read: %s\n", file.filename().string().c_str());
                return;
            }
            std::fprintf(stderr, "[film] %s: %.1f s long, %.2f pictures a second, sound at %.1f LUFS (%+.1f dB), its picture %.0fx%.0f at %.0f,%.0f; looked at in %.0f ms\n",
                         file.filename().string().c_str(), film.length(), 1.0 / film.step(), film.loud(), film.gain(), film.lit().width, film.lit().height,
                         film.lit().x, film.lit().y, std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            auto ticked = Clock::now();
            auto asked = ticked;
            double owed = 0.0;
            std::vector<int16_t> scratch;
            for (;;)
            {
                double to = -1.0;
                bool more = false;
                {
                    std::unique_lock<std::mutex> lock(g.mutex);
                    if (g.quit)
                        return;
                    if (g.seekAsked)
                    {
                        to = g.seekTo;
                        g.seekAsked = false;
                        g.seeking = true;
                        g.over = false;
                        g.at = to;
                        g.sound.clear();
                        while (!g.pictures.empty())
                            g.spare.push_back(std::move(g.pictures.front().pixels)), g.pictures.pop_front();
                    }
                    else
                    {
                        const bool enough = !g.hasSound || g.sound.size() / 2u > 12000u;
                        if (g.seeking && !g.pictures.empty() && enough)
                        {
                            g.seeking = false;
                            std::fprintf(stderr, "[film] at %.2f s (asked for %.2f), %.0f ms\n", g.pictures.front().time, g.at,
                                         std::chrono::duration<double, std::milli>(Clock::now() - asked).count());
                        }
                        more = !g.over && (g.pictures.size() < 12u || (!enough && g.pictures.size() < 45u));
                        if (!more)
                            g.wake.wait_for(lock, std::chrono::milliseconds(4));
                    }
                }
                if (to >= 0.0)
                {
                    asked = Clock::now();
                    film.go(to);
                }
                else if (more)
                    film.read();
                // Without a sound card the time that goes by takes the sound.
                const auto now = Clock::now();
                if (!g_device.load())
                {
                    owed = std::min(owed + std::chrono::duration<double>(now - ticked).count() * kRate, 9600.0);
                    if (const unsigned n = static_cast<unsigned>(owed); n >= 240u)
                    {
                        scratch.resize(static_cast<size_t>(n) * 2u);
                        take(scratch.data(), n);
                        owed -= n;
                    }
                }
                ticked = now;
            }
        }

        // ---- the window's side ----
        AudioStream g_stream{};
        bool g_streamMade = false;
        Texture2D g_texture{};
        bool g_texturePicture = false; // (this film's first one is in it)
        std::vector<uint32_t> g_pixels;
        uint32_t g_shown = 0;

        struct Controls
        {
            bool armed = false; // the press that opened it has been let go
            int64_t since = 0;  // the last sign of the player: the controls go a while after
            bool dragging = false, wasPlaying = false;
            double dragTo = 0.0;
            int64_t draggedAt = 0;
            bool pressing = false, showing = false;
            ImVec2 mouse{-1.0f, -1.0f};
            int64_t tapAt = 0;
            float tapX = 0.0f;
            int stepShown = 0; // (the seconds of the last steps, beside the picture's middle)
            int64_t stepAt = 0;
        };
        Controls g_controls;

        void seek(double to)
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            g.seekTo = std::clamp(to, 0.0, std::max(0.0, g.length - 0.5));
            g.seekAsked = g.seeking = true;
            g.at = g.seekTo;
            g.wake.notify_one();
        }

        void soundSettings()
        {
            const bool on = ps2_settings::choice("PS2X_AUDIO") != "0";
            const std::string v = ps2_settings::choice("PS2X_AUDIO_VOLUME");
            const float volume = !on ? 0.0f : v.empty() ? 1.0f : std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 2.0f);
            g_boost = std::max(1.0f, volume);
            static float set = -1.0f;
            if (g_streamMade && set != std::min(1.0f, volume))
                SetAudioStreamVolume(g_stream, set = std::min(1.0f, volume));
        }

        std::string timeText(double seconds)
        {
            const int s = static_cast<int>(seconds + 0.001);
            char text[32];
            if (s >= 3600)
                std::snprintf(text, sizeof(text), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
            else
                std::snprintf(text, sizeof(text), "%d:%02d", s / 60, s % 60);
            return text;
        }

        void begin()
        {
            {
                std::lock_guard<std::mutex> lock(g_fileMutex);
                g_file = g_asked;
            }
            double from = 0.0;
            for (const auto &[name, at] : g_left)
                if (name == g_file.string())
                    from = at;
            {
                std::lock_guard<std::mutex> lock(g.mutex);
                g.quit = g.ready = g.failed = g.over = false;
                g.seekAsked = g.seeking = g.playing = true;
                g.seekTo = g.at = from;
                g.pictures.clear();
                g.sound.clear();
                g.stamp = {};
                g.starved = 0;
            }
            g_shown = 0;
            g_texturePicture = false;
            g_controls = Controls{};
            g_controls.since = nowMs();
            g_device = false;
            if (!g_streamMade && IsAudioDeviceReady())
                if (const char *on = std::getenv("PS2X_AUDIO"); !(on && *on == '0'))
                {
                    g_stream = LoadAudioStream(static_cast<unsigned>(kRate), 16u, 2u);
                    SetAudioStreamCallback(g_stream, take);
                    g_streamMade = true;
                }
            soundSettings();
            ps2_audio_stream::setMuted(true); // (the menu's music)
            if (g_streamMade)
            {
                PlayAudioStream(g_stream);
                g_device = true;
            }
            g_thread = std::thread(readerLoop, g_file);
        }
    }

    bool available()
    {
        static const bool on = [] {
            const char *none = std::getenv("TF_NO_OVERLAY"), *off = std::getenv("TF_FILM_PLAYER");
            return !(none && *none == '1') && !(off && *off == '0');
        }();
        return on;
    }

    bool isOpen() { return g_open.load(std::memory_order_relaxed); }

    void open(const fs::path &file)
    {
        if (g_open.load() || file.empty())
            return;
        {
            std::lock_guard<std::mutex> lock(g_fileMutex);
            g_asked = file;
        }
        g_begin = true;
        g_open = true;
    }

    void close()
    {
        if (!g_open.load())
            return;
        if (g_begin.exchange(false)) // (not even begun)
        {
            g_open = false;
            return;
        }
        double at = 0.0, length = 0.0;
        unsigned long long starved = 0;
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            g.quit = true;
            at = g.at, length = g.length, starved = g.starved;
            g.wake.notify_all();
        }
        if (g_streamMade)
            StopAudioStream(g_stream);
        if (g_thread.joinable())
            g_thread.join();
        dumpDone();
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            g.pictures.clear();
            g.spare.clear();
            g.sound.clear();
        }
        ps2_audio_stream::setMuted(false);
        // (it goes on from here next time; from the start once it was seen, or hardly begun)
        const std::string name = g_file.string();
        g_left.erase(std::remove_if(g_left.begin(), g_left.end(), [&](const auto &l) { return l.first == name; }), g_left.end());
        if (at > 10.0 && at < length - 10.0)
            g_left.emplace_back(name, at);
        std::fprintf(stderr, "[film] closed at %.1f s: %u pictures shown, the sound short of %.0f ms\n", at, g_shown, static_cast<double>(starved) / 48.0);
        g_open = false;
    }

    void drawPicture()
    {
        if (!isOpen())
            return;
        g_drawnAt = nowMs();
        if (g_begin.exchange(false))
            begin();
        soundSettings();
        bool fresh = false;
        int width = 0, height = 0;
        Rectangle lit{};
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            const double moment = momentLocked() + g.step * 0.25;
            lit = g.lit;
            // (the last one that is due: none while it is still on its way to a place)
            while (!g.pictures.empty() && !g.seeking && g.pictures.front().time <= moment)
            {
                Picture &p = g.pictures.front();
                if (!g_pixels.empty())
                    g.spare.push_back(std::move(g_pixels));
                width = p.width, height = p.height;
                g_pixels = std::move(p.pixels);
                g.pictures.pop_front();
                fresh = true;
            }
            if (g.spare.size() > 16u)
                g.spare.resize(16u);
            if (fresh)
                g.wake.notify_one();
        }
        if (fresh)
        {
            if (g_texture.id == 0 || g_texture.width != width || g_texture.height != height)
            {
                if (g_texture.id != 0)
                    UnloadTexture(g_texture);
                Image image{g_pixels.data(), width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                g_texture = LoadTextureFromImage(image);
                SetTextureFilter(g_texture, TEXTURE_FILTER_BILINEAR);
            }
            else
                UpdateTexture(g_texture, g_pixels.data());
            g_texturePicture = true;
            ++g_shown;
        }
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), BLACK);
        if (!g_texturePicture || g_texture.id == 0)
            return;
        if (lit.width < 16.0f || lit.height < 16.0f)
            lit = Rectangle{0, 0, static_cast<float>(g_texture.width), static_cast<float>(g_texture.height)};
        const float sw = static_cast<float>(GetScreenWidth()), sh = static_cast<float>(GetScreenHeight()), shape = lit.width / lit.height;
        const float w = std::min(sw, sh * shape), h = w / shape;
        hd_movies::showPicture(g_texture, lit, Rectangle{(sw - w) * 0.5f, (sh - h) * 0.5f, w, h}, static_cast<int>(lit.height));
    }

    bool draw(const Input &in, bool takes)
    {
        if (!isOpen() || !ImGui::GetCurrentContext() || g_begin.load())
            return isOpen();
        double at = 0.0, length = 0.0;
        bool playing = false, ready = false, failed = false, ended = false;
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            at = momentLocked(), length = g.length, playing = g.playing, ready = g.ready, failed = g.failed;
            ended = g.ready && g.over && !g.seeking && g.at >= g.length - 0.01; // (its last picture may still be on show)
        }
        if (failed || ended)
        {
            if (ended)
                std::fprintf(stderr, "[film] seen to its end\n");
            close();
            return false;
        }
        const ImGuiIO &io = ImGui::GetIO();
        const float width = io.DisplaySize.x, height = io.DisplaySize.y;
        if (width < 16.0f || height < 16.0f)
            return true;
        const bool touch = menu_style::touch();
        const float line = std::max(14.0f, std::floor(height / (touch ? 26.0f : 34.0f)));
        const int64_t now = nowMs();
        Controls &c = g_controls;

        // ---- where things are ----
        const float side = line * 1.6f, barLeft = side, barRight = width - side, barY = height - line * (touch ? 3.2f : 2.7f);
        const ImVec2 middle(width * 0.5f, height * 0.5f), corner(width - line * 1.6f, line * 1.6f);
        const float disc = line * 2.1f, sideDisc = line * 1.6f, apart = std::min(width * 0.2f, line * 8.0f);
        const auto within = [](ImVec2 a, ImVec2 b, float r) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) <= r * r; };
        const auto timeAt = [&](float x) { return static_cast<double>(std::clamp((x - barLeft) / (barRight - barLeft), 0.0f, 1.0f)) * length; };

        // ---- the input ----
        const auto key = [](int k) { return mod_menu::takePictureKeyPresses(k); };
        const int steps = key(KEY_RIGHT) - key(KEY_LEFT), minutes = key(KEY_UP) - key(KEY_DOWN);
        const bool keyBack = key(KEY_ESCAPE) + key(KEY_BACKSPACE) > 0;
        const int toggles = key(KEY_ENTER) + key(KEY_SPACE);
        bool leave = false, toggle = false;
        double by = 0.0;
        const bool showing = c.dragging || !playing || now - c.since < 3000;
        if (!c.armed)
            c.armed = takes && !in.any && !io.MouseDown[0];
        else if (takes && ready)
        {
            by = 10.0 * (steps + (in.right ? 1 : 0) - (in.left ? 1 : 0)) + 60.0 * (minutes + (in.up ? 1 : 0) - (in.down ? 1 : 0));
            toggle = in.confirm != (toggles % 2 == 1);
            leave = in.back || keyBack;
            if (in.any || toggles > 0 || by != 0.0)
                c.since = now;
            const ImVec2 mouse = io.MousePos;
            if (!touch && c.mouse.x >= 0.0f && (std::fabs(mouse.x - c.mouse.x) > 2.0f || std::fabs(mouse.y - c.mouse.y) > 2.0f))
                c.since = now;
            c.mouse = mouse;
            const bool onLine = mouse.x > barLeft - line && mouse.x < barRight + line && std::fabs(mouse.y - barY) < line * (touch ? 1.6f : 1.0f);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                c.pressing = true;
                c.showing = showing;
                c.since = now;
                if (onLine && showing)
                {
                    c.dragging = true;
                    c.wasPlaying = playing;
                    c.draggedAt = 0;
                    std::lock_guard<std::mutex> lock(g.mutex);
                    g.playing = false;
                }
            }
            if (c.dragging)
            {
                // The line follows the pointer; the picture too, as fast as it is found.
                c.since = now;
                const double to = timeAt(mouse.x);
                bool busy = false;
                {
                    std::lock_guard<std::mutex> lock(g.mutex);
                    busy = g.seeking;
                }
                const bool done = !io.MouseDown[0];
                if (done || (std::fabs(to - c.dragTo) > 0.2 && !busy && now - c.draggedAt > 120))
                {
                    seek(c.dragTo = to);
                    c.draggedAt = now;
                }
                at = to;
                if (done)
                {
                    c.dragging = c.pressing = false;
                    std::lock_guard<std::mutex> lock(g.mutex);
                    playing = g.playing = c.wasPlaying;
                }
            }
            else if (c.pressing && !io.MouseDown[0])
            {
                c.pressing = false;
                const bool sided = mouse.x < width * 0.35f || mouse.x > width * 0.65f;
                if (c.showing && within(mouse, corner, line * 1.8f))
                    leave = true;
                else if (!touch)
                    toggle = !toggle;
                else if (c.showing && within(mouse, middle, disc * 1.3f))
                    toggle = true;
                else if (c.showing && within(mouse, ImVec2(middle.x - apart, middle.y), sideDisc * 1.5f))
                    by -= 10.0;
                else if (c.showing && within(mouse, ImVec2(middle.x + apart, middle.y), sideDisc * 1.5f))
                    by += 10.0;
                else if (sided && now - c.tapAt < 350 && (mouse.x < middle.x) == (c.tapX < middle.x)) // (two taps at a side)
                {
                    by += mouse.x < middle.x ? -10.0 : 10.0;
                    c.tapAt = now;
                }
                else
                {
                    if (c.showing)
                        c.since = now - 60000;
                    c.tapAt = now;
                    c.tapX = mouse.x;
                }
            }
        }
        if (leave)
        {
            close();
            return false;
        }
        if (toggle && !c.dragging)
        {
            std::lock_guard<std::mutex> lock(g.mutex);
            playing = g.playing = !g.playing;
            c.since = now;
        }
        if (by != 0.0 && !c.dragging)
        {
            {
                std::lock_guard<std::mutex> lock(g.mutex);
                at = g.at;
            }
            seek(at + by);
            at = std::clamp(at + by, 0.0, length);
            c.stepShown = (now - c.stepAt < 900 && (c.stepShown > 0) == (by > 0.0) ? c.stepShown : 0) + static_cast<int>(by);
            c.stepAt = now;
            c.since = now;
        }

        // ---- the controls ----
        ImDrawList *list = ImGui::GetBackgroundDrawList();
        ImFont *font = menu_style::fonts().text ? menu_style::fonts().text : ImGui::GetFont();
        const auto textWidth = [&](float size, const std::string &t) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, t.c_str()).x; };
        const float quiet = static_cast<float>(now - c.since);
        const float seen = !ready ? 0.0f : c.dragging || !playing ? 1.0f : std::clamp(1.0f - (quiet - 2600.0f) / 400.0f, 0.0f, 1.0f);
        const auto alpha = [](float a) { return static_cast<ImU32>(std::clamp(a, 0.0f, 1.0f) * 255.0f); };
        const auto ink = [&](int r, int gr, int b, float a) { return IM_COL32(r, gr, b, alpha(a)); };
        const auto accent = [&](float a) { return (menu_style::colour("red") & 0x00FFFFFFu) | alpha(a) << 24; };
        const auto mark = [&](ImVec2 p, float r, bool triangle, float a) // (what a press does: go on, or pause)
        {
            if (triangle)
                list->AddTriangleFilled(ImVec2(p.x - r * 0.42f, p.y - r * 0.6f), ImVec2(p.x + r * 0.66f, p.y), ImVec2(p.x - r * 0.42f, p.y + r * 0.6f), ink(240, 244, 250, a));
            else
                for (const float s : {-0.38f, 0.38f})
                    list->AddRectFilled(ImVec2(p.x + (s - 0.17f) * r, p.y - r * 0.55f), ImVec2(p.x + (s + 0.17f) * r, p.y + r * 0.55f), ink(240, 244, 250, a));
        };
        if (seen > 0.0f)
        {
            const ImU32 none = ink(0, 0, 0, 0.0f), dark = ink(4, 6, 10, 0.85f * seen);
            list->AddRectFilledMultiColor(ImVec2(0.0f, height - line * 7.0f), ImVec2(width, height), none, none, dark, dark);
            list->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(width, line * 4.0f), dark, dark, none, none);
            list->AddText(font, line, ImVec2(side, line * 1.1f), ink(230, 235, 245, seen), "MAKING OF");
            // The line: what was seen, where it is.
            const float thick = line * (c.dragging ? 0.30f : 0.20f), share = length > 0.0 ? static_cast<float>(std::clamp(at / length, 0.0, 1.0)) : 0.0f;
            const float here = barLeft + (barRight - barLeft) * share;
            list->AddRectFilled(ImVec2(barLeft, barY - thick * 0.5f), ImVec2(barRight, barY + thick * 0.5f), ink(200, 208, 222, 0.35f * seen), thick * 0.5f);
            list->AddRectFilled(ImVec2(barLeft, barY - thick * 0.5f), ImVec2(here, barY + thick * 0.5f), accent(seen), thick * 0.5f);
            list->AddCircleFilled(ImVec2(here, barY), line * (c.dragging ? 0.55f : 0.42f), accent(seen), 24);
            const bool over = !touch && takes && io.MousePos.x >= barLeft && io.MousePos.x <= barRight && std::fabs(io.MousePos.y - barY) < line;
            if (c.dragging || over)
            {
                const std::string t = timeText(c.dragging ? at : timeAt(io.MousePos.x));
                const float w = textWidth(line, t), x = std::clamp(c.dragging ? here : io.MousePos.x, barLeft + w * 0.5f, barRight - w * 0.5f);
                list->AddRectFilled(ImVec2(x - w * 0.5f - line * 0.4f, barY - line * 2.2f), ImVec2(x + w * 0.5f + line * 0.4f, barY - line * 0.85f), ink(12, 15, 22, 0.9f * seen), line * 0.2f);
                list->AddText(font, line, ImVec2(x - w * 0.5f, barY - line * 2.05f), ink(240, 244, 250, seen), t.c_str());
            }
            // Under it: the time, and the buttons.
            const float low = barY + line * 0.75f;
            mark(ImVec2(side + line * 0.4f, low + line * 0.55f), line * 0.62f, !playing, seen);
            const std::string time = timeText(at) + " / " + timeText(length);
            list->AddText(font, line, ImVec2(side + line * 1.5f, low), ink(230, 235, 245, seen), time.c_str());
            if (*in.hint)
            {
                const std::string hint = menu_text::t(in.hint);
                const float room = width - side * 2.0f - line * 3.0f - textWidth(line, time);
                const float letters = std::floor(line * std::min(1.0f, room / std::max(1.0f, textWidth(line, hint))));
                list->AddText(font, letters, ImVec2(std::floor(barRight - textWidth(letters, hint)), low + (line - letters) * 0.5f), ink(165, 175, 195, seen), hint.c_str());
            }
            // The middle: a finger's buttons (with a controller, only that it is paused), and the corner that closes it.
            if (touch || !playing)
            {
                list->AddCircleFilled(middle, disc, ink(10, 13, 20, 0.62f * seen), 48);
                mark(middle, disc * 0.62f, !playing, seen);
            }
            if (touch)
                for (const float s : {-1.0f, 1.0f})
                {
                    const ImVec2 where(middle.x + s * apart, middle.y);
                    const char *text = s < 0.0f ? "-10" : "+10";
                    list->AddCircleFilled(where, sideDisc, ink(10, 13, 20, 0.62f * seen), 40);
                    list->AddText(font, line * 1.1f, ImVec2(where.x - textWidth(line * 1.1f, text) * 0.5f, where.y - line * 0.55f), ink(240, 244, 250, seen), text);
                }
            const float r = line * 0.48f, pen = std::max(2.0f, line * 0.13f);
            list->AddCircleFilled(corner, line, ink(20, 24, 34, 0.8f * seen), 32);
            list->AddLine(ImVec2(corner.x - r, corner.y - r), ImVec2(corner.x + r, corner.y + r), ink(230, 235, 245, seen), pen);
            list->AddLine(ImVec2(corner.x - r, corner.y + r), ImVec2(corner.x + r, corner.y - r), ink(230, 235, 245, seen), pen);
        }
        // The step just taken, at the side it goes to.
        if (const int64_t age = now - c.stepAt; age < 900 && c.stepShown != 0)
        {
            const float a = std::clamp(1.0f - (static_cast<float>(age) - 600.0f) / 300.0f, 0.0f, 1.0f), size = line * 1.5f;
            const int amount = std::abs(c.stepShown);
            const std::string text = (c.stepShown > 0 ? "+" : "-") + (amount >= 60 ? timeText(amount) : std::to_string(amount) + " s");
            const float x = middle.x + (c.stepShown > 0 ? 1.0f : -1.0f) * width * 0.33f, w = textWidth(size, text);
            list->AddRectFilled(ImVec2(x - w * 0.5f - size * 0.5f, middle.y - size * 0.9f), ImVec2(x + w * 0.5f + size * 0.5f, middle.y + size * 0.8f), ink(10, 13, 20, 0.62f * a), size * 0.3f);
            list->AddText(font, size, ImVec2(x - w * 0.5f, middle.y - size * 0.55f), ink(240, 244, 250, a), text.c_str());
        }
        return true;
    }
}

#else

namespace film_player
{
    bool available() { return false; }
    void open(const std::filesystem::path &) {}
    bool isOpen() { return false; }
    void close() {}
    void drawPicture() {}
    bool draw(const Input &, bool) { return true; }
}

#endif
