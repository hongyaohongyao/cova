#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace covac {
struct Patch {
    std::string owner, code;
    char kind;
};

// Both stages require a private build directory and trusted host code.
struct Project;
struct Options;
struct HostRegistry;
HostRegistry register_host(const Project& host, const Options&,
                           const std::vector<std::filesystem::path>& includes);
std::vector<std::vector<Patch>> run_processors(const Project&, const Options&,
                                               const std::vector<std::filesystem::path>& includes);
} // namespace covac
