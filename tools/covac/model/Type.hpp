#pragma once
#include "model/Name.hpp"
#include "processor/model/TypeData.hpp"

namespace covac {
struct Attribute {
    string name, args, origin;
};
struct TypeSpec : cova::TypeData {
    Name id; // Structured name used by the compiler's scoped lookup.
};
struct BaseSpec : TypeSpec {
    string access;
    bool is_virtual = false;
};
struct ParameterSpec {
    string name, default_value;
    TypeSpec type;
};
} // namespace covac
