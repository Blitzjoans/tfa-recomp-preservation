// The port's own menus in the game's language: menu_text.h has the long form.

#include "menu_text.h"

#include "language.h"
#include "phone.h"

#include "imgui.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace menu_text
{
    namespace
    {
        struct Word
        {
            const char *in[5]; // (by the console's number less one: English, French, Spanish, German, Italian)
        };
        const Word kWords[] = {
#include "menu_words.inc"
        };

        // (phone.h) On a phone the texts that tell of "this PC" tell of "this phone": the table's own words with that changed.
        const Word *forPhone(const Word &w)
        {
            static const std::pair<const char *, const char *> kChanges[5][8] = {
                {{"this PC", "this phone"}, {"your PC", "your phone"}, {"the PC's", "the phone's"}, {"the PC is", "the phone is"}, {"of the PC.", "of the phone."}, {"PC version", "phone version"}},
                {{"ce PC", "ce téléphone"}, {"votre PC", "votre téléphone"}, {"du PC", "du téléphone"}, {"le PC", "le téléphone"}, {"version PC", "version téléphone"}},
                {{"este PC", "este móvil"}, {"tu PC", "tu móvil"}, {"del PC", "del móvil"}, {"el PC", "el móvil"}, {"versión de PC", "versión de móvil"}},
                {{"diesem PC", "diesem Handy"}, {"deines PCs", "deines Handys"}, {"des PCs", "des Handys"}, {"deinen PC", "dein Handy"}, {"der PC", "das Handy"}, {"PC-Version", "Handy-Version"}, {"diesen PC", "dieses Handy"}},
                {{"questo PC", "questo telefono"}, {"tuo PC", "tuo telefono"}, {"del PC", "del telefono"}, {"dal PC", "dal telefono"}, {"il PC", "il telefono"}, {"versione PC", "versione per telefono"}}};
            static std::deque<std::string> texts; // (never moved: the words point into it)
            static std::deque<Word> words;
            Word made = w;
            bool changed = false;
            for (int l = 0; l < 5; ++l)
            {
                std::string text = w.in[l];
                const std::string before = text;
                for (const auto &[from, to] : kChanges[l])
                    for (size_t at = from ? text.find(from) : std::string::npos; at != std::string::npos; at = text.find(from, at + std::strlen(to)))
                        text.replace(at, std::strlen(from), to);
                if (text == before)
                    continue;
                texts.push_back(std::move(text));
                made.in[l] = texts.back().c_str();
                changed = true;
            }
            if (!changed)
                return &w;
            words.push_back(made);
            return &words.back();
        }

        const Word *find(std::string_view text)
        {
            static const auto map = []
            {
                std::unordered_map<std::string_view, const Word *> m;
                m.reserve(std::size(kWords));
                for (const Word &w : kWords)
                    m.emplace(w.in[0], phone::on() ? forPhone(w) : &w);
                return m;
            }();
            const auto it = map.find(text);
            return it != map.end() ? it->second : nullptr;
        }

        void missing(const char *text)
        {
            static const bool wanted = [] { const char *e = std::getenv("TF_MENU_TEXT_MISSING"); return e && *e == '1'; }();
            if (!wanted)
                return;
            static std::mutex mutex;
            static std::unordered_set<std::string> said;
            std::lock_guard<std::mutex> lock(mutex);
            if (said.insert(text).second)
                std::fprintf(stderr, "[menu text] no translation: %s\n", text);
        }
    }

    const char *t(const char *text)
    {
        if (!text || !*text)
            return text;
        const uint32_t l = language::current();
        const Word *w = l <= 5u && (l >= 2u || (l == 1u && phone::on())) ? find(text) : nullptr;
        if (w)
            return w->in[l - 1u];
        if (l >= 2u)
            missing(text);
        return text;
    }

    namespace
    {
        std::string put(const char *pattern, const std::vector<std::string> &parts)
        {
            std::string out;
            for (const char *p = pattern; *p; ++p)
            {
                if (p[0] == '{' && p[1] >= '0' && p[1] <= '9' && p[2] == '}' && static_cast<size_t>(p[1] - '0') < parts.size())
                {
                    out += parts[static_cast<size_t>(p[1] - '0')];
                    p += 2;
                }
                else
                    out += *p;
            }
            return out;
        }

        bool digit(char c) { return c >= '0' && c <= '9'; }

        // `text` in language `l` (2..5) from the table's texts, or false.
        bool compose(const std::string &text, uint32_t l, std::string &out, int depth = 0)
        {
            if (const Word *w = find(text))
            {
                out = w->in[l - 1u];
                return true;
            }
            if (depth > 6)
                return false;
            // the numbers out ("1,707" and "3.1" are one)
            std::string pattern;
            std::vector<std::string> numbers;
            for (size_t i = 0; i < text.size();)
            {
                if (!digit(text[i]) || numbers.size() == 10u)
                {
                    pattern += text[i++];
                    continue;
                }
                size_t end = i;
                while (end < text.size() && (digit(text[end]) || ((text[end] == '.' || text[end] == ',') && end + 1u < text.size() && digit(text[end + 1u]))))
                    ++end;
                pattern += "{" + std::to_string(numbers.size()) + "}";
                numbers.push_back(text.substr(i, end - i));
                i = end;
            }
            if (!numbers.empty())
                if (const Word *w = find(pattern))
                {
                    out = put(w->in[l - 1u], numbers);
                    return true;
                }
            std::string first, rest;
            // "Match screen (16:10)"
            if (const size_t at = text.find(" ("); !text.empty() && text.back() == ')' && at != std::string::npos && at > 0u &&
                                                   compose(text.substr(0, at), l, first, depth + 1))
            {
                const std::string inside = text.substr(at + 2u, text.size() - at - 3u);
                out = first + " (" + (compose(inside, l, rest, depth + 1) ? rest : inside) + ")";
                return true;
            }
            // one sentence after another, or what is said of something (": ")
            for (const char *mark : {". ", ": "})
                for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + 1u))
                {
                    const bool stop = mark[0] == '.';
                    if (!compose(text.substr(0, at + (stop ? 1u : 0u)), l, first, depth + 1))
                        continue;
                    const std::string after = text.substr(at + 2u);
                    out = first + (stop ? " " : l == 2u ? " : " : ": ") + (compose(after, l, rest, depth + 1) ? rest : after);
                    return true;
                }
            return false;
        }
    }

    std::string t(const std::string &text)
    {
        const uint32_t l = text.empty() ? 1u : language::current();
        if (l == 1u && phone::on() && !text.empty())
        {
            const Word *w = find(text);
            return w ? w->in[0] : text;
        }
        if (l < 2u || l > 5u)
            return text;
        if (const Word *w = find(text))
            return w->in[l - 1u];
        static std::mutex mutex;
        static std::unordered_map<std::string, std::string> made; // (asked every picture; emptied when the numbers have filled it)
        static uint32_t madeIn = 0u;
        std::lock_guard<std::mutex> lock(mutex);
        if (madeIn != l || made.size() > 600u)
        {
            made.clear();
            madeIn = l;
        }
        const auto [it, isNew] = made.try_emplace(text, text);
        if (isNew && !compose(text, l, it->second))
        {
            it->second = text;
            missing(text.c_str());
        }
        return it->second;
    }

    std::string fill(const char *pattern, std::initializer_list<std::string> parts)
    {
        return put(t(pattern), std::vector<std::string>(parts));
    }

    const std::string &inGameFont(const std::string &text)
    {
        static std::mutex mutex;
        static std::unordered_map<std::string, std::string> made; // (by the text shown: its places in memory do not move)
        std::string shown;
        for (size_t space = text.rfind(' '); !find(text) && space != std::string::npos && space > 0u; space = text.rfind(' ', space - 1u))
            if (find(std::string_view(text).substr(0, space)))
            {
                shown = t(text.substr(0, space)) + " " + t(text.substr(space + 1u));
                break;
            }
        if (shown.empty())
            shown = t(text);
        std::lock_guard<std::mutex> lock(mutex);
        const auto [it, isNew] = made.try_emplace(shown);
        if (isNew)
            for (const unsigned char *p = reinterpret_cast<const unsigned char *>(shown.c_str()); *p; ++p)
            {
                if (*p < 0x80u)
                    it->second += static_cast<char>(*p);
                else if ((*p == 0xC2u || *p == 0xC3u) && p[1])
                {
                    it->second += static_cast<char>((*p == 0xC3u ? 0xC0u : 0x80u) | (p[1] & 0x3Fu));
                    ++p;
                }
                else // (nothing past Latin-1 in the game's font)
                {
                    it->second += '?';
                    while ((p[1] & 0xC0u) == 0x80u)
                        ++p;
                }
            }
        return it->second;
    }
}

namespace say
{
    namespace
    {
        std::string made(const char *format, va_list list)
        {
            const char *shown = menu_text::t(format);
            va_list again;
            va_copy(again, list);
            const int size = std::vsnprintf(nullptr, 0, shown, again);
            va_end(again);
            std::string out(size > 0 ? static_cast<size_t>(size) : 0u, '\0');
            if (size > 0)
                std::vsnprintf(out.data(), out.size() + 1u, shown, list);
            return std::strcmp(format, "%s") == 0 ? menu_text::t(out) : out;
        }
    }

#define SAY(name) \
    va_list list; \
    va_start(list, format); \
    const std::string name = made(format, list); \
    va_end(list)

    void text(const char *format, ...)
    {
        SAY(s);
        ImGui::TextUnformatted(s.c_str());
    }
    void disabled(const char *format, ...)
    {
        SAY(s);
        ImGui::TextDisabled("%s", s.c_str());
    }
    void wrapped(const char *format, ...)
    {
        SAY(s);
        ImGui::TextWrapped("%s", s.c_str());
    }
    void coloured(const ImVec4 &colour, const char *format, ...)
    {
        SAY(s);
        ImGui::TextColored(colour, "%s", s.c_str());
    }
#undef SAY
    void plain(const char *text) { ImGui::TextUnformatted(menu_text::t(text)); }
}
