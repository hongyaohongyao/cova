#pragma once
#include "processor/detail/patch.hpp"
#include <filesystem>
#include <vector>

namespace covac {
using Patch = cova::Emission;
namespace op = cova::patch;
struct Project;
struct Options;
std::vector<std::vector<Patch>> run_processors(Project&, const Options&,
                                               std::size_t& executed);
} // namespace covac
