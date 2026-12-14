#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace covac {
struct Patch {
    std::string owner, code;
    char kind;
};

// Native processors require a private build directory and trusted host code.
struct Project;
struct Options;
std::vector<std::vector<Patch>> run_processors(const Project&, const Options&,
                                               const std::vector<std::filesystem::path>& includes, std::size_t& executed);
} // namespace covac
