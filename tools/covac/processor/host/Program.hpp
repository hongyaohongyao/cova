#pragma once
#include "Compiler.hpp"

namespace covac {
struct Program {
    string main;
    std::vector<string> extra_sources;
};
Program processor_source(const Project&, const Options&);
} // namespace covac
