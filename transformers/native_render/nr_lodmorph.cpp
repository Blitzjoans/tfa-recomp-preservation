// A piece of the level changing between two detail models by sliding each onto the other's surface: nr_lodmorph.h.
#include "nr_lodmorph.h"
#include "nr_lodshare.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace nr::lodmorph
{
    namespace
    {
        using Matrix = std::array<double, 16>; // (row vectors: p' = p M, as the game's)
        using Point = std::array<float, 3>;

        Matrix identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }
        bool isIdentity(const Matrix &m) { return m == identity(); }
        Matrix of(const float *m)
        {
            Matrix r;
            std::copy(m, m + 16, r.begin());
            return r;
        }
        Matrix times(const Matrix &a, const Matrix &b)
        {
            Matrix r{};
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    for (int k = 0; k < 4; ++k)
                        r[4 * i + j] += a[4 * i + k] * b[4 * k + j];
            return r;
        }
        bool inverse(const Matrix &m, Matrix &out)
        {
            double a[4][8];
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    a[i][j] = m[4 * i + j], a[i][4 + j] = i == j ? 1.0 : 0.0;
            for (int c = 0; c < 4; ++c)
            {
                int best = c;
                for (int r = c + 1; r < 4; ++r)
                    if (std::fabs(a[r][c]) > std::fabs(a[best][c]))
                        best = r;
                if (!(std::fabs(a[best][c]) > 1e-12))
                    return false;
                for (int j = 0; j < 8; ++j)
                    std::swap(a[c][j], a[best][j]);
                const double d = a[c][c];
                for (int j = 0; j < 8; ++j)
                    a[c][j] /= d;
                for (int r = 0; r < 4; ++r)
                    if (r != c)
                        if (const double f = a[r][c]; f != 0.0)
                            for (int j = 0; j < 8; ++j)
                                a[r][j] -= f * a[c][j];
            }
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    out[4 * i + j] = a[i][4 + j];
            return true;
        }
        Point through(const Matrix &m, float x, float y, float z)
        {
            return {static_cast<float>(x * m[0] + y * m[4] + z * m[8] + m[12]), static_cast<float>(x * m[1] + y * m[5] + z * m[9] + m[13]),
                    static_cast<float>(x * m[2] + y * m[6] + z * m[10] + m[14])};
        }

        // ---- The nearest point of a set of triangles (a tree of boxes) ----
        struct Triangle
        {
            Point a, b, c;
        };
        Point less(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
        float dot(const Point &a, const Point &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        Point along(const Point &a, const Point &d, float t) { return {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t}; }
        // (the triangle's own regions, by the signs of the point's barycentric parts)
        Point nearestOn(const Triangle &t, const Point &p)
        {
            const Point ab = less(t.b, t.a), ac = less(t.c, t.a), ap = less(p, t.a);
            const float d1 = dot(ab, ap), d2 = dot(ac, ap);
            if (d1 <= 0.0f && d2 <= 0.0f)
                return t.a;
            const Point bp = less(p, t.b);
            const float d3 = dot(ab, bp), d4 = dot(ac, bp);
            if (d3 >= 0.0f && d4 <= d3)
                return t.b;
            const float vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
                return along(t.a, ab, d1 - d3 > 0.0f ? d1 / (d1 - d3) : 0.0f);
            const Point cp = less(p, t.c);
            const float d5 = dot(ab, cp), d6 = dot(ac, cp);
            if (d6 >= 0.0f && d5 <= d6)
                return t.c;
            const float vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
                return along(t.a, ac, d2 - d6 > 0.0f ? d2 / (d2 - d6) : 0.0f);
            const float va = d3 * d6 - d5 * d4;
            if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
                return along(t.b, less(t.c, t.b), (d4 - d3) + (d5 - d6) > 0.0f ? (d4 - d3) / ((d4 - d3) + (d5 - d6)) : 0.0f);
            const float sum = va + vb + vc;
            if (!(sum > 0.0f))
                return t.a;
            const Point q = along(t.a, ab, vb / sum);
            return along(q, ac, vc / sum);
        }
        class Surface
        {
        public:
            void add(const Triangle &t) { m_triangles.push_back(t); }
            size_t size() const { return m_triangles.size(); }
            void build()
            {
                m_nodes.clear();
                if (!m_triangles.empty())
                    split(0u, static_cast<uint32_t>(m_triangles.size()));
            }
            bool nearest(const Point &p, Point &out) const
            {
                if (m_nodes.empty())
                    return false;
                float best = 1e30f;
                uint32_t waiting[64], n = 0u;
                waiting[n++] = 0u;
                while (n)
                {
                    const Node &node = m_nodes[waiting[--n]];
                    if (far(node, p) >= best)
                        continue;
                    if (node.count)
                    {
                        for (uint32_t i = node.first; i < node.first + node.count; ++i)
                        {
                            const Point q = nearestOn(m_triangles[i], p), d = less(q, p);
                            if (const float l = dot(d, d); l < best)
                                best = l, out = q;
                        }
                        continue;
                    }
                    const uint32_t left = static_cast<uint32_t>(&node - m_nodes.data()) + 1u, right = node.first;
                    const bool leftNearer = far(m_nodes[left], p) < far(m_nodes[right], p);
                    waiting[n++] = leftNearer ? right : left; // (the nearer one looked at first)
                    waiting[n++] = leftNearer ? left : right;
                }
                return best < 1e30f;
            }

        private:
            struct Node
            {
                Point low, high;
                uint32_t first = 0u, count = 0u; // (count 0: `first` is the right half's node, the left one comes next)
            };
            static float far(const Node &n, const Point &p)
            {
                float d = 0.0f;
                for (int k = 0; k < 3; ++k)
                    if (const float o = std::max({n.low[k] - p[k], p[k] - n.high[k], 0.0f}); o > 0.0f)
                        d += o * o;
                return d;
            }
            uint32_t split(uint32_t from, uint32_t to)
            {
                const uint32_t at = static_cast<uint32_t>(m_nodes.size());
                m_nodes.emplace_back();
                Point low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
                for (uint32_t i = from; i < to; ++i)
                    for (const Point *p : {&m_triangles[i].a, &m_triangles[i].b, &m_triangles[i].c})
                        for (int k = 0; k < 3; ++k)
                            low[k] = std::min(low[k], (*p)[k]), high[k] = std::max(high[k], (*p)[k]);
                m_nodes[at].low = low, m_nodes[at].high = high;
                if (to - from <= 4u)
                {
                    m_nodes[at].first = from, m_nodes[at].count = to - from;
                    return at;
                }
                int axis = 0;
                for (int k = 1; k < 3; ++k)
                    if (high[k] - low[k] > high[axis] - low[axis])
                        axis = k;
                const uint32_t middle = (from + to) / 2u;
                std::nth_element(m_triangles.begin() + from, m_triangles.begin() + middle, m_triangles.begin() + to, [axis](const Triangle &x, const Triangle &y)
                                 { return x.a[axis] + x.b[axis] + x.c[axis] < y.a[axis] + y.b[axis] + y.c[axis]; });
                split(from, middle);
                m_nodes[at].first = split(middle, to);
                return at;
            }
            std::vector<Triangle> m_triangles;
            std::vector<Node> m_nodes;
        };

        // ---- The pieces ----
        struct Source
        {
            std::shared_ptr<const Mesh> mesh;
            Matrix to = identity(); // (its space to the piece's)
            uint8_t levels = 0u;    // (the detail levels it is made for, a bit each)
            bool solid = true;      // (it leaves its depth: a surface to slide onto)
        };
        struct Model : Source
        {
            int onto = -1;       // (the level its places are on,
            size_t against = 0u; // and how many of that level's models they were worked out with)
            Place place;
        };
        // A level's surface: all the models made for it.
        struct Level
        {
            std::shared_ptr<const Surface> surface;
            size_t models = 0u; // (how many it is made of)
        };
        struct Piece
        {
            std::vector<Model> models;
            std::unordered_map<const Mesh *, std::vector<uint32_t>> byMesh; // (the models of each: several, of one instances share)
            Level levels[8];
            const std::vector<uint32_t> &with(const std::shared_ptr<const Mesh> &mesh) const
            {
                static const std::vector<uint32_t> none;
                const auto at = byMesh.find(mesh.get());
                return at != byMesh.end() ? at->second : none;
            }
            uint64_t serial = 0u, seen = 0u, asked = 0u; // (asked: the frame its last work was given out)
            bool working = false;
            size_t of(int level) const
            {
                return static_cast<size_t>(std::count_if(models.begin(), models.end(), [level](const Model &m) { return (m.levels >> level) & 1u; }));
            }
        };
        std::unordered_map<uint32_t, Piece> g_pieces;
        std::vector<Place> g_places; // (this frame's, by draw)
        std::vector<uint8_t> g_has;
        uint64_t g_frame = 0u, g_serial = 0u;
        constexpr float kTooFar = 25.0f; // (the level's units)
        constexpr uint64_t kAgain = 45u; // (frames between two workings of a piece whose models are still coming to light)

        bool logging()
        {
            static const bool on = std::getenv("TF_LOD_DITHER_LOG") && *std::getenv("TF_LOD_DITHER_LOG") == '1';
            return on;
        }
        std::atomic<bool> g_morph{true};

        // ---- The work, on a thread of its own: a surface of ten thousand triangles and sixty meshes onto it take some 12 ms ----
        struct Work
        {
            uint32_t piece = 0u;
            uint64_t serial = 0u;
            int level = 0;
            size_t models = 0u;
            std::shared_ptr<const Surface> surface; // (made already; none: from `sources`)
            std::vector<Source> sources;            // (the level's)
            std::vector<std::pair<size_t, Source>> wanted; // (the meshes to be placed, by their number in the piece)
            std::vector<Place> places;                     // (the answer, in the same order)
        };
        std::shared_ptr<const Surface> surfaceOf(const std::vector<Source> &sources)
        {
            auto s = std::make_shared<Surface>();
            const bool anySolid = std::any_of(sources.begin(), sources.end(), [](const Source &m) { return m.solid; });
            for (const Source &m : sources)
            {
                if (anySolid && !m.solid)
                    continue;
                const std::vector<Vertex> &v = m.mesh->vertices;
                const std::vector<uint32_t> &n = m.mesh->indices;
                for (size_t i = 0; i + 2 < n.size(); i += 3)
                {
                    if (n[i] >= v.size() || n[i + 1] >= v.size() || n[i + 2] >= v.size())
                        continue;
                    Triangle t;
                    Point *const corners[3] = {&t.a, &t.b, &t.c};
                    for (int k = 0; k < 3; ++k)
                        *corners[k] = through(m.to, v[n[i + k]].x, v[n[i + k]].y, v[n[i + k]].z);
                    s->add(t);
                }
            }
            s->build();
            return s;
        }
        Place placeOn(const Surface &onto, const Source &m, const Work &w)
        {
            Place place;
            Matrix back;
            if (!onto.size() || !inverse(m.to, back))
                return place;
            const bool same = isIdentity(m.to);
            auto out = std::make_shared<Mesh>();
            out->vertices = m.mesh->vertices;
            std::vector<float> apart;
            apart.reserve(out->vertices.size());
            for (Vertex &v : out->vertices)
            {
                const Point p = same ? Point{v.x, v.y, v.z} : through(m.to, v.x, v.y, v.z);
                Point q = p;
                if (!onto.nearest(p, q))
                    return place;
                const Point d = less(q, p);
                apart.push_back(std::sqrt(dot(d, d)));
                const Point o = same ? q : through(back, q[0], q[1], q[2]);
                v.x = o[0], v.y = o[1], v.z = o[2];
            }
            std::sort(apart.begin(), apart.end());
            const float half = apart[apart.size() / 2u], most = apart[apart.size() * 9u / 10u];
            const bool far = half > kTooFar; // (nothing of the other model is near: its part there has not been seen, or there is none)
            if (!far)
                place.places = std::move(out);
            place.back = std::clamp(1.1f * most, 0.5f, 12.0f);
            if (logging())
                std::fprintf(stderr, "[lod] piece %08x: levels %02x, a mesh of %zu vertices onto level %d's %zu triangles (%zu models): apart %.2f half, %.2f most, %.2f all%s\n",
                             w.piece, m.levels, apart.size(), w.level, onto.size(), w.models, half, most, apart.back(), far ? ", too far" : "");
            return place;
        }
        class Worker
        {
        public:
            ~Worker()
            {
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_quit = true;
                }
                m_more.notify_all();
                if (m_thread.joinable())
                    m_thread.join();
            }
            void give(Work &&w)
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (!m_thread.joinable())
                    m_thread = std::thread([this] { run(); });
                m_asked.push_back(std::move(w));
                m_more.notify_one();
            }
            std::vector<Work> done()
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                return std::exchange(m_done, {});
            }

        private:
            void run()
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                for (;;)
                {
                    m_more.wait(lock, [this] { return m_quit || !m_asked.empty(); });
                    if (m_quit)
                        return;
                    Work w = std::move(m_asked.front());
                    m_asked.pop_front();
                    lock.unlock();
                    const auto t0 = std::chrono::steady_clock::now();
                    if (!w.surface)
                        w.surface = surfaceOf(w.sources);
                    for (const auto &[at, source] : w.wanted)
                        w.places.push_back(placeOn(*w.surface, source, w));
                    if (logging())
                        std::fprintf(stderr, "[lod] piece %08x: %zu meshes placed on level %d in %.2f ms\n", w.piece, w.wanted.size(), w.level,
                                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                    w.sources.clear();
                    lock.lock();
                    m_done.push_back(std::move(w));
                }
            }
            std::mutex m_mutex;
            std::condition_variable m_more;
            std::deque<Work> m_asked;
            std::vector<Work> m_done;
            std::thread m_thread;
            bool m_quit = false;
        };
        Worker &worker()
        {
            static Worker w;
            return w;
        }
        void takeDone()
        {
            for (Work &w : worker().done())
            {
                const auto at = g_pieces.find(w.piece);
                if (at == g_pieces.end() || at->second.serial != w.serial) // (gone meanwhile)
                    continue;
                Piece &piece = at->second;
                piece.working = false;
                piece.levels[w.level] = Level{w.surface, w.models};
                for (size_t i = 0; i < w.wanted.size(); ++i)
                    if (const size_t k = w.wanted[i].first; k < piece.models.size())
                        piece.models[k].onto = w.level, piece.models[k].against = w.models, piece.models[k].place = std::move(w.places[i]);
            }
        }
        // The piece's meshes among `models` that have no places on the piece's surface at `level`, or on less of it than is known now.
        void ask(uint32_t group, Piece &piece, int level, const std::vector<size_t> &models)
        {
            if (piece.working || level < 0 || models.empty())
                return;
            const size_t known = piece.of(level);
            Work w;
            bool first = false;
            for (const size_t k : models)
                if (const Model &m = piece.models[k]; m.onto != level || m.against != known)
                {
                    first = first || m.onto != level;
                    w.wanted.push_back({k, m});
                }
            if (!known || w.wanted.empty() || (!first && g_frame - piece.asked < kAgain))
                return;
            w.piece = group, w.serial = piece.serial, w.level = level, w.models = known;
            if (piece.levels[level].models == known)
                w.surface = piece.levels[level].surface;
            else
                for (const Model &m : piece.models)
                    if ((m.levels >> level) & 1u)
                        w.sources.push_back(m);
            piece.working = true;
            piece.asked = g_frame;
            worker().give(std::move(w));
        }
        bool takes(const Draw &d)
        {
            return d.lodSide && d.lodGroup && d.mesh && !d.mesh->sprites && !d.mesh->immediate && !d.mesh->primitive && !d.mesh->effect && !d.mesh->particle &&
                   d.mesh->vertices.size() >= 3u && !d.mesh->indices.empty() && !d.meshB &&
                   !d.shader.blockOf(Routine::Instances); // (those: the forest's, a place an instance)
        }
        bool near(const Matrix &a, const Matrix &b)
        {
            for (int i = 0; i < 16; ++i)
                if (std::fabs(a[i] - b[i]) > (i >= 12 ? 0.05 : 0.002))
                    return false;
            return true;
        }
        // The piece's space to the screen now: from a draw of a mesh the piece has once - a model shared by several instances stands
        // at a place each -, or else the place most of its draws agree on. At first, the matrix most of them have.
        bool screenOf(const std::vector<Draw> &draws, const std::vector<uint32_t> &list, const Piece &piece, Matrix &screen)
        {
            if (piece.models.empty())
            {
                size_t best = 0u;
                for (size_t a = 0; a < list.size() && a < 16u; ++a)
                {
                    size_t same = 0u;
                    for (const uint32_t i : list)
                        same += std::memcmp(draws[i].matrix, draws[list[a]].matrix, sizeof(float) * 16u) == 0;
                    if (same > best)
                        best = same, screen = of(draws[list[a]].matrix);
                }
                return true;
            }
            const auto from = [&](const Draw &d, const Model &m, Matrix &out) {
                Matrix back;
                if (isIdentity(m.to))
                    out = of(d.matrix);
                else if (inverse(m.to, back))
                    out = times(back, of(d.matrix));
                else
                    return false;
                return true;
            };
            for (const bool own : {true, false}) // (one in the piece's own space first: its matrix as it is)
                for (const uint32_t i : list)
                {
                    const std::vector<uint32_t> &its = piece.with(draws[i].mesh);
                    if (its.size() == 1u && isIdentity(piece.models[its[0]].to) == own)
                        return from(draws[i], piece.models[its[0]], screen);
                }
            size_t best = 0u;
            for (size_t a = 0; a < list.size() && a < 4u; ++a)
                for (const uint32_t k : piece.with(draws[list[a]].mesh))
                {
                    Matrix it, back;
                    if (!from(draws[list[a]], piece.models[k], it) || !inverse(it, back))
                        continue;
                    size_t fit = 0u;
                    for (size_t b = 0; b < list.size() && b < 24u; ++b)
                    {
                        const Draw &d = draws[list[b]];
                        const Matrix to = times(of(d.matrix), back);
                        const std::vector<uint32_t> &its = piece.with(d.mesh);
                        fit += std::any_of(its.begin(), its.end(), [&](uint32_t x) { return near(piece.models[x].to, to); });
                    }
                    if (fit > best)
                        best = fit, screen = it;
                }
            return best != 0u;
        }
    }

    void begin(const std::vector<Draw> &draws)
    {
        ++g_frame;
        g_has.assign(draws.size(), 0u);
        const bool morph = g_morph.load(std::memory_order_relaxed);
        static std::unordered_map<uint32_t, std::vector<uint32_t>> now; // (a piece's draws)
        for (auto &[group, list] : now)
            list.clear();
        bool any = false;
        for (size_t i = 0; i < draws.size(); ++i)
            if (draws[i].lodSide && takes(draws[i]))
                now[draws[i].lodGroup].push_back(static_cast<uint32_t>(i)), any = true;
        if (!any && g_pieces.empty())
            return;
        takeDone();
        if (g_places.size() < draws.size())
            g_places.resize(draws.size());
        for (auto it = now.begin(); it != now.end();)
        {
            const std::vector<uint32_t> &list = it->second;
            if (list.empty())
            {
                it = now.erase(it);
                continue;
            }
            Piece &piece = g_pieces[it->first];
            if (piece.seen && g_frame - piece.seen > 1u)
                if (std::any_of(piece.models.begin(), piece.models.end(), [](const Model &m) { return m.mesh.use_count() == 1; }))
                    piece = Piece{}, piece.serial = 0u; // (its meshes let go of: another level's piece at the same address)
            if (!piece.serial)
                piece.serial = ++g_serial;
            piece.seen = g_frame;
            Matrix screen;
            if (!screenOf(draws, list, piece, screen)) // (none of its meshes known is drawn now: met again from elsewhere)
            {
                piece = Piece{};
                piece.serial = ++g_serial;
                piece.seen = g_frame;
                screenOf(draws, list, piece, screen);
            }
            Matrix toPiece{};
            bool inverted = false;
            static std::vector<std::pair<uint32_t, size_t>> which; // (a draw and its model)
            which.clear();
            for (const uint32_t i : list)
            {
                const Draw &d = draws[i];
                Matrix to = identity();
                if (const Matrix m = of(d.matrix); m != screen)
                {
                    if (!inverted && !inverse(screen, toPiece))
                        continue;
                    inverted = true;
                    to = times(m, toPiece);
                    if (near(to, identity()))
                        to = identity();
                }
                std::vector<Model> &models = piece.models;
                size_t k = models.size();
                for (const uint32_t x : piece.with(d.mesh))
                    if (near(models[x].to, to))
                    {
                        k = x;
                        break;
                    }
                if (k == models.size())
                {
                    if (models.size() >= 4096u)
                        continue;
                    Model m;
                    m.mesh = d.mesh;
                    m.to = to;
                    m.levels = d.lodLevels;
                    m.solid = !(d.mesh->prim & 0x40u) || ((d.zbuf >> 32) & 1u) == 0u;
                    models.push_back(std::move(m));
                    piece.byMesh[d.mesh.get()].push_back(static_cast<uint32_t>(k));
                    if (logging() && !isIdentity(to))
                        std::fprintf(stderr, "[lod] piece %08x: a mesh of levels %02x in a space of its own: %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f\n",
                                     it->first, d.lodLevels, to[0], to[1], to[2], to[3], to[4], to[5], to[6], to[7], to[8], to[9], to[10], to[11], to[12], to[13], to[14], to[15]);
                }
                if (d.lodSide != 3u)
                    which.push_back({i, k});
            }
            std::vector<size_t> wanted[8]; // (by the level they go to: a piece's two sides go to two)
            for (const auto &[i, k] : which)
            {
                const bool nearer = draws[i].lodSide == 1u;
                const Model &m = piece.models[k];
                const int level = draws[i].lodLevel - (nearer ? 1 : 0);
                if (level >= 0 && level < 8)
                    wanted[level].push_back(k);
                g_has[i] = 1u;
                g_places[i] = Place{};
                if (m.onto != level)
                    continue;
                const float t = std::clamp(draws[i].lodShare, 0.0f, 1.0f), eased = t * t * (3.0f - 2.0f * t);
                g_places[i] = m.place;
                g_places[i].own = nearer ? eased : 1.0f - eased;
                if (!morph)
                    g_places[i].places = nullptr;
            }
            for (int level = 0; level < 8; ++level)
                ask(it->first, piece, level, wanted[level]);
            if (logging() && g_frame % 120u == 0u)
                std::fprintf(stderr, "[lod] piece %08x: %zu draws, %zu of them changing, %zu models known (levels %zu %zu %zu %zu %zu %zu)%s\n", it->first, list.size(), which.size(), piece.models.size(),
                             piece.of(0), piece.of(1), piece.of(2), piece.of(3), piece.of(4), piece.of(5), piece.working ? ", at work" : "");
            ++it;
        }
        if ((g_frame & 255u) == 0u)
            for (auto it = g_pieces.begin(); it != g_pieces.end();)
                it = g_frame - it->second.seen > 1800u ? g_pieces.erase(it) : std::next(it);
    }

    const Place *of(size_t draw) { return draw < g_has.size() && g_has[draw] ? &g_places[draw] : nullptr; }
}

namespace nr
{
    void setLodMorph(bool on) { lodmorph::g_morph.store(on, std::memory_order_relaxed); }
}
