// An MP4 (or anything Windows' own Media Foundation reads) made into one of the game's films (film_encoder.h). The making-of
// film of the main menu (transformers/src/making_of.h) is such a file: FMV/MAKINGOF.PSS plays in every build with the game's
// own player, no FFmpeg and no other program. The game's setup screen (transformers/src/setup_screen.h) runs this program for
// an MP4 the player gives it.
//
//   film_to_pss <in.mp4> <out.PSS> [--fps 30|25] [--mbps 6] [--seconds n] [--from s] [--check] [--progress]
//   film_to_pss --black <seconds> <out.PSS> [...]     a black, silent film
//   film_to_pss --loop <out.m2v> <in.m2v>...          the setup screen's background: a few seconds of each of the disc's
//                                                     level films, small and blurred, one fading into the next
//
// --check: the video read back with the port's own decoder and compared with the encoder's pictures, to the last bit.
// --progress: "@ <seconds made> <seconds in all>" lines on the standard output.
// Built by build.ps1 beside it (the Visual Studio command line; nothing is downloaded).

#include "film_encoder.h" // (before windows.h, whose near and far it names)

#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <future>

using namespace film;

namespace
{
    struct Failure : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    [[noreturn]] void stop(const char *what, HRESULT h = 0)
    {
        char text[400];
        if (h)
            std::snprintf(text, sizeof(text), "%s (%08lx)", what, static_cast<unsigned long>(h));
        else
            std::snprintf(text, sizeof(text), "%s", what);
        throw Failure(text);
    }

    template <typename T>
    struct Com
    {
        T *p = nullptr;
        ~Com()
        {
            if (p)
                p->Release();
        }
        T *operator->() const { return p; }
        T **put()
        {
            if (p)
                p->Release();
            p = nullptr;
            return &p;
        }
    };

    struct Source
    {
        Com<IMFSourceReader> reader;
        int width = 0, height = 0, shownWidth = 0, shownHeight = 0, stride = 0;
        double shape = 0.0; // (as shown: width over height)
        bool matrix709 = false;
        double fps = 0.0, length = 0.0;

        void format()
        {
            Com<IMFMediaType> t;
            HRESULT h = reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), t.put());
            if (FAILED(h))
                stop("the video's format", h);
            UINT32 w = 0, hh = 0, n = 1, d = 1, m = 0, s = 0;
            MFGetAttributeSize(t.p, MF_MT_FRAME_SIZE, &w, &hh);
            width = static_cast<int>(w), height = static_cast<int>(hh), shownWidth = width, shownHeight = height;
            MFVideoArea area{};
            if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)) && area.Area.cx > 0)
                shownWidth = area.Area.cx, shownHeight = area.Area.cy;
            MFGetAttributeRatio(t.p, MF_MT_PIXEL_ASPECT_RATIO, &n, &d);
            shape = static_cast<double>(shownWidth) * n / (static_cast<double>(shownHeight) * std::max(d, 1u));
            matrix709 = SUCCEEDED(t->GetUINT32(MF_MT_YUV_MATRIX, &m)) ? m == MFVideoTransferMatrix_BT709 : shownHeight >= 720;
            stride = SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)) ? static_cast<int>(s) : width;
            UINT32 fn = 0, fd = 0;
            MFGetAttributeRatio(t.p, MF_MT_FRAME_RATE, &fn, &fd);
            fps = fd ? static_cast<double>(fn) / fd : 0.0;
        }
    };

    struct Marks // (a sum of the encoder's pictures, for the check)
    {
        uint64_t h = 1469598103934665603ull;
        void add(const uint8_t *p, size_t n)
        {
            for (size_t i = 0; i < n; ++i)
                h = (h ^ p[i]) * 1099511628211ull;
        }
    };

    struct Watch
    {
        bool check = false, progress = false;
        double all = 0.0;
        int told = -1;
        Marks made;
        int marked = 0;
        static void seen(void *self, const Encoder &e)
        {
            auto &w = *static_cast<Watch *>(self);
            if (w.check && e.count > w.marked)
                w.made.add(e.rec.data(), e.rec.size()), w.marked = e.count;
            const int s = e.count / e.fps;
            if (s == w.told)
                return;
            w.told = s;
            if (w.progress)
                std::printf("@ %d %.0f\n", s, w.all), std::fflush(stdout);
            else if (s % 20 == 0 && s)
                std::fprintf(stderr, "\r%d s of film", s);
        }
    };

    // The film's video read back out of its packs.
    bool readBack(const std::wstring &name, const Watch &w)
    {
        std::FILE *f = _wfopen(name.c_str(), L"rb");
        if (!f)
            return false;
        Marks read;
        int n = 0;
        Decoder decoder;
        const Sink sink = [&](const Picture &p) {
            ++n;
            for (int k = 0; k < 3; ++k)
                for (int y = 0; y < (k ? kHeight / 2 : kHeight); ++y)
                    read.add(p.plane[k] + y * p.stride[k], k ? kWidth / 2 : kWidth);
        };
        std::vector<uint8_t> b(16384);
        while (std::fread(b.data(), 1, b.size(), f) == b.size())
            for (size_t at = 14; at + 9 < b.size();)
            {
                const size_t size = 6 + (b[at + 4] << 8 | b[at + 5]);
                if (b[at + 3] == 0xE0)
                    decoder.feed(b.data() + at + 9 + b[at + 8], size - 9 - b[at + 8], -1, sink);
                at += size;
            }
        decoder.flush(sink);
        std::fclose(f);
        std::fprintf(stderr, "check: %d of %d pictures read back, %s\n", n, w.marked, read.h == w.made.h ? "the same to the last bit" : "DIFFERENT");
        return read.h == w.made.h && n == w.marked;
    }

    void convert(const std::wstring &in, Maker &maker, Watch &watch, double from, double seconds)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION);
        Source src;
        Com<IMFAttributes> how;
        MFCreateAttributes(how.put(), 1);
        HRESULT h = MFCreateSourceReaderFromURL(in.c_str(), how.p, src.reader.put());
        if (FAILED(h))
            stop("Windows cannot open the film", h);
        const DWORD video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), audio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        Com<IMFMediaType> t;
        MFCreateMediaType(t.put());
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        if (FAILED(h = src.reader->SetCurrentMediaType(video, nullptr, t.p)))
            stop("Windows has no decoder for the film's video (H.264 is the one every Windows has)", h);
        src.format();
        PROPVARIANT length;
        PropVariantInit(&length);
        if (SUCCEEDED(src.reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &length)))
            src.length = static_cast<double>(length.uhVal.QuadPart) * 1e-7;
        watch.all = std::max(0.0, src.length - from);
        if (seconds > 0.0)
            watch.all = std::min(watch.all, seconds);
        std::fprintf(stderr, "video %dx%d (shown %.3f:1) %.3f a second, %.1f s, matrix BT.%s; the film: %dx%d, %d a second\n", src.shownWidth, src.shownHeight, src.shape,
                     src.fps, src.length, src.matrix709 ? "709" : "601", kWidth, kHeight, maker.encoder.fps);

        // The sound first, whole.
        MFCreateMediaType(t.put());
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        if (SUCCEEDED(src.reader->SetCurrentMediaType(audio, nullptr, t.p)))
        {
            Com<IMFMediaType> now;
            src.reader->GetCurrentMediaType(audio, now.put());
            UINT32 r = 0, c = 0;
            now->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &r), now->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &c);
            if (!r || !c)
                stop("the sound's format");
            src.reader->SetStreamSelection(video, FALSE);
            maker.sound.begin(static_cast<int>(r));
            size_t skip = static_cast<size_t>(from * r), left = seconds > 0.0 ? static_cast<size_t>(seconds * r) : ~size_t(0);
            const auto give = [&](const float *p, size_t n) {
                const size_t s = std::min(skip, n);
                skip -= s, p += s * 2, n = std::min(n - s, left);
                left -= n;
                if (n)
                    maker.sound.add(p, n);
            };
            std::vector<float> pairs;
            bool started = false;
            while (left)
            {
                DWORD flags = 0;
                LONGLONG when = 0;
                Com<IMFSample> sample;
                if (FAILED(h = src.reader->ReadSample(audio, 0, nullptr, &flags, &when, sample.put())))
                    stop("reading the sound", h);
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                    break;
                if (!sample.p)
                    continue;
                if (!started && when > 0) // (a sound that begins later than the picture)
                {
                    pairs.assign(static_cast<size_t>(when * 1e-7 * r) * 2, 0.0f);
                    give(pairs.data(), pairs.size() / 2);
                }
                started = true;
                Com<IMFMediaBuffer> buffer;
                sample->ConvertToContiguousBuffer(buffer.put());
                BYTE *p = nullptr;
                DWORD n = 0;
                buffer->Lock(&p, nullptr, &n);
                const float *f = reinterpret_cast<const float *>(p);
                pairs.clear();
                for (size_t i = 0; i < n / 4 / c; ++i, f += c)
                {
                    float l = f[0], rr = c > 1 ? f[1] : f[0];
                    if (c >= 6)
                        l = 0.5f * (l + 0.7071f * f[2] + 0.7071f * f[4]), rr = 0.5f * (rr + 0.7071f * f[2] + 0.7071f * f[5]);
                    pairs.push_back(l), pairs.push_back(rr);
                }
                buffer->Unlock();
                give(pairs.data(), pairs.size() / 2);
            }
            maker.sound.end();
            src.reader->SetStreamSelection(video, TRUE), src.reader->SetStreamSelection(audio, FALSE);
            PROPVARIANT zero;
            PropVariantInit(&zero);
            zero.vt = VT_I8;
            zero.hVal.QuadPart = 0;
            src.reader->SetCurrentPosition(GUID_NULL, zero);
            std::fprintf(stderr, "sound %u Hz, %u channel(s), %.2f s\n", r, c, maker.sound.seconds());
        }
        else
            std::fprintf(stderr, "no sound in the film (or none Windows reads)\n");

        // The pictures.
        double at = 0.0;
        for (;;)
        {
            DWORD flags = 0;
            LONGLONG when = 0;
            Com<IMFSample> sample;
            if (FAILED(h = src.reader->ReadSample(video, 0, nullptr, &flags, &when, sample.put())))
                stop("reading the video", h);
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                src.format();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                break;
            if (!sample.p)
                continue;
            at = when * 1e-7 - from;
            if (at < -2.0 / std::max(src.fps, 1.0))
                continue;
            if (seconds > 0.0 && at > seconds)
                break;
            Com<IMFMediaBuffer> buffer;
            sample->ConvertToContiguousBuffer(buffer.put());
            BYTE *p = nullptr;
            DWORD n = 0;
            buffer->Lock(&p, nullptr, &n);
            Shot shot;
            shot.yStride = n == static_cast<DWORD>(src.width) * src.height * 3 / 2 ? src.width : src.stride; // (a contiguous copy has no margin)
            const size_t luma = static_cast<size_t>(shot.yStride) * src.height;
            if (n < luma * 3 / 2)
                stop("a picture is shorter than its format says");
            shot.y = p, shot.u = p + luma, shot.v = p + luma + 1, shot.uvStride = shot.yStride, shot.uvStep = 2;
            shot.width = src.shownWidth, shot.height = src.shownHeight, shot.shape = src.shape, shot.matrix709 = src.matrix709;
            maker.picture(shot, at);
            buffer->Unlock();
        }
        maker.finish(seconds > 0.0 ? std::max(0.0, seconds - maker.lastAt) : 1.0 / std::max(src.fps, 1.0));
    }

    // ---- the setup screen's background ----
    constexpr int kLoopW = 480, kLoopH = 288, kLoopFps = 15, kEach = 5 * kLoopFps, kFade = 14; // (a film's pictures, those shared with the next)

    void blur(std::vector<float> &p, int w, int h, float sigma)
    {
        const int r = static_cast<int>(std::ceil(sigma * 2.6f));
        std::vector<float> k(r + 1), t(p.size());
        float sum = 0.0f;
        for (int i = 0; i <= r; ++i)
            k[i] = std::exp(-0.5f * i * i / (sigma * sigma)), sum += i ? 2.0f * k[i] : k[i];
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float s = 0.0f;
                for (int i = -r; i <= r; ++i)
                    s += k[std::abs(i)] * p[y * w + std::clamp(x + i, 0, w - 1)];
                t[y * w + x] = s / sum;
            }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float s = 0.0f;
                for (int i = -r; i <= r; ++i)
                    s += k[std::abs(i)] * t[std::clamp(y + i, 0, h - 1) * w + x];
                p[y * w + x] = s / sum;
            }
    }

    // kEach pictures of a film, the brightest stretch of it, each 4:2:0 planes of floats; a dark film is lit up to the others.
    std::vector<std::vector<float>> pieceOf(const std::wstring &name)
    {
        std::FILE *f = _wfopen(name.c_str(), L"rb");
        if (!f)
            stop("a level film cannot be opened");
        std::fseek(f, 0, SEEK_END);
        std::vector<uint8_t> file(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        std::fread(file.data(), 1, file.size(), f);
        std::fclose(f);
        const auto each = [&file](const Sink &sink, const bool &enough) {
            Decoder decoder;
            for (size_t at = 0; at < file.size() && !enough; at += 65536)
                decoder.feed(file.data() + at, std::min<size_t>(65536, file.size() - at), -1, sink);
            decoder.flush(sink);
        };
        std::vector<double> sum{0.0}; // (the pictures' light added up, every other one: 30 a second there, 15 here)
        int n = 0;
        bool enough = false;
        each([&](const Picture &p) {
            if (n++ % 2)
                return;
            uint64_t light = 0;
            for (int y = 0; y < p.height; y += 4)
                for (int x = 0; x < p.width; x += 4)
                    light += p.plane[0][y * p.stride[0] + x];
            sum.push_back(sum.back() + static_cast<double>(light) / (((p.height + 3) / 4) * ((p.width + 3) / 4)) - 16.0);
        }, enough);
        const int all = static_cast<int>(sum.size()) - 1;
        if (all < kEach)
            stop("a level film is too short");
        int first = 0;
        for (int i = 0; i + kEach <= all; ++i)
            if (sum[i + kEach] - sum[i] > sum[first + kEach] - sum[first])
                first = i;
        const double light = std::max(4.0, (sum[first + kEach] - sum[first]) / kEach);
        const float gain = static_cast<float>(std::clamp(66.0 / light, 0.7, 2.2)), colour = std::min(gain, 1.7f);

        std::vector<std::vector<float>> out;
        n = 0;
        each([&](const Picture &p) {
            const int at = n++;
            if (at % 2 || at / 2 < first || enough)
                return;
            std::vector<float> made;
            for (int k = 0; k < 3; ++k)
            {
                const int w = k ? kLoopW / 2 : kLoopW, h = k ? kLoopH / 2 : kLoopH;
                std::vector<float> plane(static_cast<size_t>(w) * h);
                scalePlane(k ? 1 : 0, p.plane[k], p.stride[k], 1, k ? p.width / 2 : p.width, k ? p.height / 2 : p.height, plane.data(), w, h);
                for (float &v : plane) // (lit; what would be over white bends towards it)
                    if (k)
                        v = 128.0f + (v - 128.0f) * colour;
                    else if (v = (v - 16.0f) * gain; v > 150.0f)
                        v = 16.0f + 150.0f + 69.0f * (1.0f - std::exp((150.0f - v) / 69.0f));
                    else
                        v += 16.0f;
                blur(plane, w, h, k ? 1.6f : 2.6f);
                made.insert(made.end(), plane.begin(), plane.end());
            }
            out.push_back(std::move(made));
            enough = out.size() >= static_cast<size_t>(kEach);
        }, enough);
        std::fprintf(stderr, "%ls: from %.1f s of %.1f, light %.0f, x%.2f\n", std::filesystem::path(name).filename().c_str(), static_cast<double>(first) / kLoopFps,
                     static_cast<double>(all) / kLoopFps, light, gain);
        return out;
    }

    void loop(const std::vector<std::wstring> &names)
    {
        Encoder encoder(kLoopW, kLoopH, 30, 0.55); // (30: its pace is only for the bits; the screen shows 15 a second)
        std::vector<std::future<std::vector<std::vector<float>>>> made;
        for (size_t i = 1; i < names.size(); ++i)
            made.push_back(std::async(std::launch::async, pieceOf, names[i]));
        std::vector<std::vector<std::vector<float>>> piece;
        for (auto &m : made)
            piece.push_back(m.get());
        const size_t size = static_cast<size_t>(kLoopW) * kLoopH * 3 / 2;
        std::vector<uint8_t> frame(size);
        for (size_t i = 0; i < piece.size(); ++i)
            for (int k = kFade; k < kEach; ++k) // (its first ones are the end of the film before; the last fades into the first)
            {
                const int left = kEach - 1 - k;
                const float mix = left < kFade ? 1.0f - (left + 0.5f) / kFade : 0.0f;
                const std::vector<float> &a = piece[i][k], &b = piece[(i + 1) % piece.size()][std::max(0, kFade - 1 - left)];
                for (size_t j = 0; j < size; ++j)
                    frame[j] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(a[j] + (b[j] - a[j]) * mix)), 1, 254));
                encoder.encode(frame);
            }
        encoder.out.start(0xB7u);
        encoder.out.align();
        std::FILE *f = _wfopen(names[0].c_str(), L"wb");
        if (!f || std::fwrite(encoder.out.bytes.data(), 1, encoder.out.bytes.size(), f) != encoder.out.bytes.size() || std::fclose(f) != 0)
            stop("the loop cannot be written");
        std::fprintf(stderr, "%d pictures, %.1f s, %.0f KB\n", encoder.count, static_cast<double>(encoder.count) / kLoopFps, encoder.out.bytes.size() / 1024.0);
    }

    int run(int argc, wchar_t **argv)
    {
        std::vector<std::wstring> names;
        int fps = 30;
        double mbps = 6.0, seconds = 0.0, from = 0.0, black = 0.0;
        bool looped = false;
        Watch watch;
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            const auto number = [&] { return i + 1 < argc ? _wtof(argv[++i]) : 0.0; };
            if (a == L"--fps") fps = static_cast<int>(number());
            else if (a == L"--mbps") mbps = number();
            else if (a == L"--seconds") seconds = number();
            else if (a == L"--from") from = number();
            else if (a == L"--black") black = number();
            else if (a == L"--check") watch.check = true;
            else if (a == L"--progress") watch.progress = true;
            else if (a == L"--loop") looped = true;
            else names.push_back(a);
        }
        if (looped && names.size() > 1)
        {
            loop(names);
            return 0;
        }
        if (names.size() != (black > 0.0 ? 1u : 2u) || (fps != 25 && fps != 30) || mbps <= 0.0)
            stop("film_to_pss <in.mp4> <out.PSS> [--fps 30|25] [--mbps 6] [--seconds n] [--from s] [--check] [--progress] | --black <s> <out.PSS> | "
                 "--loop <out.m2v> <in.m2v>...");
        const auto began = std::chrono::steady_clock::now();
        // (written beside its place, and given its name when it is whole)
        const std::wstring part = names.back() + L".part";
        std::FILE *f = _wfopen(part.c_str(), L"wb");
        if (!f)
            stop("the film cannot be written there");
        double length = 0.0, scale = 0.0;
        try
        {
            Maker maker(f, fps, mbps);
            maker.seen = Watch::seen, maker.seenBy = &watch;
            if (black > 0.0)
            {
                maker.frame.assign(static_cast<size_t>(kWidth) * kHeight * 3 / 2, 128u);
                std::fill_n(maker.frame.begin(), static_cast<size_t>(kWidth) * kHeight, static_cast<uint8_t>(16u));
                for (int i = 0; i < std::max(2, static_cast<int>(black * fps)); ++i)
                    maker.add();
                maker.finish(0.0);
            }
            else
                convert(names[0], maker, watch, from, seconds);
            length = static_cast<double>(maker.encoder.count) / fps, scale = maker.encoder.scaleUsed / maker.encoder.count;
            if (std::fclose(f) != 0)
                f = nullptr, stop("the film cannot be written");
            f = nullptr;
            std::error_code ec;
            std::filesystem::rename(part, names.back(), ec);
            if (ec)
                stop("the film cannot take its name");
        }
        catch (...)
        {
            if (f)
                std::fclose(f);
            _wremove(part.c_str());
            throw;
        }
        std::error_code ec;
        std::fprintf(stderr, "\r%.1f s of film, %.1f MB (scale %.1f on average), made in %.1f s\n", length,
                     static_cast<double>(std::filesystem::file_size(names.back(), ec)) / 1048576.0, scale,
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        return !watch.check || readBack(names.back(), watch) ? 0 : 2;
    }
}

int wmain(int argc, wchar_t **argv)
{
    try
    {
        return run(argc, argv);
    }
    catch (const std::exception &e)
    {
        std::fprintf(stderr, "film_to_pss: %s\n", e.what());
        return 1;
    }
}
