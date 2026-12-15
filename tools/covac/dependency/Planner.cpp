#include "dependency/Plan.hpp"
#include <functional>
#include <sstream>

namespace covac {
namespace {
class Planner {
    vector<UnitPlan> &plans;
    std::map<string, Needs> &graph;
    std::map<string, size_t> &symbols;
    vector<vector<size_t>> &by_unit;
    const Project &p;
    std::map<size_t, Set> declared;
    Set short_types;
    // Header-visible values need the same dependency ordering as types.
    // Keep them out of Project::named so type lookup and SDK metadata
    // never mistake a variable for a class.
    // Named using declarations resolve through the full symbol table in
    // import_deps(). Unqualified references can only discover values in their own unit.
    struct UnitValues {
        Set names;
        std::map<string, size_t> symbols;
    };
    vector<UnitValues> values;
    std::map<string, std::set<size_t>> qualified_globals;
    std::map<string, size_t> functions;
    Set function_names;
    std::map<string, Set> mentioned_types;

    const Decl &named(const string &q) const { return p.decls.at(symbols.at(q)); }
    // Structural dependency analysis, not C++ overload resolution. Leave external
    // libraries to #include and the target compiler. A full definition wins
    // if both kinds of dependency were found in different places.
    void scan(Needs &needs, const Decl &d, const Decl &part, bool impl, bool signature = false,
              const std::map<string, size_t> *initializers = nullptr) const {
        if (part.kind == Kind::Friend || part.kind == Kind::Forward)
            return;
        for (const auto &use : part.uses) {
            if (!impl && use.implementation)
                continue;
            const auto &id = use.qualified.leaf();
            const auto &raw = use.qualified;
            if (!initializers && !function_names.count(id) && !short_types.count(id) &&
                !values[d.unit].names.count(id))
                continue;
            if (raw.single() && std::any_of(d.members.begin(), d.members.end(), [&](const Decl &m) {
                    return m.name == id && (record(m.kind) || m.kind == Kind::Enum || m.kind == Kind::Forward ||
                                            m.kind == Kind::Alias);
                }))
                continue;
            if (!initializers && function_names.count(id) && (impl || (use.body && use.call))) {
                const auto fn = p.lookup_symbol(raw, d, functions);
                if (!fn.empty()) {
                    for (auto u : qualified_globals.at(fn))
                        if (u != d.unit)
                            needs.functions.insert(u);
                    if (impl && mentioned_types.count(fn))
                        for (const auto &type : mentioned_types.at(fn))
                            needs.add(type, true);
                }
            }
            if (initializers) {
                const auto q = p.lookup_symbol(raw, d, *initializers);
                if (!q.empty() && q != d.key())
                    needs.add(q, true);
                continue;
            }
            auto q = p.lookup_type(raw, d);
            if (q.empty() && values[d.unit].names.count(id))
                q = p.lookup_symbol(raw, d, values[d.unit].symbols);
            if (q.empty() || (q == d.key() && d.kind == Kind::TemplateType))
                continue;
            const bool pointer = use.pointer;
            const bool inline_function = (part.kind == Kind::Function || part.kind == Kind::Method) &&
                                         !part.has_impl() && part.body_offset != string::npos;
            bool strong = impl || inline_function || !record(named(q).kind) || (!pointer && !signature) ||
                          use.scope || use.template_argument;
            if (q == d.key() && (record(d.kind) || d.kind == Kind::Enum || d.kind == Kind::Variable))
                continue;
            // A forward declaration suffices for a reference in a signature or
            // the pointee of a smart pointer. Keep full includes whenever possible:
            // inline code and implicit destructors may still benefit from them.
            const bool method_signature = part.kind == Kind::Method && !inline_function &&
                                          !part.has_default_argument && !part.is_pure_virtual &&
                                          !part.is_defaulted && !part.is_deleted;
            const bool smart = use.smart_pointer;
            if (strong && !impl && !use.body && record(named(q).kind) &&
                (smart || (inline_function && pointer) || (method_signature && !use.scope))) {
                needs.optional.insert(q);
                strong = false;
            }
            if (!impl && !use.body && declared.count(d.unit) && declared.at(d.unit).count(q) &&
                record(named(q).kind) && !use.scope &&
                (pointer || part.kind == Kind::Method || use.template_argument)) {
                strong = false;
                needs.optional.erase(q);
            }
            needs.add(q, strong);
        }
    }
    void import_deps(const Import &imp, size_t unit, Needs &needs, const string &self = {}) const {
        if (imp.wildcard)
            return; // Individual uses are resolved by scan().
        const auto target = p.import_target(imp).key();
        if (symbols.count(target) && target != self)
            needs.add(target, !record(named(target).kind));
        if (auto it = qualified_globals.find(target); it != qualified_globals.end())
            for (auto k : it->second)
                if (k != unit)
                    needs.functions.insert(k);
    }
    void use_imports(const Decl &d, Needs &needs) const {
        for (const auto &imp : p.units[d.unit].imports)
            import_deps(imp, d.unit, needs, d.key());
    }
    bool local_target(const Import &imp, size_t u) const {
        if (imp.wildcard)
            return false;
        const auto key = p.import_target(imp).key();
        return (symbols.count(key) && named(key).unit == u) ||
               (qualified_globals.count(key) && qualified_globals.at(key).count(u));
    }
    static bool function_decl(const Decl &d) {
        return (d.kind == Kind::Function || d.kind == Kind::Method) && !d.has_default_argument &&
               !d.is_pure_virtual && !d.is_defaulted && !d.is_deleted &&
               (d.body_offset == string::npos || d.has_impl());
    }
    void analyze() {
        for (const auto &d : p.decls)
            if (d.kind == Kind::Forward)
                declared[d.unit].insert(d.key());
        for (const auto &[key, idx] : symbols) {
            const Decl &d = p.decls[idx];
            auto &n = graph[key];
            use_imports(d, n);
            for (const auto &base : d.bases)
                if (!base.qualified.empty())
                    n.add(base.qualified, true);
            scan(n, d, d, false);
            auto scan_members = [&](auto &&self, const Decl &owner) -> void {
                for (const auto &m : owner.members) {
                    if (m.kind == Kind::Field && !m.is_static && m.type.qualified == key &&
                        m.type.pointers.empty() && !m.type.isReference())
                        error(m.origin(), "complete type cycle: " + key + " -> " + key);
                    scan(n, d, m, false, function_decl(m));
                    if (record(m.kind))
                        self(self, m);
                }
            };
            scan_members(scan_members, d);
        }
        for (const auto &d : p.decls) {
            if (d.kind != Kind::Function && d.kind != Kind::Variable)
                continue;
            Needs n;
            scan(n, d, d, false);
            auto &types = mentioned_types[d.key()];
            types.insert(n.fwd.begin(), n.fwd.end());
            types.insert(n.full.begin(), n.full.end());
        }
        // Restore conservative includes unless they would introduce a cycle.
        // A by-value field or a nested name always wins over a soft use.
        for (auto &[key, needs] : graph) {
            for (const auto &target : needs.optional) {
                if (needs.full.count(target))
                    continue;
                Set seen;
                auto reaches = [&](auto &&self, const string &k) -> bool {
                    if (k == key)
                        return true;
                    if (!seen.insert(k).second)
                        return false;
                    for (const auto &next : graph.at(k).full)
                        if (self(self, next))
                            return true;
                    return false;
                };
                if (!reaches(reaches, target))
                    needs.add(target, true);
            }
        }
        Set done, active;
        Strings path;
        std::function<void(const string &)> visit = [&](const string &k) {
            if (done.count(k))
                return;
            if (!active.insert(k).second) {
                string cycle;
                for (auto it = std::find(path.begin(), path.end(), k); it != path.end(); ++it)
                    cycle += *it + " -> ";
                error(named(k).origin(), "complete type dependency cycle: " + cycle + k);
            }
            path.push_back(k);
            for (auto &edge : graph.at(k).full)
                visit(edge);
            path.pop_back();
            active.erase(k);
            done.insert(k);
        };
        for (auto &[key, _] : graph)
            visit(key);
    }
    void dependencies(size_t u) {
        const Unit &unit = p.units[u];
        const auto &indices = by_unit[u];
        // A per-type detail header cannot see earlier free helpers from the
        // same public header. Preserve source order for these inline calls.
        bool ordered = unit.ordered;
        // Imports tied to local declarations stay inside their source branch.
        auto &imports = plans.at(u);
        for (size_t i = 0; i < unit.imports.size(); ++i) {
            if (unit.ordered || local_target(unit.imports[i], u)) {
                ordered = true;
                imports.inline_imports.push_back(i);
            } else {
                imports.header_imports.push_back(i);
            }
        }
        Set helpers;
        auto uses_helper = [&](auto &&self, const Decl &part) -> bool {
            if (!part.has_impl() && (part.kind == Kind::Method || part.kind == Kind::Template)) {
                for (const auto &use : part.uses)
                    if (use.call && helpers.contains(p.lookup_symbol(use.qualified, part, functions)))
                        return true;
            }
            for (const auto &m : part.members)
                if (self(self, m))
                    return true;
            return false;
        };
        for (auto i : indices) {
            const auto &d = p.decls[i];
            if (record(d.kind) && !helpers.empty() && uses_helper(uses_helper, d))
                ordered = true;
            if (d.kind == Kind::Function || d.kind == Kind::Template)
                helpers.insert(d.key());
        }
        // extern declarations do not order dynamic initialization in the .cpp.
        // Emit sorted variables after local prototypes, before bodies using file-local names.
        auto variable = [&](size_t i) {
            const auto &d = p.decls[i];
            return d.has_impl() && (d.kind == Kind::Variable || (d.kind == Kind::Local && !d.has_header()));
        };
        std::map<string, size_t> initializers;
        for (auto i : indices)
            if (variable(i))
                initializers.emplace(p.decls[i].key(), i);
        std::vector<size_t> order;
        std::set<size_t> seen;
        auto visit = [&](auto &&self, size_t i) -> void {
            if (!variable(i) || !seen.insert(i).second)
                return;
            const auto &d = p.decls[i];
            Needs init;
            scan(init, d, d, true, false, &initializers);
            for (const auto &q : init.full)
                self(self, initializers.at(q));
            order.push_back(i);
        };
        for (auto i : indices)
            visit(visit, i);
        auto &plan = plans.at(u);
        plan.ordered = ordered;
        plan.order = std::move(order);
        for (const auto &imp : unit.private_imports)
            import_deps(imp, u, plan.hidden);
        for (const auto &imp : unit.imports)
            if (!local_target(imp, u))
                import_deps(imp, u, plan.pub);
        for (auto i : indices) {
            const auto &d = p.decls[i];
            if (variable(i))
                plan.variables.insert(i);
            auto definitions = [&](auto &&self, const Decl &part) -> void {
                if (part.has_impl())
                    scan(plan.cpp, d, part, true);
                for (const auto &member : part.members)
                    self(self, member);
            };
            definitions(definitions, d);
            if (d.kind == Kind::Nested || d.kind == Kind::Local || d.kind == Kind::Directive ||
                (!ordered && d.kind == Kind::Forward))
                continue;
            const auto it = symbols.find(d.key());
            if (it == symbols.end() || it->second != i) {
                scan(plan.pub, d, d, false);
                continue;
            }
            plan.types.insert(i);
            const auto &edges = graph.at(d.key());
            if (ordered) {
                for (const auto &key : edges.full)
                    if (named(key).unit != u)
                        plan.pub.add(key, true);
                for (const auto &key : edges.fwd)
                    if (named(key).unit != u)
                        plan.pub.add(key, false);
            } else {
                plan.pub.add(d.key(), true);
                for (const auto &key : edges.fwd)
                    plan.cpp.add(key, true);
            }
        }
        for (const auto &key : plan.pub.full)
            plan.cpp.full.erase(key);
    }
  public:
    Planner(const Project &p_, DependencyPlan &result)
        : plans(result.plans), graph(result.graph), symbols(result.symbols), by_unit(result.by_unit),
          p(p_), values(p.units.size()) {
        plans.resize(p.units.size());
        by_unit.resize(p.units.size());
        symbols = p.named;
        for (size_t i = 0; i < p.decls.size(); ++i) {
            auto &d = p.decls[i];
            if (d.kind == Kind::Skip) continue;
            by_unit[d.unit].push_back(i);
            if (d.kind == Kind::Function || (d.kind == Kind::Template && !d.name.empty())) {
                function_names.insert(d.name);
                functions.emplace(d.key(), i);
                qualified_globals[d.key()].insert(d.unit);
            }
            if (p.named.count(d.key()))
                short_types.insert(d.name);
            if (d.kind == Kind::Variable) {
                symbols.emplace(d.key(), i);
                values[d.unit].names.insert(d.name);
                values[d.unit].symbols.emplace(d.key(), i);
            }
        }
    }
    void resolve_dependencies() {
        analyze();
        for (size_t i = 0; i < p.units.size(); ++i)
            dependencies(i);
    }
};
} // namespace

DependencyPlan plan_dependencies(const Project &project) {
    DependencyPlan result;
    Planner(project, result).resolve_dependencies();
    return result;
}
} // namespace covac
