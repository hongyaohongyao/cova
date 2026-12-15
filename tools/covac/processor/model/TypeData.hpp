#pragma once
#include <string>
#include <utility>
#include <vector>

namespace cova {
struct PointerQualifier {
    bool isConst = false;
    bool isVolatile = false;

    PointerQualifier() = default;
    PointerQualifier(bool c, bool v) : isConst(c), isVolatile(v) {}
};

// The compiler adds a segmented name, the host adds links into its snapshot.
// Pointer qualifiers are ordered from innermost to outermost.
struct TypeData : PointerQualifier {
    std::string spelling, name, qualified;
    std::vector<PointerQualifier> pointers;
    std::vector<std::string> arrayDimensions;
    bool isLValueReference = false;
    bool isRValueReference = false;
    bool isPartial = false;

    bool isPointer() const noexcept { return !pointers.empty(); }
    bool isReference() const noexcept { return isLValueReference || isRValueReference; }
    TypeData() = default;
    TypeData(std::string source, std::string shortName, std::string target)
        : spelling(std::move(source)), name(std::move(shortName)), qualified(std::move(target)) {}
};
} // namespace cova
