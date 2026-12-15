#pragma once
#include "processor/detail/patch.hpp"
#include <filesystem>
#include <vector>

namespace covac {
using Patch = cova::Emission;
namespace op = cova::patch;
// Native processors require a private build directory and trusted host code.
struct Project;
struct Options;
std::vector<std::vector<Patch>> run_processors(const Project&, const Options&,
                                               const std::vector<std::filesystem::path>& includes, std::size_t& executed);
} // namespace covac
