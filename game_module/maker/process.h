#pragma once
// Running the compiler and the linker, on Windows and on Linux/Android alike.

#include <filesystem>
#include <string>
#include <vector>

namespace process
{
    // Runs `program` with `args` in the current folder and waits for it; what it writes goes to `log`. Its exit code, or -1 when it could not be
    // started (`error` says why). A program started here never outlives this one on Windows.
    int run(const std::filesystem::path &program, const std::vector<std::string> &args, const std::filesystem::path &log, std::string &error);
}
