#include "Compiler.hpp"
#include <algorithm>

namespace covac {
namespace {
void split(Decl &d, const Decl *owner) {
    for (auto &member : d.members)
        split(member, &d);
    auto &def = d.definition;
    // Nested names may also have been introduced by an annotation processor.
    if (owner && def.nested_type != string::npos && d.type.id.single() &&
        std::any_of(owner->members.begin(), owner->members.end(), [&](const Decl &m) {
            return m.name == d.type.id.leaf() &&
                   (record(m.kind) || m.kind == Kind::Enum || m.kind == Kind::Alias || m.kind == Kind::Forward);
        }))
        def.qualify_result = true;
}
} // namespace
void split_definitions(Project &project) {
    for (auto &d : project.decls)
        split(d, nullptr);
}
} // namespace covac
