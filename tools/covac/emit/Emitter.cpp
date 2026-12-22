#include "emit/Emitter.hpp"
#include "emit/Projection.hpp"
#include <functional>
#include <sstream>

namespace covac {
namespace {
const string guard = banner + "#pragma once\n\n";
string detail(const Decl &d) {
    return "detail/" + d.ns.child(d.name).key("/") + ".hpp";
}
string include(const string &path) {
    return "#include <" + path + ">\n";
}
string forward(const Decl &d) {
    return namespace_block(d.ns, spelling(d.kind) + " " + d.name + ";");
}

// These paths emit individual declarations outside the main projection trees.
string wrapped(const Decl &d, string text) {
    return snippets(d.wrap.before) + text + snippets(d.wrap.after);
}

struct Emitter {
    const Project &p;
    const DependencyPlan &layout;
    OutputFiles outputs;

    const Decl &named(const string &k) const { return p.decls.at(layout.symbols.at(k)); }
    string import_text(const Import &imp) const {
        string text;
        auto name = p.import_target(imp);
        if (imp.wildcard && p.namespaces.count(name.key()))
            text += namespace_block(name, {});
        return text + namespace_block(imp.ns, imp.code.read());
    }
    string imports(size_t unit) const {
        string text;
        for (auto i : layout.plans[unit].header_imports)
            text += import_text(p.units[unit].imports[i]);
        return text;
    }
    string deps(const Needs &n, size_t unit, bool with_native) const {
        string code;
        for (const auto &s : n.fwd)
            code += forward(named(s));
        if (with_native && !p.units[unit].includes.empty())
            code += include(p.units[unit].rel + ".includes.hpp");
        for (const auto &s : n.full)
            code += include(detail(named(s)));
        for (auto k : n.functions)
            if (k != unit)
                code += include(p.units[k].rel + ".hpp");
        return code;
    }
    void render(size_t u, bool fixed_cpp_outputs) {
        const auto &unit = p.units[u];
        const auto &indices = layout.by_unit[u];
        const auto &plan = layout.plans.at(u);
        const auto &pub = plan.pub;
        const auto &cpp = plan.cpp;
        const auto &order = plan.order;
        const bool ordered = plan.ordered;
        std::map<size_t, string> in_place;
        for (auto i : plan.inline_imports) {
            const auto &imp = unit.imports[i];
            auto pos = imp.before;
            while (pos < p.decls.size() && p.decls[pos].unit == u && p.decls[pos].kind == Kind::Skip) ++pos;
            in_place[pos] += import_text(imp);
        }
        if (!unit.includes.empty()) {
            string preamble = guard;
            for (const auto &directive : unit.includes)
                preamble += (directive.raw ? directive.range.read() : namespace_block(directive.ns, directive.range.read())) + "\n";
            outputs["include/" + unit.rel + ".includes.hpp"] = preamble;
        }
        string fwd = guard, api, local, bodies, private_code;
        private_code += deps(plan.hidden, u, false);
        for (const auto &block : unit.implementation_preamble)
            private_code += namespace_block(block.ns, block.range.read(!block.raw)) + "\n";
        bool implementation = private_code.find_first_not_of(" \t\r\n") != string::npos;
        for (auto i : indices) {
            const auto &d = p.decls[i];
            if (d.kind == Kind::Nested) {

                local += wrapped(d, namespace_block(d.ns, line_directive(d) + function_text(d, true)));
            }
        }
        if (!ordered)
            for (auto i : order) {
                const auto &d = p.decls[i];

                implementation = true;
                bodies += wrapped(d, namespace_block(d.ns, line_directive(d) + function_text(d, true)) + "\n");
            }
        ProjectedSubject declarations, definitions, prototypes;
        for (auto i : indices) {
            const auto &d = p.decls[i];
            auto &header = declarations.append(d).text;
            // Even empty arms must participate in a conditional prototype chain.
            auto *prototype = ordered ? &prototypes.append(d) : nullptr;
            if (auto pos = in_place.find(i); pos != in_place.end()) {
                header += pos->second;
                in_place.erase(pos);
            }
            if (d.kind == Kind::Nested) continue;
            if (d.kind == Kind::Forward && !ordered) {
                fwd += wrapped(d, namespace_block(d.ns, header_text(d)));
                continue;
            }
            if (d.kind == Kind::Directive) {
                header += header_text(d) + "\n";
            } else if (d.kind != Kind::Block) {
                if (record(d.kind) && !ordered)
                    fwd += forward(d);
                if (ordered && d.kind != Kind::Local) {
                    if (plan.types.contains(i))
                        outputs["include/" + detail(d)] = guard + include(unit.rel + ".hpp");
                    header += namespace_block(d.ns, type_text(d));
                } else if (plan.types.contains(i)) {
                    const auto &n = layout.graph.at(d.key());
                    ProjectedSubject detailTree;
                    detailTree.append(d).text = namespace_block(d.ns, type_text(d));
                    outputs["include/" + detail(d)] = guard + include(unit.rel + ".fwd.hpp") +
                        deps(n, u, true) + imports(u) + "\n" + detailTree.contents();
                } else if (d.kind == Kind::Local) {
                    if (d.has_header()) {
                        auto text = namespace_block(d.ns, header_text(d));
                        if (prototype) prototype->text = std::move(text);
                        else local += wrapped(d, text);
                    }
                } else {
                    header += namespace_block(d.ns, declaration_text(d, function_text(d, false)));
                }
            }
            if (ordered || !plan.variables.contains(i))
                project_definition(definitions, d, d.ns);
        }
        local += prototypes.contents();
        api += declarations.contents();
        bodies += definitions.contents();
        implementation |= !bodies.empty();
        string head = guard;
        if (!indices.empty() || !unit.includes.empty() || !unit.imports.empty()) {
            for (const auto &[_, text] : in_place)
                api += text;

            head += include(unit.rel + ".fwd.hpp") + deps(pub, u, true) + imports(u) + "\n" + api;
        }

        string impl =
            banner + include(unit.rel + ".hpp") + private_code + deps(cpp, u, false) + "\n" + local + bodies;
        outputs["include/" + unit.rel + ".fwd.hpp"] = fwd;
        outputs["include/" + unit.rel + ".hpp"] = head;
        if (implementation || !local.empty() || fixed_cpp_outputs)
            outputs["src/" + unit.rel + ".cpp"] = std::move(impl);
    }
    void build(bool fixed_cpp_outputs) {
        for (size_t i = 0; i < p.units.size(); ++i)
            render(i, fixed_cpp_outputs);
        // Ninja scans dependencies before covac runs. A previously unknown
        // generated header needs a stable byproduct in the consumer depfile.
        if (!p.bundles.empty()) {
            for (auto &[rel, code] : outputs) {
                if (rel.starts_with("include/"))
                    code.insert(guard.size(), include("detail/cova.generated.hpp"));
            }
            outputs[header_dependency] = guard;
        }
        for (const auto &[entry, units] : p.bundles) {
            // The CMake source list is fixed at configure time. Normalize
            // generated includes relative to this entry, even in nested folders.
            string code = banner;
            for (const auto &stem : units) {
                const fs::path file("src/" + stem + ".cpp");
                if (!outputs.count(file.generic_string()))
                    continue;
                code += "#include \"" +
                        file.lexically_relative(fs::path(entry).parent_path()).generic_string() + "\"\n";
            }
            outputs[entry] = std::move(code);
        }
    }
};


} // namespace
OutputFiles render_project(const Project &p, const DependencyPlan &plan, bool fixed_cpp_outputs) {
    Emitter emitter{p, plan, {}};
    emitter.build(fixed_cpp_outputs);
    return std::move(emitter.outputs);
}
} // namespace covac
