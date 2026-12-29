// tools/vu1_recompile.py's emitter in C++, for a player's device, which has no Python: the same text to the letter
// (tests/check_maker.py compares them). What each part does, and why, is said there and in docs/RENDERER.md ("Microcode recompiled").
#include "vu1_translate.h"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace
{
    std::string text(const char *format, ...)
    {
        char buffer[512];
        va_list values;
        va_start(values, format);
        const int length = std::vsnprintf(buffer, sizeof(buffer), format, values);
        va_end(values);
        if (length < 0 || length >= static_cast<int>(sizeof(buffer)))
            throw std::runtime_error("a line of the VU1 translation is too long");
        return buffer;
    }

    [[noreturn]] void fail(uint32_t pc, const char *what) { throw std::runtime_error(text("%04x: %s", pc, what)); }

    // VU dest (x = 8) to _mm_blend_ps's (x = 1).
    int blendMask(uint32_t dest) { return static_cast<int>(((dest >> 3) & 1) | (((dest >> 2) & 1) << 1) | (((dest >> 1) & 1) << 2) | ((dest & 1) << 3)); }

    // Whether the upper is an FMAC instruction that sets the MAC and status flags.
    bool flagSetting(uint32_t upper)
    {
        if (upper & 0x80000000u || ((upper >> 21) & 0xF) == 0)
            return false;
        const uint32_t op = upper & 0x3F;
        const auto either = [](uint32_t v) { return v == 0x1E || (v >= 0x20 && v <= 0x2A) || (v >= 0x2C && v <= 0x2E); };
        if (op < 0x1C)
            return (op >> 2) != 4 && (op >> 2) != 5;
        if (op < 0x3C)
            return op == 0x1C || either(op);
        const uint32_t code = (upper & 3) | ((upper >> 4) & 0x7C);
        return code <= 0x0F || (code >= 0x18 && code <= 0x1C) || either(code);
    }

    struct Lower
    {
        uint32_t op7, dest, it, is, id, fsf, ftf;
        int imm11;
        explicit Lower(uint32_t w)
            : op7(w >> 25), dest((w >> 21) & 0xF), it((w >> 16) & 0x1F), is((w >> 11) & 0x1F), id((w >> 6) & 0x1F), fsf((w >> 21) & 3), ftf((w >> 23) & 3),
              imm11(w & 0x400 ? static_cast<int>(w & 0x7FF) - 0x800 : static_cast<int>(w & 0x7FF))
        {
        }
    };

    struct Control
    {
        enum Kind { None, Branch, Jump, Register } kind = None;
        uint32_t op7 = 0, target = 0, reg = 0;
        int link = -1; // (none)
    };

    Control controlOf(uint32_t pc, uint32_t lower, uint32_t upper)
    {
        if (upper & 0x80000000u)
            return {};
        const Lower f(lower);
        const uint32_t target = static_cast<uint32_t>(static_cast<int>(pc) + 8 + f.imm11 * 8) & 0x3FFF;
        switch (f.op7)
        {
        case 0x20: return {Control::Jump, f.op7, target, 0, -1};
        case 0x21: return {Control::Jump, f.op7, target, 0, static_cast<int>(f.it & 0xF)};
        case 0x24: return {Control::Register, f.op7, 0, f.is & 0xF, -1};
        case 0x25: return {Control::Register, f.op7, 0, f.is & 0xF, static_cast<int>(f.it & 0xF)};
        case 0x28: case 0x29: case 0x2C: case 0x2D: case 0x2E: case 0x2F: return {Control::Branch, f.op7, target, 0, -1};
        default: return {};
        }
    }

    using Lines = std::vector<std::string>;

    class Emitter
    {
    public:
        Emitter(const std::vector<uint8_t> &code, const std::vector<vu1_translate::Lag> &lags, std::vector<uint32_t> entries, std::vector<uint32_t> calls, std::string name)
            : m_code(code), m_entries(std::move(entries)), m_calls(std::move(calls)), m_name(std::move(name))
        {
            for (const auto &lag : lags)
                m_lags[lag.pc][lag.kind] = lag.back;
            m_labels.insert(m_entries.begin(), m_entries.end());
            m_labels.insert(m_calls.begin(), m_calls.end());
        }

        std::string emit();

    private:
        struct Pair
        {
            uint32_t lower, upper;
        };
        struct Target // where an upper's result goes
        {
            enum Kind { None, Vf, Acc, Clip } kind = None;
            uint32_t reg = 0, dest = 0;
        };
        struct Load // a lower's write of a VF register
        {
            uint32_t reg, dest;
            std::string value;
        };
        struct LowerResult
        {
            std::optional<Load> load;
            int backup = -1;
            Control control;
        };

        Pair word(uint32_t pc) const
        {
            if (pc + 8 > m_code.size())
                fail(pc, "past the end of the microcode");
            Pair p;
            std::memcpy(&p.lower, m_code.data() + pc, 4);
            std::memcpy(&p.upper, m_code.data() + pc + 4, 4);
            return p;
        }

        int lag(uint32_t pc, const char *kind) const
        {
            const auto site = m_lags.find(pc);
            if (site == m_lags.end() || !site->second.count(kind))
                fail(pc, "no measured lag for a read");
            const int back = site->second.at(kind);
            if (back > 6)
                fail(pc, "a lag too long");
            return back;
        }

        void explore();
        Target emitUpper(uint32_t pc, uint32_t upper, Lines &out);
        LowerResult emitLower(uint32_t pc, uint32_t lower, uint32_t upper, Lines &out);
        void emitPair(uint32_t pc, Lines &out);

        static std::string branchVi(uint32_t reg) { return reg ? text("(bkReg == %u ? bkVal : vi[%u])", reg, reg) : "0"; }

        const std::vector<uint8_t> &m_code;
        std::map<uint32_t, std::map<std::string, int>> m_lags;
        std::vector<uint32_t> m_entries, m_calls;
        std::string m_name;
        std::map<uint32_t, Pair> m_pairs;
        std::set<uint32_t> m_labels, m_links, m_flagProducers;
    };

    void Emitter::explore()
    {
        std::vector<uint32_t> todo = m_entries;
        todo.insert(todo.end(), m_calls.begin(), m_calls.end());
        while (!todo.empty())
        {
            uint32_t pc = todo.back();
            todo.pop_back();
            while (!m_pairs.count(pc))
            {
                const Pair p = word(pc);
                m_pairs[pc] = p;
                const Control control = controlOf(pc, p.lower, p.upper);
                const uint32_t delay = pc + 8, after = pc + 16;
                if (p.upper & 0x40000000u) // E bit: the pair after it ends the program
                {
                    if (!m_pairs.count(delay))
                    {
                        const Pair d = word(delay);
                        m_pairs[delay] = d;
                        if (controlOf(delay, d.lower, d.upper).kind != Control::None)
                            fail(delay, "a branch in the E bit's delay slot");
                    }
                    break;
                }
                if (control.kind != Control::None)
                {
                    const Pair d = word(delay);
                    if (controlOf(delay, d.lower, d.upper).kind != Control::None)
                        fail(delay, "a branch in a delay slot");
                    if (d.upper & 0x40000000u)
                        fail(delay, "an E bit in a delay slot");
                    m_pairs[delay] = d;
                    const auto link = [&]()
                    {
                        if (control.link < 0)
                            return;
                        m_links.insert(after);
                        m_labels.insert(after);
                        todo.push_back(after);
                    };
                    if (control.kind == Control::Jump)
                    {
                        m_labels.insert(control.target);
                        todo.push_back(control.target);
                        link();
                    }
                    else if (control.kind == Control::Register)
                        link();
                    else
                    {
                        m_labels.insert(control.target);
                        m_labels.insert(after);
                        todo.push_back(control.target);
                        todo.push_back(after);
                    }
                    break;
                }
                pc += 8;
            }
        }
        // where status/MAC reads take their value from: the flag-setting FMAC instructions `lag` back in the same straight-line code
        for (const auto &[pc, kinds] : m_lags)
            for (const auto &[kind, back] : kinds)
            {
                if ((kind != "status" && kind != "mac") || !m_pairs.count(pc))
                    continue;
                int count = -1;
                for (uint32_t at = pc;;)
                {
                    at -= 8;
                    if (!m_pairs.count(at))
                        fail(pc, "a flag read's producer is not in straight code");
                    if (flagSetting(m_pairs[at].upper) && ++count == back)
                    {
                        m_flagProducers.insert(at);
                        break;
                    }
                    if (m_labels.count(at))
                        fail(pc, "a flag read's producer is behind a label");
                }
            }
    }

    enum Kind { Add, Sub, Mul, Madd, Msub, Max, Mini, NoKind };
    enum Form { Vec, Bc, Q, I };

    Emitter::Target Emitter::emitUpper(uint32_t pc, uint32_t upper, Lines &out)
    {
        const uint32_t op = upper & 0x3F, dest = (upper >> 21) & 0xF;
        const uint32_t ft = (upper >> 16) & 0x1F, fs = (upper >> 11) & 0x1F, fd = (upper >> 6) & 0x1F;
        const bool flags = m_flagProducers.count(pc) != 0;

        const auto arith = [&](Kind kind, Form form, uint32_t bc, bool toAcc, uint32_t target) -> Target
        {
            std::string b;
            switch (form)
            {
            case Vec: b = text("clamp(vf[%u])", ft); break;
            case Bc: b = text("lane(clamp(vf[%u]), %u)", ft, bc); break;
            case Q: b = text("clamp(_mm_set1_ps(qh[(qn - 1u - %du) & 7u]))", lag(pc, "q")); break;
            case I: b = "clamp(_mm_set1_ps(ireg))"; break;
            }
            out.push_back(text("const __m128 ua_ = clamp(vf[%u]), ub_ = %s;", fs, b.c_str()));
            static const char *const kExpressions[] = {"_mm_add_ps(ua_, ub_)", "_mm_sub_ps(ua_, ub_)", "_mm_mul_ps(ua_, ub_)",
                                                       "_mm_add_ps(clamp(acc), _mm_mul_ps(ua_, ub_))", "_mm_sub_ps(clamp(acc), _mm_mul_ps(ua_, ub_))"};
            out.push_back(text("const __m128 u = %s;", kExpressions[kind]));
            if (flags)
                out.push_back(text("pushFlags(fh, fn, fmacFlags(%d, ua_, ub_, clamp(acc), %u));", static_cast<int>(kind), dest));
            return toAcc ? Target{Target::Acc, 0, dest} : Target{Target::Vf, target, dest};
        };
        const auto larger = [&](Kind kind, Form form, uint32_t bc) -> Target
        {
            const std::string b = form == Vec ? text("vf[%u]", ft) : form == Bc ? text("lane(vf[%u], %u)", ft, bc) : std::string("_mm_set1_ps(ireg)");
            out.push_back(text("const __m128 u = %s(vf[%u], %s);", kind == Max ? "maxBits" : "mini", fs, b.c_str()));
            return {Target::Vf, fd, dest};
        };
        const auto outer = [&](bool toAcc) -> Target // OPMSUB and OPMULA
        {
            out.push_back(text("const __m128 ua_ = _mm_shuffle_ps(clamp(vf[%u]), clamp(vf[%u]), _MM_SHUFFLE(3, 0, 2, 1));", fs, fs));
            out.push_back(text("const __m128 ub_ = _mm_shuffle_ps(clamp(vf[%u]), clamp(vf[%u]), _MM_SHUFFLE(3, 1, 0, 2));", ft, ft));
            out.push_back(toAcc ? "const __m128 u = _mm_blend_ps(_mm_mul_ps(ua_, ub_), _mm_setzero_ps(), 0x8);"
                                : "const __m128 u = _mm_blend_ps(_mm_sub_ps(clamp(acc), _mm_mul_ps(ua_, ub_)), _mm_setzero_ps(), 0x8);");
            if (flags)
                out.push_back(text("pushFlags(fh, fn, fmacFlags(%d, ua_, ub_, clamp(acc), %u));", toAcc ? 6 : 5, dest));
            return toAcc ? Target{Target::Acc, 0, dest} : Target{Target::Vf, fd, dest};
        };
        struct Entry
        {
            Kind kind = NoKind;
            Form form = Vec;
        };

        if (op < 0x1C)
        {
            static const Kind kKinds[] = {Add, Sub, Madd, Msub, Max, Mini, Mul};
            const Kind kind = kKinds[op >> 2];
            return kind == Max || kind == Mini ? larger(kind, Bc, op & 3) : arith(kind, Bc, op & 3, false, fd);
        }
        if (op < 0x3C)
        {
            if (op == 0x2E)
                return outer(false);
            static const Entry kTable[] = {{Mul, Q}, {Max, I}, {Mul, I}, {Mini, I}, {Add, Q}, {Madd, Q}, {Add, I}, {Madd, I}, {Sub, Q}, {Msub, Q}, {Sub, I}, {Msub, I},
                                           {Add, Vec}, {Madd, Vec}, {Mul, Vec}, {Max, Vec}, {Sub, Vec}, {Msub, Vec}, {NoKind, Vec}, {Mini, Vec}};
            if (op > 0x2F)
                fail(pc, "an upper instruction it does not know");
            const Entry e = kTable[op - 0x1C];
            return e.kind == Max || e.kind == Mini ? larger(e.kind, e.form, 0) : arith(e.kind, e.form, 0, false, fd);
        }
        const uint32_t code = (upper & 3) | ((upper >> 4) & 0x7C);
        if (code <= 0x0F || (code >= 0x18 && code <= 0x1B))
        {
            static const Kind kKinds[] = {Add, Sub, Madd, Msub, NoKind, NoKind, Mul};
            return arith(kKinds[code >> 2], Bc, code & 3, true, 0);
        }
        if (code >= 0x10 && code <= 0x17)
        {
            static const int kScales[] = {1, 16, 4096, 32768};
            const int scale = kScales[code & 3];
            if (code < 0x14)
            {
                std::string value = text("_mm_cvtepi32_ps(_mm_castps_si128(vf[%u]))", fs);
                if (scale != 1)
                    value = text("_mm_mul_ps(%s, _mm_set1_ps(1.0f / %d.0f))", value.c_str(), scale);
                out.push_back(text("const __m128 u = %s;", value.c_str()));
            }
            else
                out.push_back(text("const __m128 u = _mm_castsi128_ps(ftoi(vf[%u], %d.0f));", fs, scale));
            return {Target::Vf, ft, dest};
        }
        if (code == 0x1D) // ABS
        {
            out.push_back(text("const __m128 u = _mm_andnot_ps(_mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0x80000000u))), clamp(vf[%u]));", fs));
            return {Target::Vf, ft, dest};
        }
        if (code == 0x1F) // CLIP
        {
            out.push_back(text("const uint32_t judged = clipFlags(_mm_blend_ps(vf[%u], lane(vf[%u], 3), 0x8));", fs, ft));
            return {Target::Clip, 0, 0};
        }
        if (code == 0x2E)
            return outer(true);
        if (code == 0x2F || code == 0x30)
            return {};
        static const std::map<uint32_t, Entry> kAcc = {{0x1C, {Mul, Q}}, {0x1E, {Mul, I}}, {0x20, {Add, Q}}, {0x21, {Madd, Q}}, {0x22, {Add, I}}, {0x23, {Madd, I}},
                                                       {0x24, {Sub, Q}}, {0x25, {Msub, Q}}, {0x26, {Sub, I}}, {0x27, {Msub, I}}, {0x28, {Add, Vec}}, {0x29, {Madd, Vec}},
                                                       {0x2A, {Mul, Vec}}, {0x2C, {Sub, Vec}}, {0x2D, {Msub, Vec}}};
        const auto found = kAcc.find(code);
        if (found == kAcc.end())
            fail(pc, "an upper special instruction it does not know");
        return arith(found->second.kind, found->second.form, 0, true, 0);
    }

    Emitter::LowerResult Emitter::emitLower(uint32_t pc, uint32_t lower, uint32_t upper, Lines &out)
    {
        if (upper & 0x80000000u) // LOI
        {
            out.push_back(text("ireg = fromBits(0x%08xu);", lower));
            return {};
        }
        if (lower == 0 || lower == 0x8000033Cu)
            return {};
        const Lower f(lower);
        const uint32_t it = f.it & 0xF, is = f.is & 0xF, id = f.id & 0xF, lft = f.it, lfs = f.is, dest = f.dest;
        const int mask = blendMask(dest);
        std::vector<int> lanes;
        for (int l = 0; l < 4; ++l)
            if (dest & (8u >> l))
                lanes.push_back(l);

        const auto viSet = [&](uint32_t reg, const std::string &value, bool backup) -> LowerResult
        {
            if (reg == 0)
                out.push_back("(void)(" + value + ");");
            else if (backup)
            {
                out.push_back(text("{ const int32_t v_ = static_cast<int16_t>(%s); bkVal = vi[%u]; vi[%u] = v_; }", value.c_str(), reg, reg));
                return {std::nullopt, static_cast<int>(reg), {}};
            }
            else
                out.push_back(text("vi[%u] = static_cast<int16_t>(%s);", reg, value.c_str()));
            return {};
        };
        const auto step = [&](uint32_t reg, char sign) { out.push_back(text("bkVal = vi[%u]; vi[%u] = static_cast<int16_t>(vi[%u] %c 1);", reg, reg, reg, sign)); };
        const auto load = [&](std::string value) -> LowerResult { return {Load{lft, dest, std::move(value)}, -1, {}}; };
        const auto firstLane = [&]() { return lanes.empty() ? (fail(pc, "a load of no lane"), 0) : lanes[0]; };

        if (f.op7 == 0x40)
        {
            const uint32_t low = lower & 0x3F;
            if (low == 0x30 || low == 0x31 || low == 0x34 || low == 0x35)
                return viSet(id, text("vi[%u] %c vi[%u]", is, low == 0x30 ? '+' : low == 0x31 ? '-' : low == 0x34 ? '&' : '|', it), true);
            if (low == 0x32)
            {
                const int imm5 = static_cast<int>((lower >> 6) & 0x1F) - (lower & 0x400 ? 0x20 : 0);
                return viSet(it, text("vi[%u] + (%d)", is, imm5), true);
            }
            if (low < 0x3C)
                fail(pc, "a lower instruction it does not know");
            const uint32_t c = (lower & 3) | ((lower >> 4) & 0x7C);
            switch (c)
            {
            case 0x30: return load(text("vf[%u]", lfs));                                                              // MOVE
            case 0x31: return load(text("_mm_shuffle_ps(vf[%u], vf[%u], _MM_SHUFFLE(0, 3, 2, 1))", lfs, lfs));       // MR32
            case 0x34: case 0x36:                                                                                     // LQI LQD
            {
                if (c == 0x36)
                    step(is, '-');
                out.push_back(text("const __m128 loaded_ = loadQ(data, static_cast<uint32_t>(vi[%u]));", is));
                if (c == 0x34)
                    step(is, '+');
                LowerResult r = load("loaded_");
                r.backup = is ? static_cast<int>(is) : -1;
                return r;
            }
            case 0x35: case 0x37: // SQI SQD
                if (c == 0x37)
                    step(it, '-');
                out.push_back(text("storeMasked(data, static_cast<uint32_t>(vi[%u]), vf[%u], %d);", it, lfs, mask));
                if (c == 0x35)
                    step(it, '+');
                return {std::nullopt, it ? static_cast<int>(it) : -1, {}};
            case 0x38: // DIV
                out.push_back(text("pushQ(qh, qn, _mm_cvtss_f32(divide(lane(vf[%u], %u), lane(vf[%u], %u))));", lfs, f.fsf, lft, f.ftf));
                return {};
            case 0x39: // SQRT
                out.push_back(text("pushQ(qh, qn, _mm_cvtss_f32(_mm_sqrt_ps(_mm_andnot_ps(signMask(), clamp(lane(vf[%u], %u))))));", lft, f.ftf));
                return {};
            case 0x3A: // RSQRT
                out.push_back(text("pushQ(qh, qn, _mm_cvtss_f32(rsqrtDivide(lane(vf[%u], %u), lane(vf[%u], %u))));", lfs, f.fsf, lft, f.ftf));
                return {};
            case 0x3B: return {}; // WAITQ
            case 0x3C: return viSet(it, text("_mm_extract_epi32(_mm_castps_si128(vf[%u]), %u) & 0xFFFF", lfs, f.fsf), true); // MTIR
            case 0x3D: return load(text("_mm_castsi128_ps(_mm_set1_epi32(static_cast<int16_t>(vi[%u])))", is));              // MFIR
            case 0x3E: return viSet(it, text("word(data, static_cast<uint32_t>(vi[%u]), %d) & 0xFFFF", is, firstLane()), false); // ILWR
            case 0x3F: // ISWR
                for (const int l : lanes)
                    out.push_back(text("storeHalf(data, static_cast<uint32_t>(vi[%u]), %d, static_cast<uint32_t>(vi[%u]));", is, l, it));
                return {};
            case 0x64: return load(text("_mm_set1_ps(ph[(pn - 1u - %du) & 7u])", lag(pc, "p"))); // MFP
            case 0x68: return viSet(it, "static_cast<int32_t>(state.top & 0x3FFu)", false);      // XTOP
            case 0x69: return viSet(it, "static_cast<int32_t>(state.itop & 0x3FFu)", false);     // XITOP
            case 0x6C: // XGKICK
                out.push_back(text("kickAt(run, data, static_cast<uint32_t>(vi[%u]) & 0xFFFFu);", is));
                return {};
            case 0x72: case 0x73: // ELENG ERLENG
                out.push_back(text("pushP(ph, pn, %s(vf[%u]));", c == 0x72 ? "eleng" : "erleng", lfs));
                return {};
            default: fail(pc, "a lower special instruction it does not know");
            }
        }
        const auto from = [&](const char *history, const char *count, const char *kind) { return text("%s[(%s - 1u - %du) & 7u]", history, count, lag(pc, kind)); };
        switch (f.op7)
        {
        case 0x00: return load(text("loadQ(data, static_cast<uint32_t>(vi[%u] + (%d)))", is, f.imm11)); // LQ
        case 0x01: // SQ
            out.push_back(text("storeMasked(data, static_cast<uint32_t>(vi[%u] + (%d)), vf[%u], %d);", it, f.imm11, lfs, mask));
            return {};
        case 0x04: return viSet(it, text("word(data, static_cast<uint32_t>(vi[%u] + (%d)), %d) & 0xFFFF", is, f.imm11, firstLane()), false); // ILW
        case 0x05: // ISW
            for (const int l : lanes)
                out.push_back(text("storeHalf(data, static_cast<uint32_t>(vi[%u] + (%d)), %d, static_cast<uint32_t>(vi[%u]));", is, f.imm11, l, it));
            return {};
        case 0x08: case 0x09: // IADDIU ISUBIU
            return viSet(it, text("vi[%u] %c %u", is, f.op7 == 0x08 ? '+' : '-', (lower & 0x7FF) | ((lower >> 10) & 0x7800)), true);
        case 0x11: // FCSET
            out.push_back(text("cf = 0x%06xu; pushClip(ch, cn, cf);", lower & 0xFFFFFF));
            return {};
        case 0x10: case 0x12: case 0x13: // FCEQ FCAND FCOR
        {
            const std::string seen = from("ch", "cn", "clip");
            const uint32_t imm = lower & 0xFFFFFF;
            return viSet(1, "(" + (f.op7 == 0x10   ? text("(%s & 0xFFFFFFu) == 0x%06xu", seen.c_str(), imm)
                                   : f.op7 == 0x12 ? text("(%s & 0x%06xu) != 0u", seen.c_str(), imm)
                                                   : text("((%s | 0x%06xu) & 0xFFFFFFu) == 0xFFFFFFu", seen.c_str(), imm)) + ") ? 1 : 0", false);
        }
        case 0x1C: return viSet(it, "static_cast<int32_t>(" + from("ch", "cn", "clip") + " & 0xFFFu)", false); // FCGET
        case 0x14: case 0x16: case 0x17: // FSEQ FSAND FSOR
        {
            const uint32_t imm = (((lower >> 21) & 1) << 11) | (lower & 0x7FF);
            if (imm & ~0xFu && f.op7 != 0x14)
                fail(pc, "a status read of sticky or I/D bits");
            return viSet(it, text("static_cast<int32_t>((%s >> 16) %s 0x%03xu)", from("fh", "fn", "status").c_str(), f.op7 == 0x14 ? "==" : f.op7 == 0x16 ? "&" : "|", imm), false);
        }
        case 0x18: // FMEQ
            return viSet(it, text("static_cast<int32_t>((%s & 0xFFFFu) == static_cast<uint32_t>(vi[%u] & 0xFFFF))", from("fh", "fn", "mac").c_str(), is), false);
        case 0x1A: case 0x1B: // FMAND FMOR
            return viSet(it, text("static_cast<int32_t>((%s & 0xFFFFu) %c static_cast<uint32_t>(vi[%u]))", from("fh", "fn", "mac").c_str(), f.op7 == 0x1A ? '&' : '|', is), false);
        default: break;
        }
        const Control control = controlOf(pc, lower, upper);
        if (control.kind == Control::None)
            fail(pc, "a lower instruction it does not know");
        return {std::nullopt, -1, control};
    }

    void Emitter::emitPair(uint32_t pc, Lines &out)
    {
        const Pair pair = m_pairs.at(pc);
        out.push_back(text("// %04x", pc));
        out.push_back("{");
        Lines body;
        const Target target = emitUpper(pc, pair.upper, body);
        const LowerResult lower = emitLower(pc, pair.lower, pair.upper, body);
        if (lower.load)
        {
            body.push_back("const __m128 l_ = " + lower.load->value + ";");
            if (const uint32_t reg = lower.load->reg; reg != 0 && !(target.kind == Target::Vf && target.reg == reg))
                body.push_back(text("vf[%u] = _mm_blend_ps(vf[%u], l_, %d);", reg, reg, blendMask(lower.load->dest)));
        }
        if (target.kind == Target::Acc)
            body.push_back(text("acc = _mm_blend_ps(acc, u, %d);", blendMask(target.dest)));
        else if (target.kind == Target::Clip)
            body.push_back("cf = ((cf << 6) | judged) & 0xFFFFFFu; pushClip(ch, cn, cf);");
        else if (target.kind == Target::Vf && target.reg != 0)
            body.push_back(text("vf[%u] = _mm_blend_ps(vf[%u], u, %d);", target.reg, target.reg, blendMask(target.dest)));
        body.push_back(text("bkReg = %d;", lower.backup));
        for (const std::string &line : body)
            out.push_back("    " + line);
        out.push_back("}");
    }

    std::string Emitter::emit()
    {
        explore();
        Lines out;
        out.push_back(text("// Generated by tools/vu1_recompile.py: %s, %zu pairs. Do not edit.", m_name.c_str(), m_pairs.size()));
        out.push_back("bool " + m_name + "(VU1State &state, uint8_t *data, ps2vu1native::Run &run)");
        for (const char *line : {"{",
                                 "    __m128 vf[32];",
                                 "    for (int r = 0; r < 32; ++r) vf[r] = _mm_loadu_ps(state.vf[r]);",
                                 "    vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);",
                                 "    int32_t vi[16];",
                                 "    for (int r = 0; r < 16; ++r) vi[r] = static_cast<int16_t>(state.vi[r]);",
                                 "    vi[0] = 0;",
                                 "    __m128 acc = _mm_loadu_ps(state.acc);",
                                 "    float ireg = state.i;",
                                 "    float qh[8]; uint32_t qn = 0; qh[7] = state.q;",
                                 "    float ph[8]; uint32_t pn = 0; ph[7] = state.p;",
                                 "    uint32_t cf = state.clip & 0xFFFFFFu; uint32_t ch[8]; uint32_t cn = 0; ch[7] = cf;",
                                 "    uint32_t fh[8]; uint32_t fn = 0; fh[7] = (state.status << 16) | (state.mac & 0xFFFFu);",
                                 "    int bkReg = -1; int32_t bkVal = 0;",
                                 "    uint32_t pc = state.pc;",
                                 "    (void)fn; (void)fh; (void)cn; (void)ch; (void)pn; (void)ph; (void)qn; (void)qh; (void)ireg; (void)bkVal;",
                                 "dispatch:",
                                 "    switch (pc)",
                                 "    {"})
            out.push_back(line);
        std::set<uint32_t> targets = m_links;
        targets.insert(m_entries.begin(), m_entries.end());
        targets.insert(m_calls.begin(), m_calls.end());
        for (const uint32_t target : targets)
            out.push_back(text("    case 0x%04xu: goto L_%04x;", target, target));
        out.push_back("    default: return false; // (an unknown jump: not taken by the batches let in)");
        out.push_back("    }");
        bool fallsIn = false; // whether the pair before falls through to this one
        for (auto at = m_pairs.begin(); at != m_pairs.end(); ++at)
        {
            const uint32_t pc = at->first;
            const Pair pair = at->second;
            const bool labelled = m_labels.count(pc) != 0;
            if (!labelled && !fallsIn)
                continue; // only ever run as a delay slot, emitted with its branch
            if (labelled)
                out.push_back(text("L_%04x:", pc));
            const Control control = controlOf(pc, pair.lower, pair.upper);
            fallsIn = false;
            const uint32_t after = (pc + 16) & 0x3FFF;
            if (pair.upper & 0x40000000u)
            {
                emitPair(pc, out);
                emitPair(pc + 8, out);
                out.push_back(text("    pc = 0x%04xu; goto done;", after));
                continue;
            }
            if (control.kind == Control::None)
            {
                emitPair(pc, out);
                if (!m_pairs.count(pc + 8))
                    fail(pc, "falls through to code that was not explored");
                if (const auto next = std::next(at); next != m_pairs.end() && next->first == pc + 8)
                    fallsIn = true;
                else
                    out.push_back(text("    goto L_%04x;", pc + 8));
                continue;
            }
            // a branch: its decision, then its delay slot, then the jump
            out.push_back("{");
            if (control.kind == Control::Branch)
            {
                const Lower f(pair.lower);
                const std::string a = branchVi(f.is & 0xF), b = branchVi(f.it & 0xF);
                const std::string condition = control.op7 == 0x28   ? a + " == " + b
                                              : control.op7 == 0x29 ? a + " != " + b
                                              : control.op7 == 0x2C ? a + " < 0"
                                              : control.op7 == 0x2D ? a + " > 0"
                                              : control.op7 == 0x2E ? a + " <= 0"
                                                                    : a + " >= 0";
                out.push_back("    const bool taken = " + condition + ";");
            }
            else if (control.kind == Control::Register)
                out.push_back("    const uint32_t target = (static_cast<uint32_t>(" + branchVi(control.reg) + ") * 8u) & 0x3FFFu;");
            if (control.link > 0)
                out.push_back(text("    vi[%d] = 0x%x;", control.link, (pc + 16) >> 3));
            emitPair(pc, out);
            emitPair(pc + 8, out);
            if (control.kind == Control::Branch)
            {
                out.push_back(text("    if (taken) goto L_%04x;", control.target));
                out.push_back(text("    goto L_%04x;", after));
            }
            else if (control.kind == Control::Jump)
                out.push_back(text("    goto L_%04x;", control.target));
            else
                out.push_back("    pc = target; goto dispatch;");
            out.push_back("}");
        }
        for (const char *line : {"done:",
                                 "    for (int r = 1; r < 32; ++r) _mm_storeu_ps(state.vf[r], vf[r]);",
                                 "    for (int r = 1; r < 16; ++r) state.vi[r] = vi[r];",
                                 "    _mm_storeu_ps(state.acc, acc);",
                                 "    state.i = ireg; state.q = qh[(qn - 1u) & 7u]; state.p = ph[(pn - 1u) & 7u]; state.clip = cf;",
                                 "    state.pc = pc;",
                                 "    return true;",
                                 "}"})
            out.push_back(line);
        std::string all;
        for (const std::string &line : out)
            all += line + "\n";
        return all;
    }
}

namespace vu1_translate
{
    std::string emit(const std::vector<uint8_t> &code, const std::vector<Lag> &lags, const std::vector<uint32_t> &entries, const std::vector<uint32_t> &calls,
                     const std::string &name)
    {
        return Emitter(code, lags, entries, calls, name).emit();
    }
}
