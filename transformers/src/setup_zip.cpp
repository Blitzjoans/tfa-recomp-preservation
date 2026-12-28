// A .zip read by its directory: setup_zip.h has the long form.
#if !defined(__vita__)

#include "setup_zip.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <system_error>

namespace fs = std::filesystem;

namespace setup_zip
{
    namespace
    {
        constexpr const char *kDamaged = "The zip is damaged or incomplete. Download it or copy it again.";
        constexpr const char *kLocked = "That zip has a password. One without it is needed.";
        constexpr const char *kMethod = "That zip uses a compression that is not accepted. Make it as an ordinary zip.";
        constexpr const char *kNoRoom = "The game's folder cannot be written to: is there room left?";
        constexpr const char *kStopped = "Stopped.";
        constexpr size_t kBlock = 1u << 20;

        uint32_t le16(const uint8_t *p) { return static_cast<uint32_t>(p[0] | p[1] << 8); }
        uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
        uint64_t le64(const uint8_t *p) { return le32(p) | static_cast<uint64_t>(le32(p + 4)) << 32; }

        // Deflate (RFC 1951), from a source that gives bytes to one that takes them, a window at a time.
        class Inflate
        {
        public:
            using More = std::function<size_t(uint8_t *, size_t)>;
            using Out = std::function<bool(const uint8_t *, size_t)>;
            Inflate(More more, Out out) : m_more(std::move(more)), m_out(std::move(out)), m_in(new uint8_t[kIn]), m_window(new uint8_t[kWindow * 2]) {}

            bool run()
            {
                for (bool last = false; !last;)
                {
                    last = take(1) != 0u;
                    switch (take(2))
                    {
                    case 0:
                        if (!stored())
                            return false;
                        break;
                    case 1:
                        fixed();
                        if (!block())
                            return false;
                        break;
                    case 2:
                        if (!tables() || !block())
                            return false;
                        break;
                    default: return false;
                    }
                    if (m_short)
                        return false;
                }
                return flush();
            }

        private:
            static constexpr size_t kIn = 1u << 18, kWindow = 1u << 18, kBack = 1u << 15;
            static constexpr int kLongest = 15;

            // A code's symbol and length by the next 15 bits: (symbol << 4) | length, 0 where there is none.
            struct Codes
            {
                uint16_t at[1u << kLongest];
                bool make(const uint8_t *lengths, int count)
                {
                    int of[kLongest + 1] = {}, next[kLongest + 2] = {};
                    for (int i = 0; i < count; ++i)
                        ++of[lengths[i]];
                    of[0] = 0;
                    int room = 1;
                    for (int l = 1; l <= kLongest; ++l)
                    {
                        next[l + 1] = (next[l] + of[l]) << 1;
                        room = (room << 1) - of[l];
                        if (room < 0)
                            return false; // (more codes than there can be)
                    }
                    std::memset(at, 0, sizeof(at));
                    for (int i = 0; i < count; ++i)
                    {
                        const int l = lengths[i];
                        if (l == 0)
                            continue;
                        uint32_t code = static_cast<uint32_t>(next[l]++), turned = 0;
                        for (int b = 0; b < l; ++b, code >>= 1)
                            turned = turned << 1 | (code & 1u);
                        for (uint32_t k = turned; k < (1u << kLongest); k += 1u << l)
                            at[k] = static_cast<uint16_t>(i << 4 | l);
                    }
                    return true;
                }
            };

            void fill()
            {
                while (m_count <= 56)
                {
                    if (m_at == m_there)
                    {
                        m_at = 0;
                        m_there = m_ended ? 0u : m_more(m_in.get(), kIn);
                        if (m_there == 0u)
                        {
                            m_ended = true; // (nothing past its end is used, or it is short: noticed by take())
                            return;
                        }
                    }
                    m_hold |= static_cast<uint64_t>(m_in[m_at++]) << m_count;
                    m_count += 8;
                }
            }

            uint32_t take(int bits)
            {
                if (m_count < bits)
                    fill();
                if (m_count < bits)
                {
                    m_short = true;
                    m_hold = 0;
                    m_count = 0;
                    return 0u;
                }
                const uint32_t v = static_cast<uint32_t>(m_hold & ((1ull << bits) - 1u));
                m_hold >>= bits;
                m_count -= bits;
                return v;
            }

            int symbol(const Codes &codes)
            {
                if (m_count < kLongest)
                    fill();
                const uint16_t c = codes.at[m_hold & ((1u << kLongest) - 1u)];
                const int l = c & 15;
                if (l == 0 || l > m_count)
                {
                    m_short = true;
                    return -1;
                }
                m_hold >>= l;
                m_count -= l;
                return c >> 4;
            }

            bool flush()
            {
                const bool good = m_out(m_window.get() + m_given, m_end - m_given);
                m_given = m_end;
                return good;
            }

            // Room for `n` more: what was made is given away, and its last 32 KB kept for what refers to it.
            bool room(size_t n)
            {
                if (m_end + n <= kWindow * 2)
                    return true;
                if (!flush())
                    return false;
                const size_t keep = std::min(m_end, kBack);
                std::memmove(m_window.get(), m_window.get() + m_end - keep, keep);
                m_end = m_given = keep;
                return true;
            }

            bool stored()
            {
                take(m_count & 7);
                const uint32_t n = take(16), other = take(16);
                if (m_short || (n ^ other) != 0xFFFFu || !room(n))
                    return false;
                for (uint32_t i = 0; i < n; ++i)
                    m_window[m_end++] = static_cast<uint8_t>(take(8));
                return !m_short;
            }

            void fixed()
            {
                uint8_t l[288];
                for (int i = 0; i < 288; ++i)
                    l[i] = static_cast<uint8_t>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
                m_letters->make(l, 288);
                std::memset(l, 5, 30);
                m_distances->make(l, 30);
            }

            bool tables()
            {
                static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                const int letters = static_cast<int>(take(5)) + 257, distances = static_cast<int>(take(5)) + 1, lengths = static_cast<int>(take(4)) + 4;
                uint8_t l[320] = {};
                for (int i = 0; i < lengths; ++i)
                    l[kOrder[i]] = static_cast<uint8_t>(take(3));
                if (m_short || letters > 286 || distances > 30 || !m_letters->make(l, 19))
                    return false;
                std::memset(l, 0, sizeof(l));
                for (int i = 0; i < letters + distances;)
                {
                    const int s = symbol(*m_letters);
                    if (s < 0)
                        return false;
                    if (s < 16)
                    {
                        l[i++] = static_cast<uint8_t>(s);
                        continue;
                    }
                    if (s == 16 && i == 0)
                        return false;
                    const uint8_t what = s == 16 ? l[i - 1] : 0u;
                    int times = s == 16 ? 3 + static_cast<int>(take(2)) : s == 17 ? 3 + static_cast<int>(take(3)) : 11 + static_cast<int>(take(7));
                    if (m_short || i + times > letters + distances)
                        return false;
                    while (times-- > 0)
                        l[i++] = what;
                }
                uint8_t d[30] = {};
                std::memcpy(d, l + letters, static_cast<size_t>(distances));
                return l[256] != 0 && m_letters->make(l, letters) && m_distances->make(d, distances);
            }

            bool block()
            {
                static constexpr uint16_t kLength[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
                static constexpr uint8_t kLengthMore[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
                static constexpr uint16_t kBackBy[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
                static constexpr uint8_t kBackMore[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
                while (true)
                {
                    const int s = symbol(*m_letters);
                    if (s < 0 || !room(258))
                        return false;
                    if (s < 256)
                    {
                        m_window[m_end++] = static_cast<uint8_t>(s);
                        continue;
                    }
                    if (s == 256)
                        return true;
                    if (s > 285)
                        return false;
                    const size_t n = kLength[s - 257] + take(kLengthMore[s - 257]);
                    const int d = symbol(*m_distances);
                    if (d < 0 || d > 29)
                        return false;
                    const size_t back = kBackBy[d] + take(kBackMore[d]);
                    if (m_short || back > m_end)
                        return false;
                    for (size_t i = 0; i < n; ++i, ++m_end)
                        m_window[m_end] = m_window[m_end - back];
                }
            }

            More m_more;
            Out m_out;
            std::unique_ptr<uint8_t[]> m_in, m_window;
            std::unique_ptr<Codes> m_letters{new Codes}, m_distances{new Codes};
            size_t m_at = 0, m_there = 0, m_end = 0, m_given = 0;
            uint64_t m_hold = 0;
            int m_count = 0;
            bool m_short = false, m_ended = false;
        };
    }

    Zip::~Zip()
    {
        if (m_file)
            std::fclose(m_file);
    }

    bool Zip::readAt(uint64_t at, void *into, size_t bytes)
    {
        return m_file && at <= m_size && bytes <= m_size - at && setup_disc::seekTo(m_file, at) && std::fread(into, 1, bytes, m_file) == bytes;
    }

    const Item *Zip::find(const std::string &name) const
    {
        const auto i = std::find_if(m_items.begin(), m_items.end(), [&](const Item &x) { return x.name == name; });
        return i == m_items.end() ? nullptr : &*i;
    }

    bool Zip::open(FILE *file, std::string &problem)
    {
        m_file = file;
        if (!file)
        {
            problem = "The file cannot be read.";
            return false;
        }
        problem = kDamaged;
        std::setvbuf(file, nullptr, _IONBF, 0);
        m_size = setup_disc::sizeOf(file);
        // The directory's own end, at the file's (a comment may follow it).
        const size_t tail = static_cast<size_t>(std::min<uint64_t>(m_size, 22u + 65535u));
        std::vector<uint8_t> b(tail);
        if (tail < 22u || !readAt(m_size - tail, b.data(), tail))
            return false;
        size_t end = tail - 22u;
        while (!(le32(&b[end]) == 0x06054B50u && end + 22u + le16(&b[end + 20u]) <= tail))
            if (end-- == 0u)
                return false;
        uint64_t count = le16(&b[end + 10]), bytes = le32(&b[end + 12]), at = le32(&b[end + 16]);
        if ((count == 0xFFFFu || bytes == 0xFFFFFFFFu || at == 0xFFFFFFFFu) && m_size - tail + end >= 20u)
        {
            uint8_t locator[20], z[56];
            if (readAt(m_size - tail + end - 20u, locator, 20) && le32(locator) == 0x07064B50u)
            {
                if (!readAt(le64(locator + 8), z, 56) || le32(z) != 0x06064B50u)
                    return false;
                count = le64(z + 32);
                bytes = le64(z + 40);
                at = le64(z + 48);
            }
        }
        if (bytes > (256u << 20) || at > m_size || bytes > m_size - at)
            return false;
        std::vector<uint8_t> d(static_cast<size_t>(bytes));
        if (!readAt(at, d.data(), d.size()))
            return false;
        for (size_t p = 0; count > 0; --count)
        {
            if (p + 46u > d.size() || le32(&d[p]) != 0x02014B50u)
                return false;
            const size_t name = le16(&d[p + 28]), extra = le16(&d[p + 30]), next = p + 46u + name + extra + le16(&d[p + 32]);
            if (next > d.size())
                return false;
            Item i;
            i.locked = (d[p + 8] & 1u) != 0u;
            i.method = static_cast<int>(le16(&d[p + 10]));
            i.crc = le32(&d[p + 16]);
            i.packed = le32(&d[p + 20]);
            i.size = le32(&d[p + 24]);
            i.header = le32(&d[p + 42]);
            i.name.assign(reinterpret_cast<const char *>(d.data()) + p + 46u, name);
            std::replace(i.name.begin(), i.name.end(), '\\', '/');
            for (size_t x = p + 46u + name, stop = x + extra; x + 4u <= stop;)
            {
                const uint32_t id = le16(&d[x]);
                size_t q = x + 4u;
                x = q + le16(&d[x + 2u]);
                if (id != 1u || x > stop)
                    continue;
                for (uint64_t *v : {&i.size, &i.packed, &i.header}) // (those that did not fit in 32 bits, in this order)
                    if (*v == 0xFFFFFFFFu && q + 8u <= x)
                    {
                        *v = le64(&d[q]);
                        q += 8u;
                    }
            }
            m_items.push_back(std::move(i));
            p = next;
        }
        problem.clear();
        return true;
    }

    uint64_t Zip::dataAt(const Item &item)
    {
        uint8_t h[30];
        if (!readAt(item.header, h, 30) || le32(h) != 0x04034B50u)
            return 0u;
        const uint64_t at = item.header + 30u + le16(h + 26) + le16(h + 28);
        return at <= m_size && item.packed <= m_size - at ? at : 0u;
    }

    bool Zip::extract(const Item &item, const fs::path &to, setup_disc::Progress &progress, std::string &problem)
    {
        problem = item.locked ? kLocked : item.method != 0 && item.method != 8 ? kMethod : "";
        const uint64_t at = problem.empty() ? dataAt(item) : 0u;
        if (problem.empty() && (at == 0u || !setup_disc::seekTo(m_file, at)))
            problem = kDamaged;
        if (!problem.empty())
            return false;
        std::error_code e;
        fs::create_directories(to.parent_path(), e);
        fs::path part = to;
        part += ".part";
        FILE *out = setup_disc::openFile(part, "wb");
        if (!out)
        {
            problem = "The game's folder cannot be written to.";
            return false;
        }
        std::setvbuf(out, nullptr, _IONBF, 0);
        uint64_t left = item.packed, written = 0;
        uint32_t crc = 0;
        const auto more = [&](uint8_t *into, size_t most) -> size_t
        {
            const size_t n = std::fread(into, 1, static_cast<size_t>(std::min<uint64_t>(most, left)), m_file);
            left -= n;
            return n;
        };
        const auto give = [&](const uint8_t *data, size_t n)
        {
            if (progress.stop)
                problem = kStopped;
            else if (written + n > item.size)
                problem = kDamaged;
            else if (n > 0 && std::fwrite(data, 1, n, out) != n)
                problem = kNoRoom;
            if (!problem.empty())
                return false;
            crc = setup_disc::crc32(crc, data, n);
            written += n;
            progress.done += n;
            return true;
        };
        bool whole = true;
        if (item.method == 8)
            whole = Inflate(more, give).run();
        else
        {
            std::vector<uint8_t> block(kBlock);
            for (size_t n; whole && (n = more(block.data(), block.size())) > 0;)
                whole = give(block.data(), n);
        }
        if (problem.empty() && (!whole || written != item.size || crc != item.crc))
            problem = kDamaged;
        if (std::fclose(out) != 0 && problem.empty())
            problem = kNoRoom;
        if (problem.empty())
        {
            fs::rename(part, to, e);
            if (e)
                problem = "The game's folder cannot be written to.";
        }
        if (!problem.empty())
            fs::remove(part, e);
        return problem.empty();
    }
}

#endif
