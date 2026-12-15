#include "Compiler.hpp"
#include <algorithm>

namespace covac {
namespace {
void split(Decl &d, const Decl *owner) {
    for (auto &member : d.members)
        split(member, &d);
    using Placement = Decl::Definition::Kind;
    auto def = std::move(d.definition);
    switch (def.kind) {
    case Placement::none:
        return;
    case Placement::internal:
        d.impl = std::move(d.header);
        d.header.clear();
        return;
    case Placement::constant:
        if (!d.is_inline)
            d.header = "#if defined(__cpp_inline_variables)\ninline\n#endif\n" + d.header;
        return;
    case Placement::global:
        d.impl = std::move(d.header);
        d.header = "extern " + def.declarator;
        return;
    case Placement::callable:
        break;
    }
    // Nested names may also have been introduced by an annotation processor.
    if (owner && def.nested_type != string::npos && d.type.id.single() &&
        std::any_of(owner->members.begin(), owner->members.end(), [&](const Decl &m) {
            return m.name == d.type.id.leaf() &&
                   (record(m.kind) || m.kind == Kind::Enum || m.kind == Kind::Alias || m.kind == Kind::Forward);
        }))
        def.result.insert(def.nested_type, def.scope + "::");
    if (!def.result.empty())
        d.impl = def.trailing ? "auto " : def.result + " ";
    if (!def.scope.empty())
        d.impl += def.scope + "::";
    d.impl += def.declarator;
    if (def.trailing)
        d.impl += " -> " + def.result;
    if (def.body.empty()) {
        d.impl += " = default;";
        return;
    }
    if (!def.initializer.empty())
        d.impl += " " + def.initializer;
    d.impl += " ";
    d.body_offset = d.impl.size();
    d.impl += def.body;
}
} // namespace
void split_definitions(Project &project) {
    for (auto &d : project.decls)
        split(d, nullptr);
}
} // namespace covac
