#pragma once
#include "model/Subject.hpp"

namespace covac {

// Only syntax facts cross this boundary. No CST lookup or output formatting.
enum class FunctionPlacement { Declaration, HeaderBody, Implementation, Local };
inline FunctionPlacement place_function(const Decl &d, bool member, bool body,
                                        bool deduced_result, bool conversion) {
    if (!body && !(d.is_destructor && d.is_pure_virtual))
        return FunctionPlacement::Declaration;
    if (!member && d.is_static)
        return FunctionPlacement::Local;
    if (body && (d.is_inline || d.is_constexpr || d.is_consteval || deduced_result || conversion))
        return FunctionPlacement::HeaderBody;
    return FunctionPlacement::Implementation;
}

inline Decl::Definition::Kind place_variable(const Decl &d, bool external) {
    using Placement = Decl::Definition::Kind;
    if (d.is_static) return Placement::internal;
    if (d.is_constexpr) return Placement::constant;
    if (d.is_inline || external) return Placement::none;
    return Placement::global;
}
} // namespace covac
