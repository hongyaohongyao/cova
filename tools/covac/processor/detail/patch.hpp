#pragma once
#include <string>

namespace cova {
struct Emission {
    // H/P: include/directive, B/A: wrap a CST subject before/after.
    char kind; // I: raw C++ insertion, M: member, D: declaration beside a type, U: new unit
    std::string target, code;
};

namespace patch {
constexpr char Include='H', Directive='P', Begin='B', End='A', Continue='E';
constexpr char Insert='I', Member='M', Declaration='D', Unit='U';
inline bool wraps(char k) { return k == Begin || k == End || k == Continue; }
inline bool syntax(char k) { return wraps(k) || k == Include || k == Directive; }
inline bool valid(char k) {
    return syntax(k) || k == Insert || k == Member || k == Declaration || k == Unit;
}
} // namespace patch
} // namespace cova
