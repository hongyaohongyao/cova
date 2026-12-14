#include "project.hpp"
#include <functional>

namespace covac {
Name Project::import_target(const Import &u) const {
    if (u.target.global || u.target.empty())
        return u.target;
    for (auto ns = u.ns; !ns.empty(); ns = ns.parent())
        if (namespaces.contains(ns.child(u.target.parts.front()).key()))
            return ns.append(u.target);
    return u.target;
}

string Project::lookup_symbol(const Name &id, const Decl &scope,
                              const std::map<string, size_t> &symbols) const {
    if (id.empty())
        return {};
    if (id.global)
        return symbols.contains(id.key()) ? id.key() : string{};
    const auto &imports = units.at(scope.unit).imports;
    for (auto ns = scope.ns;; ns = ns.parent()) {
        std::set<string> candidates;
        auto consider = [&](const Name &n) {
            auto key = n.key();
            if (symbols.contains(key))
                candidates.insert(key);
        };
        consider(ns.append(id));
        bool imported = false;
        for (const auto &u : imports) {
            if (u.wildcard || u.ns != ns || u.target.empty() || u.target.leaf() != id.parts.front())
                continue;
            auto target = import_target(u);
            target.parts.insert(target.parts.end(), id.parts.begin() + 1, id.parts.end());
            imported = true;
            candidates.insert(target.key());
        }
        if (!imported)
            for (const auto &u : imports) {
                if (!u.wildcard || !u.ns.encloses(scope.ns))
                    continue;
                auto target = import_target(u);
                auto common = u.ns;
                while (!common.encloses(target))
                    common = common.parent();
                if (common == ns)
                    consider(target.append(id));
            }
        if (candidates.size() > 1) {
            string message = "ambiguous type " + id.key() + ", candidates:";
            for (const auto &q : candidates)
                message += " " + q;
            error(scope.origin(), message);
        }
        if (!candidates.empty()) {
            const auto &q = *candidates.begin();
            return symbols.contains(q) ? q : string{};
        }
        if (ns.empty() || (!id.single() && namespaces.contains(ns.child(id.parts.front()).key())))
            break;
    }
    return {};
}
void Project::resolve_types() {
    auto resolve = [&](TypeSpec &ref, const Decl &scope) {
        ref.qualified.clear();
        auto key = lookup_type(ref.id, scope);
        std::set<string> aliases;
        while (!key.empty()) {
            const auto &type = decls.at(named.at(key));
            if (record(type.kind)) {
                ref.qualified = key;
                ref.name = type.name;
                break;
            }
            if (type.kind != Kind::Alias)
                break;
            if (!aliases.insert(key).second)
                error(scope.origin(), "cyclic type alias " + key);
            const auto target = type.alias_target;
            if (target.empty())
                ref.is_partial = true;
            key = lookup_type(target, type);
        }
    };
    for (auto &d : decls) {
        for (auto &base : d.bases)
            resolve(base, d);
        // A class-local alias can shadow a Cova record in the surrounding
        // namespace. Keep its written form without linking to that record.
        std::set<string> local_aliases;
        for (const auto &m : d.members)
            if (m.kind == Kind::Alias || record(m.kind) || m.kind == Kind::Enum)
                local_aliases.insert(m.name);
        auto resolve_node = [&](Decl &node) {
            auto bind = [&](TypeSpec &type) {
                if (type.id.single() && local_aliases.count(type.id.leaf())) {
                    type.is_partial = true;
                    type.qualified.clear();
                } else
                    resolve(type, node);
            };
            bind(node.type);
            for (auto &param : node.parameters)
                bind(param.type);
        };
        if (d.kind == Kind::Function)
            resolve_node(d);
        for (auto &m : d.members)
            if (m.kind == Kind::Method || m.kind == Kind::Field)
                resolve_node(m);
    }

    // Reject cycles before handing the graph to processors that may walk it.
    // A shared virtual or non-virtual ancestor in a diamond is valid.
    vector<unsigned char> state(decls.size());
    Strings path;
    std::function<void(size_t)> visit = [&](size_t i) {
        if (state[i] == 2)
            return;
        const auto &d = decls[i];
        if (state[i] == 1) {
            string chain;
            for (const auto &k : path)
                chain += k + " -> ";
            error(d.origin(), "inheritance cycle: " + chain + d.key());
        }
        state[i] = 1;
        path.push_back(d.key());
        for (const auto &b : d.bases)
            if (!b.qualified.empty())
                visit(named.at(b.qualified));
        path.pop_back();
        state[i] = 2;
    };
    for (size_t i = 0; i < decls.size(); ++i)
        if (!decls[i].bases.empty())
            visit(i);
}
void Project::index_types(size_t first, Input input) {
    for (size_t i = first; i < decls.size(); ++i) {
        const auto &d = decls[i];
        for (auto ns = d.ns; !ns.empty(); ns = ns.parent())
            namespaces.insert(ns.key());
        if (!type_symbol(d.kind))
            continue;
        auto [iter, ok] = named.emplace(d.key(), i);
        if (!ok && units[d.unit].ordered && decls[iter->second].unit == d.unit)
            continue;
        if (!ok) {
            const char *message = input == Input::host ? "duplicate host type " : "duplicate type ";
            error(d.origin(), message + d.key() + " (first defined at " + decls[iter->second].origin() + ")");
        }
    }
}
} // namespace covac
