#pragma once
#include "model/Subject.hpp"

namespace covac {
struct Import {
    Name ns;
    string code;
    Name target;
    bool wildcard;
    size_t before = string::npos; // Next declaration in the original unit.
};
struct Unit {
    string rel; // Relative source path without .cova
    Strings includes;
    vector<Import> imports;
    vector<Import> private_imports;
    Strings implementation_preamble;
    bool ordered = false;
};
inline constexpr const char *named_entry = "processor-units.cxx";
enum class Input { business, generated };
} // namespace covac
