#pragma once
#include "Declarations.hpp"

namespace covac::syntax {
inline Attribute metadata(const Tree &tree, Node tag, const string &name) {
    Attribute result{name, {}, tree.where(tag)};
    auto args = field(tag, "arguments");
    if (ts_node_is_null(args))
        return result;
    std::set<string> keys;
    for (uint32_t i = 0; i < ts_node_named_child_count(args); ++i) {
        auto value = ts_node_named_child(args, i);
        if (ts_node_is_extra(value))
            continue;
        if (!result.args.empty())
            result.args += ", ";
        auto left = field(value, "left");
        auto right = field(value, "right");
        if (ts_node_symbol(value) == symbol("assignment_expression") && !ts_node_is_null(left) &&
            !ts_node_is_null(right)) {
            auto key = string(tree.text(left));
            if (ts_node_symbol(left) != symbol("identifier") || !keys.insert(key).second)
                error(tree.where(left), "invalid or duplicate annotation key");
            result.args += "::cova::detail::ArgumentKey{\"" + key + "\"} = ";
            value = right;
        }
        result.args += tree.text(value);
    }
    return result;
}
struct SubjectBuilder : Declarations {
    Project &p;
    size_t uid, buffer, offset;
    Input input;
    Unit &unit;
    std::map<size_t, vector<Node>> attached;
    SubjectBuilder(SourceContext &source, const string &text, Project &project, size_t id,
                   size_t file, size_t start, Input kind)
        : Declarations{TypeReader{SourceView{source, text}}, [](Syntax n) {return mapping(n).kind;}},
          p(project), uid(id), buffer(file), offset(start), input(kind), unit(project.units[id]) {}
    void import(Syntax n, const Name &ns, bool hidden) {
        auto &list = hidden ? unit.private_imports : unit.imports;
        list.push_back({ns, text(n), nameOf(n.child()), bool(n.find(Form::Namespace)), p.decls.size()});
    }
    void privateImports(Syntax body, const Name &ns) {
        body.each([&](Syntax x) {
            if (x.kind() == Form::UsingDeclaration)
                import(x, ns, true);
            if (x.kind() == Form::NamespaceDefinition)
                privateImports(x.get("body"), ns.append(nameOf(x.get("name"))));
        });
    }
    struct Frame {
        Name ns, path;
        Decl *owner;
        string access;
    };
    using Mapping = void (SubjectBuilder::*)(Syntax, Frame &, Decl &);
    struct Binding {
        Kind kind;
        Mapping map;
    };
    void raw(Syntax, Frame &, Decl &) {}
    void accessLabel(Syntax n, Frame &f, Decl &) { f.access = text(n); }
    void hidden(Syntax n, Frame &f, Decl &d) {
        if (f.owner)
            fail(n, "visibility blocks require file or namespace scope");
        auto body = n.get("body");
        privateImports(body, f.ns);
        const auto content =
            n.kind() == Form::AnnotationBlock ? string(slice(body.begin() + 1, body.end() - 1)) : text(n);
        if (d.parent_block || !d.wrap.before.empty()) {
            d.kind = Kind::Local;
            d.header.clear();
            d.impl = content;
        } else {
            unit.implementation_preamble.push_back(namespace_block(f.ns, content));
        }
    }
    void space(Syntax n, Frame &f, Decl &d) {
        auto id = n.get("name");
        if (!id)
            return hidden(n, f, d);
        visit(n.get("body"), f.ns.append(nameOf(id)), {}, nullptr, d.parent_block);
    }
    void spaceAlias(Syntax n, Frame &f, Decl &) { unit.includes.push_back(namespace_block(f.ns, text(n))); }
    void directive(Syntax n, Frame &f, Decl &d) {
        if (!ctx.directives.contains(n.begin()))
            return;
        d.name = ctx.name(n.n);
        if (ctx.public_includes.contains(n.begin()) && !f.owner && f.ns.empty() && !unit.ordered) {
            unit.includes.push_back(d.header);
            return;
        }
        d.kind = Kind::Directive;
        unit.ordered = true;
    }
    void usingDecl(Syntax n, Frame &f, Decl &d) {
        if (f.owner || d.parent_block)
            return;
        import(n, f.ns, false);
        d.kind = Kind::Skip;
    }
    void alias(Syntax n, Frame &, Decl &d) {
        const bool usingForm = bool(n.get("name"));
        auto t = usingForm ? n.get("type") : n;
        d.name = usingForm ? text(n.get("name")) : text(Shape(n.get("declarator")).id);
        if (simple(t.get("type")) &&
            (!t.get("declarator") || t.get("declarator").kind() == Form::TypeIdentifier))
            d.alias_target = nameOf(t.get("type"));
    }
    void templateDecl(Syntax n, Frame &, Decl &d) {
        n.each([&](Syntax c) {
            if (c.get("name") && c.get("name").kind() != Form::TemplateType) {
                d.kind = Kind::TemplateType;
                d.name = text(c.get("name"));
            } else if (c.get("declarator"))
                d.name = text(Shape(c.get("declarator")).id);
        });
    }
    void nested(Syntax n, Decl &d) {
        auto id = nameOf(n.get("name"));
        for (auto &cls : p.decls) {
            if (cls.unit != uid || cls.ns != d.ns || cls.name != id.parts.front())
                continue;
            if (std::any_of(cls.members.begin(), cls.members.end(),
                            [&](const Decl &m) { return m.name == id.leaf(); }))
                continue;
            Decl forward;
            forward.kind = Kind::Forward;
            forward.name = id.leaf();
            forward.header = spelling(d.kind) + " " + forward.name + ";";
            forward.access = cls.kind == Kind::Class ? "private" : "public";
            forward.unit = uid;
            cls.members.insert(cls.members.begin(), std::move(forward));
        }
        d.kind = Kind::Nested;
        d.definition.kind = Decl::Definition::Kind::internal;
        d.name.clear();
    }
    void recordDecl(Syntax n, Frame &f, Decl &d) {
        auto body = n.get("body");
        d.name = text(n.get("name"));
        if (!body) {
            d.kind = Kind::Forward;
            return;
        }
        if (!f.owner && n.get("name").kind() == Form::QualifiedIdentifier)
            return nested(n, d);
        if (!record(d.kind))
            return;
        d.header = range(n.begin(), body.begin());
        bases(d, n.find(Form::BaseClassClause));
        visit(body, f.ns, f.path.child(d.name), &d);
    }
    void declarator(Syntax n, Frame &f, Decl &d) { ordinary(d, n, f.path, f.owner); }
    // Declaration nodes, output kinds and the fields to project are registered together.
    static Binding mapping(Syntax n) {
        static const std::map<Form, Binding> schema{
            {Form::AccessSpecifier, {Kind::Skip, &SubjectBuilder::accessLabel}},
            {Form::AnnotationBlock, {Kind::Skip, &SubjectBuilder::hidden}},
            {Form::NamespaceDefinition, {Kind::Skip, &SubjectBuilder::space}},
            {Form::NamespaceAliasDefinition, {Kind::Skip, &SubjectBuilder::spaceAlias}},
            {Form::Annotation, {Kind::Skip, &SubjectBuilder::directive}},
            {Form::StructSpecifier, {Kind::Struct, &SubjectBuilder::recordDecl}},
            {Form::ClassSpecifier, {Kind::Class, &SubjectBuilder::recordDecl}},
            {Form::EnumSpecifier, {Kind::Enum, &SubjectBuilder::recordDecl}},
            {Form::UsingDeclaration, {Kind::Using, &SubjectBuilder::usingDecl}},
            {Form::AliasDeclaration, {Kind::Alias, &SubjectBuilder::alias}},
            {Form::TypeDefinition, {Kind::Alias, &SubjectBuilder::alias}},
            {Form::TemplateDeclaration, {Kind::Template, &SubjectBuilder::templateDecl}},
            {Form::FriendDeclaration, {Kind::Friend, &SubjectBuilder::raw}},
            {Form::FieldDeclaration, {Kind::Field, &SubjectBuilder::declarator}},
            {Form::Declaration, {Kind::Variable, &SubjectBuilder::declarator}},
            {Form::FunctionDefinition, {Kind::Function, &SubjectBuilder::declarator}}};
        auto it = schema.find(n.kind());
        return it == schema.end() ? Binding{Kind::Raw, &SubjectBuilder::raw} : it->second;
    }
    void visit(Syntax block, const Name &ns, const Name &path, Decl *owner,
               std::shared_ptr<const Subject> parent = {}) {
        Frame frame{ns, path, owner, owner && owner->kind == Kind::Class ? "private" : "public"};
        auto emit = [&](auto &&self, Syntax n) -> void {
            if (n.kind() == Form::AnnotationBlock && !ctx.implementation_scopes.contains(n.begin())) {
                auto scope = std::make_shared<Subject>();
                scope->kind = Kind::Block;
                scope->parent_block = parent;
                if (auto it = ctx.wraps.find(n.begin()); it != ctx.wraps.end()) scope->wrap = it->second;
                scope->unit = uid;
                scope->ns = ns;
                scope->source_begin = n.begin();
                scope->source_end = n.end();
                unit.ordered = true;
                parent = scope;
                auto &children = owner ? owner->members : p.decls;
                const auto first = children.size();
                n.get("body").each([&](Syntax child) { self(self, child); });
                if (first == children.size()) {
                    Subject anchor;
                    anchor.kind = Kind::Block;
                    anchor.unit = uid;
                    anchor.access = frame.access;
                    anchor.parent_block = parent;
                    children.push_back(std::move(anchor));
                }
                parent = scope->parent_block;
                return;
            }
            auto binding = mapping(n);
            auto t = n.get("type");
            if (binding.kind == Kind::Field && !n.get("declarator") && type_symbol(mapping(t).kind)) {
                n = t;
                binding = mapping(n);
            }
            Decl d;
            d.kind = binding.kind;
            d.unit = uid;
            d.source_file_id = buffer;
            d.file = ctx.syntax.file;
            d.ns = ns;
            d.access = frame.access;
            d.source_begin = n.begin() - offset;
            auto end = n.next().kind() == Form::Semi ? n.next().end() : n.end();
            d.source_end = end - offset;
            d.line = int(ts_node_start_point(n.n).row) + 1 - (offset ? 1 : 0);
            d.header = range(n.begin(), end);
            d.parent_block = parent;
            if (auto wrap = ctx.wraps.find(n.begin()); wrap != ctx.wraps.end()) {
                d.wrap = wrap->second;
                if (d.wrap.joins_next || ctx.ordered_snapshot) unit.ordered = true;
            }
            auto attributes = attached.extract(n.begin());
            if (attributes)
                for (auto tag : attributes.mapped()) {
                    d.source_begin = std::min(d.source_begin, size_t(ts_node_start_byte(tag)) - offset);
                    d.attrs.push_back(metadata(ctx.syntax, tag, ctx.name(tag)));
                }
            (this->*binding.map)(n, frame, d);
            if (d.kind == Kind::Skip)
                return;
            if (record(d.kind)) {
                auto body = n.get("body");
                n.each([&](Syntax c) {
                    if (c.begin() != body.begin())
                        references(d, c, string::npos, {});
                });
            } else if (d.uses.empty())
                references(d, n, string::npos, {});
            (owner ? owner->members : p.decls).push_back(std::move(d));
        };
        block.each([&](Syntax n) { emit(emit, n); });
    }
};
} // namespace covac::syntax
