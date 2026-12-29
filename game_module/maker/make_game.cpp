#include "make_game.h"

#include "game_module_number.h"
#include "process.h"
#include "ps2recomp/ps2_recompiler.h"
#include "vu1_translate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    // Raise it when this program makes something different from the same disc: what an older one left half-made is then not taken up.
    constexpr int kMakerVersion = 1;

    using Bytes = std::vector<uint8_t>;

    [[noreturn]] void fail(const std::string &what) { throw std::runtime_error(what); }

    std::string readText(const fs::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            fail("cannot read " + path.string());
        std::ostringstream out;
        out << file.rdbuf();
        return std::move(out).str();
    }

    void writeText(const fs::path &path, std::string_view text)
    {
        // (whole or not at all: a run can be cut short at any moment)
        fs::path part = path;
        part += ".part";
        {
            std::ofstream file(part, std::ios::binary | std::ios::trunc);
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
            file.close();
            if (!file)
                fail("cannot write " + path.string() + ": is the disk full?");
        }
        fs::rename(part, path);
    }

    uint32_t crc32(std::string_view data)
    {
        static const auto table = []()
        {
            std::array<uint32_t, 256> t{};
            for (uint32_t i = 0; i < 256; ++i)
            {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k)
                    c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                t[i] = c;
            }
            return t;
        }();
        uint32_t c = ~0u;
        for (const char byte : data)
            c = table[(c ^ static_cast<uint8_t>(byte)) & 0xFF] ^ (c >> 8);
        return ~c;
    }

    uint64_t mix(uint64_t hash, std::string_view data) // FNV-1a
    {
        for (const char byte : data)
            hash = (hash ^ static_cast<uint8_t>(byte)) * 0x100000001B3ull;
        return (hash ^ data.size()) * 0x100000001B3ull;
    }

    // A config file's lines as words, without what follows a '#'.
    std::vector<std::vector<std::string>> words(const fs::path &path)
    {
        std::vector<std::vector<std::string>> out;
        std::istringstream file(readText(path));
        for (std::string line; std::getline(file, line);)
        {
            std::istringstream parts(line.substr(0, line.find('#')));
            std::vector<std::string> found;
            for (std::string word; parts >> word;)
                found.push_back(word);
            if (!found.empty())
                out.push_back(std::move(found));
        }
        return out;
    }

    uint32_t hex(const std::string &word) { return static_cast<uint32_t>(std::stoul(word, nullptr, 16)); }

    // ---- the executable ----

    uint32_t word(std::string_view elf, size_t offset)
    {
        if (offset + 4 > elf.size())
            fail("the executable is shorter than its own headers say");
        uint32_t value;
        std::memcpy(&value, elf.data() + offset, 4);
        return value;
    }

    // Where the executable's file has the word the game sees at this address.
    size_t fileOffset(std::string_view elf, uint32_t address)
    {
        const uint32_t headers = word(elf, 28), sizes = word(elf, 40), count = word(elf, 44) & 0xFFFF;
        for (uint32_t i = 0; i < count; ++i)
        {
            const size_t at = headers + i * (sizes >> 16);
            if (word(elf, at) == 1 && address >= word(elf, at + 8) && address - word(elf, at + 8) < word(elf, at + 16))
                return word(elf, at + 4) + (address - word(elf, at + 8));
        }
        fail("an address that is not in the executable");
    }

    // ---- the translation's settings ----

    // The release's recompile.toml with this device's files, and the jump tables' entries, which come from the executable: the release's
    // folder only says where each table is and how long.
    std::string settings(const fs::path &config, std::string_view elf)
    {
        std::string out = "[general]\ninput = \"game.elf\"\nghidra_output = \"functions.csv\"\noutput = \"staging\"\n" + readText(config / "recompile.toml") + "\n[jump_tables]\n";
        for (const auto &table : words(config / "jump_tables.txt"))
        {
            out += "[[jump_tables.table]]\naddress = \"0x" + table.at(0) + "\"\nentries = [\n";
            const uint32_t address = hex(table[0]);
            const int count = std::stoi(table.at(1));
            for (int i = 0; i < count; ++i)
            {
                char line[64];
                std::snprintf(line, sizeof(line), "  { index = %d, target = \"0x%08X\" },\n", i, word(elf, fileOffset(elf, address + 4u * static_cast<uint32_t>(i))));
                out += line;
            }
            out += "]\n";
        }
        return out;
    }

    // ---- the generated files, grouped (transformers/tools/sync_generated.py) ----

    bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
    bool startsWith(std::string_view text, std::string_view start) { return text.substr(0, start.size()) == start; }

    // "<name>_0x<address>": where the address is, npos when it is not such a name.
    size_t addressIn(std::string_view name)
    {
        const size_t at = name.rfind("_0x");
        if (at == std::string_view::npos || at == 0 || at + 3 == name.size() || std::isdigit(static_cast<unsigned char>(name[0])))
            return std::string_view::npos;
        for (size_t i = at + 3; i < name.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(name[i])) && !(name[i] >= 'a' && name[i] <= 'f'))
                return std::string_view::npos;
        return at + 3;
    }

    // The functions a file calls, hands on or takes the address of.
    std::set<std::string_view> functionsNamed(std::string_view text)
    {
        std::set<std::string_view> out;
        for (size_t i = 0; i < text.size();)
        {
            if (!nameChar(text[i]))
            {
                ++i;
                continue;
            }
            const size_t begin = i;
            while (i < text.size() && nameChar(text[i]))
                ++i;
            const std::string_view name = text.substr(begin, i - begin);
            if (name.size() < 5 || addressIn(name) == std::string_view::npos)
                continue;
            size_t next = i;
            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next])))
                ++next;
            const bool used = next < text.size() && (text[next] == '(' || text[next] == ')' || text[next] == ',');
            const bool own = startsWith(name, "branch_taken_") || startsWith(name, "leaf_") || startsWith(name, "Ps2CallLeaf_");
            if ((used && !own) || (begin > 0 && text[begin - 1] == '&'))
                out.insert(name);
        }
        return out;
    }

    // A generated file without the headers that name every function: with the ones it names itself instead.
    std::string withOwnDeclarations(const std::string &file, std::string text)
    {
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        for (const std::string_view header : {"#include <ps2_recompiled_functions.h>\n", "#include <ps2_recompiled_stubs.h>\n"})
            for (size_t at; (at = text.find(header)) != std::string::npos;)
                text.erase(at, header.size());
        const std::string_view own = std::string_view(file).substr(0, file.size() - 4);
        std::string declarations;
        for (const std::string_view name : functionsNamed(text))
            if (name != own)
                declarations.append("void ").append(name).append("(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime);\n");
        if (declarations.empty())
            return text;
        constexpr std::string_view runtime = "#include \"ps2_runtime.h\"\n";
        if (const size_t at = text.find(runtime); at != std::string::npos)
            text.insert(at + runtime.size(), declarations);
        else
            text = "#include <cstdint>\nstruct R5900Context;\nclass PS2Runtime;\n" + declarations + text;
        return text;
    }

    // The generated functions in files of 16 KB of the game's code each, one after the other. The names of the files.
    std::vector<std::string> writeBatches(const fs::path &config)
    {
        std::set<std::string> hot;
        for (const auto &line : words(config / "scratchpad_hot.txt"))
            hot.insert(line[0]);
        std::map<uint32_t, std::vector<std::string>> batches;
        for (const auto &entry : fs::directory_iterator("staging"))
        {
            const std::string file = entry.path().filename().string();
            if (file.size() < 5 || file.compare(file.size() - 4, 4, ".cpp") != 0)
                continue;
            const std::string_view name = std::string_view(file).substr(0, file.size() - 4);
            if (const size_t at = addressIn(name); at != std::string_view::npos)
                batches[hex(std::string(name.substr(at))) >> 14].push_back(file);
        }
        std::vector<std::string> out;
        for (auto &[bucket, files] : batches)
        {
            std::sort(files.begin(), files.end());
            std::string text;
            for (const std::string &file : files)
            {
                const bool often = hot.count(file.substr(0, file.rfind("_0x"))) != 0;
                if (often)
                    text += "#include \"scratchpad_hot_begin.inc\"\n";
                text += withOwnDeclarations(file, readText(fs::path("staging") / file));
                if (often)
                    text += "\n#include \"scratchpad_hot_end.inc\"\n";
            }
            char name[32];
            std::snprintf(name, sizeof(name), "batch_%08x", bucket << 14);
            writeText(std::string(name) + ".cpp", text);
            out.push_back(name);
        }
        if (out.empty())
            fail("the translation left no functions");
        return out;
    }

    // Which function is at each address: the generated table's one constructor of 150,000 lines as a list and a loop.
    void writeFunctionTable()
    {
        const std::string text = readText("staging/register_functions.cpp");
        const auto number = [&](const char *name)
        {
            const size_t at = text.find(std::string("g_ps2RecompiledFunctionTable") + name + " = ");
            if (at == std::string::npos)
                fail("the generated function table is not the kind this program knows");
            const size_t from = text.find("= ", at) + 2;
            return text.substr(from, text.find(';', from) - from);
        };
        std::vector<std::pair<std::string_view, std::string_view>> places;
        std::map<std::string_view, size_t> functions;
        const std::string_view all = text, mark = "g_ps2RecompiledFunctionTable[";
        for (size_t at = all.find("namespace {"); (at = all.find(mark, at)) != std::string_view::npos;)
        {
            at += mark.size();
            const size_t close = all.find("] = ", at), end = all.find(';', at);
            if (close == std::string_view::npos || end == std::string_view::npos || end < close)
                fail("a line of the generated function table that this program does not know");
            const std::string_view name = all.substr(close + 4, end - close - 4);
            places.emplace_back(all.substr(at, close - at), name);
            functions.emplace(name, 0);
            at = end;
        }
        if (places.empty())
            fail("the generated function table is empty");
        const std::string slots = number("SlotCount");
        std::string out = "#include \"ps2_runtime.h\"\nconst uint32_t g_ps2RecompiledFunctionTableBase = " + number("Base") + ";\nconst uint32_t g_ps2RecompiledFunctionTableEnd = " +
                          number("End") + ";\nconst uint32_t g_ps2RecompiledFunctionTableSlotCount = " + slots + ";\nPS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[" + slots + "];\n";
        size_t index = 0;
        for (auto &[name, at] : functions)
        {
            at = index++;
            out.append("void ").append(name).append("(uint8_t *, R5900Context *, PS2Runtime *);\n");
        }
        out += "static const TfGuestFunction kFunctions[] = {\n";
        for (const auto &[name, at] : functions)
            out.append(name).append(",\n");
        out += "};\nstatic const uint32_t kPlaces[][2] = {\n";
        for (const auto &[slot, name] : places)
            out.append("{").append(slot).append("u,").append(std::to_string(functions[name])).append("u},\n");
        out += "};\nvoid tfFillFunctionTable()\n{\n    for (const auto &place : kPlaces)\n        g_ps2RecompiledFunctionTable[place[0]] = kFunctions[place[1]];\n}\n";
        writeText("game_functions.cpp", out);
    }

    // The grass's VU1 program (tools/make_vu1_grass.py): its microcode is in pieces in the executable.
    void writeGrass(const fs::path &config, std::string_view elf)
    {
        Bytes code(16384);
        std::vector<vu1_translate::Lag> lags;
        std::vector<uint32_t> entries, calls;
        uint32_t expected = 0;
        for (const auto &line : words(config / "grass.txt"))
        {
            if (line[0] == "piece")
            {
                const size_t to = hex(line.at(1)), from = hex(line.at(2)), size = std::stoul(line.at(3));
                if (from + size > elf.size() || to + size > code.size())
                    fail("the grass's microcode is not where it should be");
                std::memcpy(code.data() + to, elf.data() + from, size);
            }
            else if (line[0] == "lag")
                lags.push_back({hex(line.at(1)), line.at(2), std::stoi(line.at(3))});
            else if (line[0] == "entry")
                entries.push_back(hex(line.at(1)));
            else if (line[0] == "call")
                calls.push_back(hex(line.at(1)));
            else if (line[0] == "crc32")
                expected = hex(line.at(1));
        }
        if (crc32({reinterpret_cast<const char *>(code.data()), code.size()}) != expected)
            fail("the grass's microcode is not the one expected");
        writeText("vu1_grass47dd.inc", vu1_translate::emit(code, lags, entries, calls, "runGrass47dd"));
    }

    // ---- compiling ----

    void addWords(std::vector<std::string> &args, const std::string &text)
    {
        std::istringstream parts(text);
        for (std::string part; parts >> part;)
            args.push_back(part);
    }

    std::vector<std::string> compileFlags(const make_game::Options &options)
    {
        std::vector<std::string> flags;
        if (options.target == make_game::Target::Windows)
            flags = {"--target=x86_64-pc-windows-msvc", "-msse4.1", "-mno-stack-arg-probe"};
        else
            flags = {"--target=aarch64-linux-android33", "-fPIC", "-march=armv8.2-a+crypto", "-DUSE_SSE2NEON", "-DSSE2NEON_PRECISE_MINMAX=1", "-funwind-tables", "-fvisibility=hidden"};
        for (const char *flag : {"-O2", "-std=c++20", "-fno-math-errno", "-ffp-contract=off", "-fno-strict-aliasing", "-fwrapv", "-fsigned-char", "-fno-stack-protector",
                                 "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-nostdinc++", "-nostdlibinc", "-w", "-DPS2X_GAME_MODULE_CODE=1",
                                 "-DPS2X_MEMORY_SCRATCHPAD_OUTLINE=1", "-I", "include", "-I", "."})
            flags.push_back(flag);
        flags.push_back("-resource-dir");
        flags.push_back(options.resource.generic_string());
        return flags;
    }

    size_t freeMemory() // bytes; 0: unknown
    {
#if defined(__linux__)
        std::ifstream file("/proc/meminfo");
        for (std::string line; std::getline(file, line);)
            if (startsWith(line, "MemAvailable:"))
                return static_cast<size_t>(std::stoull(line.substr(13))) * 1024;
#endif
        return 0;
    }

    int jobsFor(const make_game::Options &options)
    {
        int jobs = options.jobs > 0 ? options.jobs : static_cast<int>(std::thread::hardware_concurrency());
        if (options.jobs <= 0)
        {
            if (options.target == make_game::Target::Windows && jobs > 4)
                jobs -= 1; // (the computer stays usable)
            if (const size_t memory = freeMemory())
                jobs = std::min(jobs, static_cast<int>(memory / (300ull << 20)));
#if defined(__ANDROID__)
            jobs = std::min(jobs, 8); // (the system ends an app's programs past 32 of all apps together)
#endif
        }
        return std::clamp(jobs, 1, 64);
    }

    std::string tail(const fs::path &log)
    {
        std::error_code ec;
        if (!fs::exists(log, ec))
            return "";
        const std::string text = readText(log);
        return text.substr(0, std::min<size_t>(text.size(), 1200));
    }

    void compileAll(const make_game::Options &options, std::vector<std::string> names, const make_game::Progress &progress)
    {
        const std::vector<std::string> flags = compileFlags(options);
        const auto clang = [&](std::vector<std::string> more, const std::string &log, int tries = 1)
        {
            std::vector<std::string> args;
            addWords(args, options.clangFirst);
            args.push_back("--driver-mode=g++");
            args.insert(args.end(), flags.begin(), flags.end());
            args.insert(args.end(), more.begin(), more.end());
            std::string error;
            int code = process::run(options.clang, args, log, error);
            while (code == 128 + 9 && --tries > 0) // (SIGKILL: not its own doing)
                code = process::run(options.clang, args, log, error);
            if (code != 0)
                fail(code < 0 ? error : "the compiler ended with " + std::to_string(code) + ": " + tail(log));
        };
        if (!fs::exists("headers.pch"))
        {
            clang({"-Xclang", "-emit-pch", "-x", "c++-header", "-o", "headers.pch.part", "-c", "include/ps2_register_cache.h"}, "headers.log");
            fs::rename("headers.pch.part", "headers.pch");
        }
        const int total = static_cast<int>(names.size());
        std::vector<std::string> left;
        for (const std::string &name : names)
            if (!fs::exists(name + ".o"))
                left.push_back(name);
        // (the longest first, so that no processor waits for one at the end)
        std::sort(left.begin(), left.end(), [](const std::string &a, const std::string &b) { return fs::file_size(a + ".cpp") > fs::file_size(b + ".cpp"); });
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        int done = total - static_cast<int>(left.size());
        std::mutex lock;
        std::string failure;
        progress("compile", done, total);
        const auto work = [&]()
        {
            for (size_t i; !stop && (i = next++) < left.size();)
            {
                const std::string &name = left[i];
                try
                {
                    // (a phone short of memory ends a compiler now and then: that file again)
                    clang({"-Xclang", "-include-pch", "-Xclang", "headers.pch", "-o", name + ".o.part", "-c", name + ".cpp"}, name + ".log", 3);
                    fs::rename(name + ".o.part", name + ".o");
                    std::error_code ec;
                    fs::remove(name + ".log", ec);
                    std::lock_guard guard(lock);
                    progress("compile", ++done, total);
                }
                catch (const std::exception &e)
                {
                    std::lock_guard guard(lock);
                    if (failure.empty())
                        failure = name + ": " + e.what();
                    stop = true;
                }
            }
        };
        std::vector<std::thread> threads;
        for (int i = 0, jobs = jobsFor(options); i < jobs; ++i)
            threads.emplace_back(work);
        for (std::thread &thread : threads)
            thread.join();
        if (!failure.empty())
            fail(failure);
    }

    void link(const make_game::Options &options, const std::vector<std::string> &names, const std::string &output)
    {
        std::string list;
        for (const std::string &name : names)
            list += name + ".o\n";
        writeText("objects.txt", list);
        std::vector<std::string> args;
        addWords(args, options.lldFirst);
        if (options.target == make_game::Target::Windows)
            args.insert(args.end(), {"/dll", "/nologo", "/nodefaultlib", "/entry:_DllMainCRTStartup", "/noimplib", "/Brepro", "/out:" + output});
        else
            args.insert(args.end(), {"-shared", "-soname=" + output, "-z", "max-page-size=16384", "--gc-sections", "--eh-frame-hdr", "--no-undefined", "--build-id=none", "-o", output});
        args.push_back("@objects.txt");
        std::string error;
        const int code = process::run(options.lld, args, "link.log", error);
        if (code != 0)
            fail(code < 0 ? error : "the linker ended with " + std::to_string(code) + ": " + tail("link.log"));
    }

    // What the recompiler prints goes to a file while this is alive.
    struct Quiet
    {
        std::ofstream file{"translate.log"};
        std::streambuf *out = std::cout.rdbuf(file.rdbuf()), *err = std::cerr.rdbuf(file.rdbuf());
        ~Quiet()
        {
            std::cout.rdbuf(out);
            std::cerr.rdbuf(err);
        }
    };

    void copyFolder(const fs::path &from, const fs::path &to)
    {
        fs::create_directories(to);
        fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    }

    void make(make_game::Options options, const make_game::Progress &progress)
    {
        for (fs::path *path : {&options.elf, &options.config, &options.support, &options.out, &options.clang, &options.lld, &options.resource})
            *path = fs::absolute(*path);
        const std::string elf = readText(options.elf);
        uint32_t size = 0, crc = 0;
        for (const auto &line : words(options.config / "release.txt"))
        {
            if (line[0] == "elf_size")
                size = static_cast<uint32_t>(std::stoul(line.at(1)));
            else if (line[0] == "elf_crc32")
                crc = hex(line.at(1));
        }
        if (elf.size() != size || crc32(elf) != crc)
            fail("the game's executable is not the one this program knows (another release, or a modified disc)");

        // What everything here is made from: a run that was cut short goes on only when nothing of it has changed.
        uint64_t hash = mix(0xCBF29CE484222325ull, elf);
        std::set<fs::path> inputs;
        for (const fs::path &folder : {options.config, options.support})
            for (const auto &entry : fs::recursive_directory_iterator(folder))
                if (entry.is_regular_file())
                    inputs.insert(entry.path());
        for (const fs::path &path : inputs)
            hash = mix(hash, readText(path));
        const std::string target = options.target == make_game::Target::Windows ? "windows" : "android";
        for (const std::string &flag : compileFlags(options))
            if (flag != options.resource.generic_string())
                hash = mix(hash, flag);
        char stamp[80];
        std::snprintf(stamp, sizeof(stamp), "%d %s %016llx", kMakerVersion, target.c_str(), static_cast<unsigned long long>(hash));

        const fs::path work = options.out / "making";
        const auto made = [&](const char *step) { return fs::exists(work / step) && readText(work / step) == stamp; };
        if (!made("started.txt"))
        {
            std::error_code ec;
            fs::remove_all(work, ec);
            fs::create_directories(work);
            writeText(work / "started.txt", stamp);
        }
        fs::current_path(work);

        std::vector<std::string> names;
        if (!made("prepared.txt"))
        {
            progress("translate", 0, 1);
            fs::remove_all("staging");
            writeText("game.elf", elf);
            writeText("functions.csv", readText(options.config / "functions.csv"));
            writeText("recompile.toml", settings(options.config, elf));
            {
                Quiet quiet;
                ps2recomp::PS2Recompiler recompiler("recompile.toml");
                if (!recompiler.initialize() || !recompiler.recompile())
                    fail("the game's code could not be translated (translate.log)");
                recompiler.generateOutput();
            }
            progress("prepare", 0, 1);
            names = writeBatches(options.config);
            writeFunctionTable();
            writeGrass(options.config, elf);
            copyFolder(options.support / "include", "include");
            for (const char *own : {"grass", "module"})
            {
                writeText(std::string(own) + ".cpp", readText(options.support / (std::string(own) + ".cpp")));
                names.push_back(own);
            }
            names.push_back("game_functions");
            std::string list;
            for (const std::string &name : names)
                list += name + "\n";
            writeText("names.txt", list);
            writeText("prepared.txt", stamp);
            fs::remove_all("staging");
        }
        names.clear();
        for (const auto &line : words("names.txt"))
            names.push_back(line[0]);

        compileAll(options, names, progress);
        progress("link", 0, 1);
        const std::string output = options.target == make_game::Target::Windows ? "game.dll" : "libgame.so";
        link(options, names, output);

        // The note last: with it, the module is whole.
        std::error_code ec;
        fs::remove(options.out / "code.txt", ec);
        fs::rename(output, options.out / output);
        fs::permissions(options.out / output, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, options.target == make_game::Target::Android ? fs::perm_options::remove : fs::perm_options::add, ec);
        writeText(options.out / "code.txt", "api " + std::to_string(kTfGameModuleApi) + "\nmade_from " + stamp + "\n");
        if (!options.keep)
        {
            fs::current_path(options.out);
            fs::remove_all(work, ec);
        }
        progress("done", 1, 1);
    }

    // One of the module's own files alone: what a machine without the disc can say about the compiler.
    void tryCompiler(make_game::Options options, const make_game::Progress &progress)
    {
        for (fs::path *path : {&options.support, &options.out, &options.clang, &options.resource})
            *path = fs::absolute(*path);
        const fs::path work = options.out / "trying";
        std::error_code ec;
        fs::remove_all(work, ec);
        fs::create_directories(work);
        fs::current_path(work);
        copyFolder(options.support / "include", "include");
        writeText("module.cpp", readText(options.support / "module.cpp"));
        compileAll(options, {"module"}, progress);
        fs::current_path(options.out);
        fs::remove_all(work, ec);
    }
}

namespace make_game
{
    bool run(const Options &options, const Progress &progress, std::string &error)
    {
        try
        {
            options.justTry ? tryCompiler(options, progress) : make(options, progress);
            return true;
        }
        catch (const std::exception &e)
        {
            error = e.what();
            return false;
        }
    }
}
