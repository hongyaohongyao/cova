#include "project.hpp"
#include <functional>

namespace covac {
namespace {
bool inside(const string& ns, const string& enclosing) {
    return enclosing.empty() || ns == enclosing || ns.starts_with(enclosing + "::");
}

// Follow simple "using A = ns::T" and "typedef ns::T A" aliases only.
// A template instantiation, pointer, decltype, etc. is not the named record.
string alias_target(const Decl& alias) {
    return alias.alias_target;
}
} // namespace

// A relative import is looked up where it was written, even when used
// by a class in a nested namespace.
string Project::import_target(const Import& u) const {
    if (u.target.starts_with("::")) return u.target.substr(2);
    const auto first = u.target.substr(0, u.target.find("::"));
    for (auto ns = u.ns; !ns.empty(); ns = parent_scope(ns)) {
        if (namespaces.count(qualify(ns, first))) return qualify(ns, u.target);
    }
    return u.target;
}

string Project::lookup_symbol(const string& id, const Decl& scope,
                              const std::map<string, size_t>& symbols) const {
    if (id.empty()) return {};
    if (id.starts_with("::")) return symbols.count(id.substr(2)) ? id.substr(2) : "";
    const auto& imports = units.at(scope.unit).imports;
    const auto sep = id.find("::");
    const auto first = id.substr(0, sep);
    for (auto ns = scope.ns;; ns = parent_scope(ns)) {
        std::set<string> candidates;
        const auto key = qualify(ns, id);
        if (symbols.count(key)) candidates.insert(key);
        bool explicit_import = false;
        for (const auto& u : imports) {
            if (u.ns != ns || u.wildcard || !u.target.ends_with("::" + id)) continue;
            // An explicit using of a native type hides an outer Cova homonym.
            explicit_import = true;
            candidates.insert(import_target(u));
        }
        // A using-directive contributes at the nearest common namespace.
        // Only consider directives visible from the declaration's own unit.
        if (!explicit_import) {
            for (const auto& u : imports) {
                if (!u.wildcard || !inside(scope.ns, u.ns)) continue;
                const auto target = import_target(u);
                auto common = u.ns;
                while (!inside(target, common)) common = parent_scope(common);
                if (common != ns) continue;
                auto q = qualify(target, id);
                if (symbols.count(q)) candidates.insert(q);
            }
        }
        if (candidates.size() > 1) {
            string message = "ambiguous type " + id + ", candidates:";
            for (const auto& q : candidates) message += " " + q;
            error(scope.origin(), message);
        }
        if (!candidates.empty()) {
            const auto& q = *candidates.begin();
            return symbols.count(q) ? q : "";
        }
        if (ns.empty() || (sep != string::npos && namespaces.count(qualify(ns, first)))) break;
    }
    return {};
}

void Project::resolve_types() {
    auto resolve = [&](TypeSpec& ref, const Decl& scope) {
        ref.qualified.clear();
        auto key = lookup_type(ref.id, scope);
        std::set<string> aliases;
        while (!key.empty()) {
            const auto& type = decls.at(named.at(key));
            if (record(type.kind)) {
                ref.qualified = key;
                ref.name = type.name;
                break;
            }
            if (type.kind != "alias") break;
            if (!aliases.insert(key).second)
                error(scope.origin(), "cyclic type alias " + key);
            const auto target = alias_target(type);
            if (target.empty()) ref.is_partial = true;
            key = lookup_type(target, type);
        }
    };
    for (auto& d : decls) {
        for (auto& base : d.bases) resolve(base, d);
        // A class-local alias can shadow a Cova record in the surrounding
        // namespace. Keep its written form without linking to that record.
        std::set<string> local_aliases;
        for (const auto& m : d.members)
            if (m.kind == "alias" || record(m.kind) || m.kind == "enum") local_aliases.insert(m.name);
        auto resolve_node = [&](Decl& node) {
            auto bind = [&](TypeSpec& type) {
                if (local_aliases.count(type.id)) {
                    type.is_partial = true;
                    type.qualified.clear();
                } else resolve(type, node);
            };
            bind(node.type);
            for (auto& param : node.parameters) bind(param.type);
        };
        if (d.kind == "function") resolve_node(d);
        for (auto& m : d.members)
            if (m.kind == "method" || m.kind == "field") resolve_node(m);
    }

    // Reject cycles before handing the graph to processors that may walk it.
    // A shared virtual or non-virtual ancestor in a diamond is valid.
    vector<unsigned char> state(decls.size());
    Strings path;
    std::function<void(size_t)> visit = [&](size_t i) {
        if (state[i] == 2) return;
        const auto& d = decls[i];
        if (state[i] == 1) {
            string chain;
            for (const auto& k : path) chain += k + " -> ";
            error(d.origin(), "inheritance cycle: " + chain + d.key());
        }
        state[i] = 1;
        path.push_back(d.key());
        for (const auto& b : d.bases)
            if (!b.qualified.empty()) visit(named.at(b.qualified));
        path.pop_back();
        state[i] = 2;
    };
    for (size_t i = 0; i < decls.size(); ++i)
        if (!decls[i].bases.empty()) visit(i);
}
void Project::index_types(size_t first, Input input) {
    for (size_t i = first; i < decls.size(); ++i) {
        const auto& d = decls[i];
        for (auto ns = d.ns; !ns.empty(); ns = parent_scope(ns)) namespaces.insert(ns);
        if (!record(d.kind) && d.kind != "enum" && d.kind != "alias" &&
            d.kind != "template_type") continue;
        auto [iter, ok] = named.emplace(d.key(), i);
        if (!ok && units[d.unit].ordered && decls[iter->second].unit == d.unit) continue;
        if (!ok) {
            const char* message = input == Input::host ? "duplicate host type " : "duplicate type ";
            error(d.origin(), message + d.key() + " (first defined at " + decls[iter->second].origin() + ")");
        }
    }
}
} // namespace covac
